/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Copyright (C) 2026 Frank Meiners
 *
 * This file is part of Ono-Sendai, a Nikon NEF viewer for classic Mac OS.
 * Ono-Sendai is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 2 of the License, or (at your option) any later
 * version. It comes WITHOUT ANY WARRANTY; see the file COPYING for details.
 */
/*
 * Browser.c - Ono-Sendai: folder window with thumbnails of all NEF files
 *
 * One window per folder. The thumbnails come from the smallest JPEG preview
 * in each NEF (640 x 424 in the Nikon MakerNote) and are decoded one at a
 * time between events, the visible ones first, so the window can be used
 * while it fills. A double click or Return opens the picture.
 */
#include <stdio.h>
#include <string.h>

#include <MacTypes.h>
#include <Files.h>
#include <Memory.h>
#include <Quickdraw.h>
#include <QDOffscreen.h>
#include <Fonts.h>
#include <Windows.h>
#include <Controls.h>
#include <ControlDefinitions.h>
#include <ToolUtils.h>
#include <TextUtils.h>
#include <Events.h>

#include "OnoSendai.h"
#include "NefDoc.h"
#include "Browser.h"

#define kBrowserKind  (userKind + 1)
#define kSB           15          /* scroll bar width (16 minus overlap)   */
#define kHeadH        18          /* status line above the thumbnails      */
#define kThumbW       128         /* box a thumbnail is fitted into        */
#define kThumbH       96
#define kCellW        148         /* one grid cell: thumbnail + name       */
#define kCellH        124
#define kTopGap       4
#define kScrollUnit   16          /* pixels per scroll bar unit            */
#define kMaxItems     2000

enum { kPending = 0, kLoaded = 1, kFailed = 2 };

typedef struct BrowserItem {
    Str63     name;
    GWorldPtr gw;
    short     w, h;
    char      state;
} BrowserItem;

typedef struct Browser {
    short         vRefNum;
    long          dirID;
    short         count;
    short         pending;      /* thumbnails still to load          */
    BrowserItem  *items;
    short         sel;          /* selected item, -1 = none          */
    short         cols;
    long          scrollY;      /* pixels                            */
    ControlHandle vBar;
} Browser;

static ControlActionUPP gScrollUPP = NULL;
static WindowPtr        gTrackWin = NULL;
static short            gStagger = 0;
static long             gLastClickWhen = 0;
static short            gLastClickItem = -1;
static WindowPtr        gLastClickWin = NULL;

static pascal void ScrollAction(ControlHandle c, short part);

void Browser_Init(void)
{
    gScrollUPP = NewControlActionUPP(ScrollAction);
}

static Browser *BrOf(WindowPtr w)
{
    return (Browser *)GetWRefCon(w);
}

Boolean Browser_IsWindow(WindowPtr w)
{
    return w != NULL && ((WindowPeek)w)->windowKind == kBrowserKind && GetWRefCon(w) != 0;
}

Boolean Browser_GetSelection(WindowPtr w, FSSpec *spec, GWorldPtr *gw,
                             short *thumbW, short *thumbH)
{
    Browser     *b;
    BrowserItem *it;

    if (!Browser_IsWindow(w)) return false;
    b = BrOf(w);
    if (b->sel < 0 || b->sel >= b->count) return false;
    it = &b->items[b->sel];
    if (FSMakeFSSpec(b->vRefNum, b->dirID, it->name, spec) != noErr) return false;
    *gw = it->state == kLoaded ? it->gw : NULL;
    *thumbW = it->w;
    *thumbH = it->h;
    return true;
}

/* ---- layout ----------------------------------------------------------- */

static void AreaRect(WindowPtr w, Rect *r)
{
    *r = w->portRect;
    r->top   = (short)(r->top + kHeadH);
    r->right = (short)(r->right - kSB);
}

static long ContentHeight(const Browser *b)
{
    long rows = (b->count + b->cols - 1) / b->cols;
    return rows * kCellH + 2 * kTopGap;
}

static void CellRect(WindowPtr w, const Browser *b, short i, Rect *r)
{
    Rect  a;
    short margin;
    long  top;

    AreaRect(w, &a);
    margin = (short)((a.right - a.left - b->cols * kCellW) / 2);
    if (margin < 0) margin = 0;
    top = (long)a.top + kTopGap + (long)(i / b->cols) * kCellH - b->scrollY;
    if (top < -30000) top = -30000;
    if (top > 30000) top = 30000;
    r->left   = (short)(a.left + margin + (i % b->cols) * kCellW);
    r->top    = (short)top;
    r->right  = (short)(r->left + kCellW);
    r->bottom = (short)(r->top + kCellH);
}

static Boolean CellVisible(WindowPtr w, const Browser *b, short i)
{
    Rect a, r;

    AreaRect(w, &a);
    CellRect(w, b, i, &r);
    return r.bottom > a.top && r.top < a.bottom;
}

static void Layout(WindowPtr w, Browser *b)
{
    Rect  a, r = w->portRect;
    long  max;
    short units;

    AreaRect(w, &a);
    b->cols = (short)((a.right - a.left) / kCellW);
    if (b->cols < 1) b->cols = 1;

    max = ContentHeight(b) - (a.bottom - a.top);
    if (max < 0) max = 0;
    if (b->scrollY > max) b->scrollY = max;
    if (b->scrollY < 0) b->scrollY = 0;
    units = (short)((max + kScrollUnit - 1) / kScrollUnit);

    if (b->vBar != NULL) {
        MoveControl(b->vBar, (short)(r.right - kSB), (short)(r.top + kHeadH - 1));
        SizeControl(b->vBar, 16, (short)(r.bottom - r.top - kHeadH - kSB + 2));
        SetControlMaximum(b->vBar, units);
        SetControlValue(b->vBar, (short)(b->scrollY / kScrollUnit));
    }
}

/* ---- drawing ---------------------------------------------------------- */

static void FitName(ConstStr255Param src, short maxW, Str255 out)
{
    short n = src[0];

    BlockMoveData(src, out, n + 1);
    while (StringWidth(out) > maxW && n > 1) {
        n--;
        out[0] = (unsigned char)(n + 1);
        out[n + 1] = 0xC9;              /* ellipsis */
    }
}

static void DrawCell(WindowPtr w, Browser *b, short i)
{
    BrowserItem *it = &b->items[i];
    Rect         a, cell, box, nameR;
    RgnHandle    oldClip;
    Str255       s;
    short        tw;

    AreaRect(w, &a);
    CellRect(w, b, i, &cell);
    if (cell.bottom <= a.top || cell.top >= a.bottom) return;

    oldClip = NewRgn();
    GetClip(oldClip);
    ClipRect(&a);
    ForeColor(blackColor);
    BackColor(whiteColor);
    PenNormal();
    EraseRect(&cell);

    if (it->state == kLoaded && it->gw != NULL) {
        PixMapHandle pm = GetGWorldPixMap(it->gw);
        Rect         src;

        SetRect(&src, 0, 0, it->w, it->h);
        box.left   = (short)(cell.left + (kCellW - it->w) / 2);
        box.top    = (short)(cell.top + 6 + (kThumbH - it->h) / 2);
        box.right  = (short)(box.left + it->w);
        box.bottom = (short)(box.top + it->h);
        if (LockPixels(pm)) {
            CopyBits((BitMap *)*pm, &((GrafPtr)w)->portBits, &src, &box, srcCopy, NULL);
            UnlockPixels(pm);
        }
    } else {
        box.left   = (short)(cell.left + (kCellW - kThumbW) / 2);
        box.top    = (short)(cell.top + 6 + (kThumbH - 85) / 2);
        box.right  = (short)(box.left + kThumbW);
        box.bottom = (short)(box.top + 85);
        PenPat(&qd.gray);
        FrameRect(&box);
        PenNormal();
        if (it->state == kFailed) {
            MoveTo((short)((box.left + box.right) / 2 - 3), (short)((box.top + box.bottom) / 2 + 4));
            DrawChar('?');
        }
    }
    if (i == b->sel) {
        Rect f = box;
        InsetRect(&f, -3, -3);
        PenSize(2, 2);
        FrameRect(&f);
        PenNormal();
    }

    TextFont(applFont);
    TextSize(9);
    FitName(it->name, (short)(kCellW - 12), s);
    tw = StringWidth(s);
    MoveTo((short)(cell.left + (kCellW - tw) / 2), (short)(cell.bottom - 8));
    DrawString(s);
    if (i == b->sel) {
        SetRect(&nameR, (short)(cell.left + (kCellW - tw) / 2 - 3), (short)(cell.bottom - 18),
                        (short)(cell.left + (kCellW + tw) / 2 + 3), (short)(cell.bottom - 5));
        InvertRect(&nameR);
    }
    TextSize(10);

    SetClip(oldClip);
    DisposeRgn(oldClip);
}

static void DrawHeader(WindowPtr w, Browser *b)
{
    Rect r = w->portRect;
    char t[80];

    r.bottom = (short)(r.top + kHeadH - 1);
    EraseRect(&r);
    if (b->pending > 0)
        sprintf(t, "%d picture%s  \321  loading thumbnails, %d to go", b->count,
                b->count == 1 ? "" : "s", b->pending);
    else
        sprintf(t, "%d picture%s", b->count, b->count == 1 ? "" : "s");
    TextFont(applFont);
    TextSize(9);
    MoveTo(6, 12);
    DrawText(t, 0, (short)strlen(t));
    TextSize(10);
    MoveTo(r.left, r.bottom);
    LineTo(r.right, r.bottom);
}

static void DrawContent(WindowPtr w, Browser *b)
{
    Rect  a;
    short i;

    AreaRect(w, &a);
    EraseRect(&a);
    for (i = 0; i < b->count; i++)
        if (CellVisible(w, b, i)) DrawCell(w, b, i);
}

static void DrawGrow(WindowPtr w)
{
    Rect      g = w->portRect;
    RgnHandle oldClip = NewRgn();

    g.left = (short)(g.right - kSB);
    g.top  = (short)(g.bottom - kSB);
    GetClip(oldClip);
    ClipRect(&g);
    DrawGrowIcon(w);
    SetClip(oldClip);
    DisposeRgn(oldClip);
}

void Browser_Draw(WindowPtr w)
{
    Browser *b;

    if (!Browser_IsWindow(w)) return;
    b = BrOf(w);
    SetPort(w);
    DrawHeader(w, b);
    DrawContent(w, b);
    DrawControls(w);
    DrawGrow(w);
}

/* ---- scrolling -------------------------------------------------------- */

static void ScrollTo(WindowPtr w, Browser *b, long y)
{
    Rect a;
    long max, old = b->scrollY;

    AreaRect(w, &a);
    max = ContentHeight(b) - (a.bottom - a.top);
    if (max < 0) max = 0;
    if (y > max) y = max;
    if (y < 0) y = 0;
    b->scrollY = y;
    SetControlValue(b->vBar, (short)((y + kScrollUnit - 1) / kScrollUnit));
    if (y != old) {
        SetPort(w);
        DrawContent(w, b);
    }
}

static pascal void ScrollAction(ControlHandle c, short part)
{
    Browser *b;
    Rect     a;
    long     page, step;

    (void)c;
    if (gTrackWin == NULL || !Browser_IsWindow(gTrackWin)) return;
    b = BrOf(gTrackWin);
    AreaRect(gTrackWin, &a);
    page = (long)(a.bottom - a.top) - kCellH / 2;
    if (page < kCellH) page = kCellH;
    switch (part) {
    case kControlUpButtonPart:   step = -2 * kScrollUnit; break;
    case kControlDownButtonPart: step =  2 * kScrollUnit; break;
    case kControlPageUpPart:     step = -page; break;
    case kControlPageDownPart:   step = page; break;
    default: return;
    }
    ScrollTo(gTrackWin, b, b->scrollY + step);
}

static void EnsureVisible(WindowPtr w, Browser *b, short i)
{
    Rect a, r;

    if (i < 0) return;
    AreaRect(w, &a);
    CellRect(w, b, i, &r);
    if (r.top < a.top)             ScrollTo(w, b, b->scrollY - (a.top - r.top) - kTopGap);
    else if (r.bottom > a.bottom)  ScrollTo(w, b, b->scrollY + (r.bottom - a.bottom) + kTopGap);
}

/* ---- selection and opening ------------------------------------------- */

static void Select(WindowPtr w, Browser *b, short i)
{
    short old = b->sel;

    if (i < 0 || i >= b->count || i == old) return;
    SetPort(w);
    b->sel = i;
    if (old >= 0) DrawCell(w, b, old);
    EnsureVisible(w, b, i);
    DrawCell(w, b, i);
}

static void OpenItem(Browser *b, short i)
{
    FSSpec spec;

    if (i < 0 || i >= b->count) return;
    if (FSMakeFSSpec(b->vRefNum, b->dirID, b->items[i].name, &spec) == noErr)
        NefDoc_Open(&spec);
    else
        ShowMessage("The picture cannot be opened.", "The file may have been moved or renamed.");
}

/* ---- opening and closing a browser ----------------------------------- */

static void SortItems(BrowserItem *it, short n)
{
    BrowserItem tmp;
    short i, j;

    for (i = 1; i < n; i++) {           /* insertion sort: lists come nearly sorted */
        tmp = it[i];
        for (j = i; j > 0 && RelString(it[j - 1].name, tmp.name, false, true) > 0; j--)
            it[j] = it[j - 1];
        it[j] = tmp;
    }
}

static void FreeBrowser(Browser *b)
{
    short i;

    if (b == NULL) return;
    if (b->items != NULL) {
        for (i = 0; i < b->count; i++)
            if (b->items[i].gw != NULL) DisposeGWorld(b->items[i].gw);
        DisposePtr((Ptr)b->items);
    }
    DisposePtr((Ptr)b);
}

void Browser_OpenFolder(short vRefNum, long dirID)
{
    WindowPtr   w;
    Browser    *b;
    CInfoPBRec  pb;
    Str255      name, title;
    Rect        r, screen;
    short       idx, n = 0, cap = 64, winW, winH, left, top, mbar, rows;
    BrowserItem *items, *bigger;

    for (w = FrontWindow(); w != NULL; w = (WindowPtr)((WindowPeek)w)->nextWindow)
        if (Browser_IsWindow(w) && BrOf(w)->vRefNum == vRefNum && BrOf(w)->dirID == dirID) {
            SelectWindow(w);
            return;
        }

    /* folder name for the title */
    memset(&pb, 0, sizeof pb);
    title[0] = 0;
    pb.dirInfo.ioNamePtr   = title;
    pb.dirInfo.ioVRefNum   = vRefNum;
    pb.dirInfo.ioDrDirID   = dirID;
    pb.dirInfo.ioFDirIndex = -1;
    if (PBGetCatInfoSync(&pb) != noErr || title[0] == 0) CToPStr("Pictures", title);

    /* all NEF files of the folder */
    items = (BrowserItem *)NewPtrClear((Size)cap * sizeof(BrowserItem));
    if (items == NULL) { ShowMessage("Not enough memory.", ""); return; }
    for (idx = 1; n < kMaxItems; idx++) {
        memset(&pb, 0, sizeof pb);
        pb.hFileInfo.ioNamePtr   = name;
        pb.hFileInfo.ioVRefNum   = vRefNum;
        pb.hFileInfo.ioDirID     = dirID;
        pb.hFileInfo.ioFDirIndex = idx;
        if (PBGetCatInfoSync(&pb) != noErr) break;
        if (pb.hFileInfo.ioFlAttrib & ioDirMask) continue;
        if (!NefDoc_IsNEFName(name) || name[0] > 63) continue;
        if (n == cap) {
            cap = (short)(cap * 2);
            bigger = (BrowserItem *)NewPtrClear((Size)cap * sizeof(BrowserItem));
            if (bigger == NULL) break;
            BlockMoveData(items, bigger, (Size)n * sizeof(BrowserItem));
            DisposePtr((Ptr)items);
            items = bigger;
        }
        BlockMoveData(name, items[n].name, name[0] + 1);
        n++;
    }
    if (n == 0) {
        DisposePtr((Ptr)items);
        ShowMessage("This folder contains no NEF files.", "");
        return;
    }
    SortItems(items, n);

    b = (Browser *)NewPtrClear(sizeof(Browser));
    if (b == NULL) { DisposePtr((Ptr)items); ShowMessage("Not enough memory.", ""); return; }
    b->vRefNum = vRefNum;
    b->dirID   = dirID;
    b->items   = items;
    b->count   = n;
    b->pending = n;
    b->sel     = 0;
    b->cols    = 4;

    /* four columns, as many rows as needed up to what the screen holds */
    screen = qd.screenBits.bounds;
    mbar = GetMBarHeight();
    rows = (short)((n + 3) / 4);
    if (rows > 4) rows = 4;
    winW = (short)(4 * kCellW + kSB + 8);
    winH = (short)(kHeadH + 2 * kTopGap + rows * kCellH);
    if (winH > screen.bottom - screen.top - mbar - 60)
        winH = (short)(screen.bottom - screen.top - mbar - 60);
    if (winW > screen.right - screen.left - 20)
        winW = (short)(screen.right - screen.left - 20);
    left = (short)(screen.left + 30 + gStagger * 20);
    top  = (short)(screen.top + mbar + 30 + gStagger * 20);
    gStagger = (short)((gStagger + 1) % 6);
    SetRect(&r, left, top, (short)(left + winW), (short)(top + winH));

    w = NewCWindow(NULL, &r, title, true, zoomDocProc, (WindowPtr)-1L, true, (long)b);
    if (w == NULL) {
        FreeBrowser(b);
        ShowMessage("The window cannot be opened.", "Not enough memory.");
        return;
    }
    ((WindowPeek)w)->windowKind = kBrowserKind;
    SetPort(w);
    TextFont(applFont);
    TextSize(10);
    SetRect(&r, 0, 0, 16, 16);
    b->vBar = NewControl(w, &r, (ConstStr255Param)"\000", true, 0, 0, 0, scrollBarProc, 0);
    Layout(w, b);
}

void Browser_Close(WindowPtr w)
{
    Browser *b;

    if (!Browser_IsWindow(w)) return;
    b = BrOf(w);
    if (gLastClickWin == w) gLastClickWin = NULL;
    SetWRefCon(w, 0);
    DisposeWindow(w);
    FreeBrowser(b);
}

void Browser_CloseAll(void)
{
    WindowPtr w = FrontWindow(), next;

    while (w != NULL) {
        next = (WindowPtr)((WindowPeek)w)->nextWindow;
        if (Browser_IsWindow(w)) Browser_Close(w);
        w = next;
    }
}

/* ---- events ----------------------------------------------------------- */

void Browser_Activate(WindowPtr w, Boolean active)
{
    Browser *b;

    if (!Browser_IsWindow(w)) return;
    b = BrOf(w);
    SetPort(w);
    HiliteControl(b->vBar, active ? 0 : 255);
    DrawGrow(w);
}

static void Resized(WindowPtr w, Browser *b)
{
    SetPort(w);
    Layout(w, b);
    InvalRect(&w->portRect);
}

void Browser_Grow(WindowPtr w, Point where)
{
    Rect limits;
    long size;

    if (!Browser_IsWindow(w)) return;
    SetRect(&limits, kCellW + kSB + 8, kHeadH + kCellH + 2 * kTopGap, 32000, 32000);
    size = GrowWindow(w, where, &limits);
    if (size != 0) {
        SetPort(w);
        EraseRect(&w->portRect);
        SizeWindow(w, LoWord(size), HiWord(size), true);
        Resized(w, BrOf(w));
    }
}

void Browser_ZoomBox(WindowPtr w, Point where, short part)
{
    if (!Browser_IsWindow(w)) return;
    if (TrackBox(w, where, part)) {
        SetPort(w);
        EraseRect(&w->portRect);
        ZoomWindow(w, part, false);
        Resized(w, BrOf(w));
    }
}

void Browser_Click(WindowPtr w, const EventRecord *ev)
{
    Browser      *b;
    Point         pt = ev->where;
    ControlHandle c = NULL;
    short         part, i;
    Rect          a, r;

    if (!Browser_IsWindow(w)) return;
    b = BrOf(w);
    SetPort(w);
    GlobalToLocal(&pt);

    part = FindControl(pt, w, &c);
    if (c != NULL && part != 0) {
        if (part == kControlIndicatorPart) {
            if (TrackControl(c, pt, NULL) != 0)
                ScrollTo(w, b, (long)GetControlValue(c) * kScrollUnit);
        } else {
            gTrackWin = w;
            TrackControl(c, pt, gScrollUPP);
            gTrackWin = NULL;
        }
        return;
    }

    AreaRect(w, &a);
    if (!PtInRect(pt, &a)) return;
    for (i = 0; i < b->count; i++) {
        CellRect(w, b, i, &r);
        if (!PtInRect(pt, &r)) continue;
        if (gLastClickWin == w && gLastClickItem == i &&
            (long)(ev->when - gLastClickWhen) <= (long)GetDblTime()) {
            gLastClickWin = NULL;
            OpenItem(b, i);
            return;
        }
        Select(w, b, i);
        gLastClickWin = w;
        gLastClickItem = i;
        gLastClickWhen = (long)ev->when;
        return;
    }
}

Boolean Browser_Key(WindowPtr w, unsigned char key)
{
    Browser *b;
    Rect     a;
    short    i, perPage;

    if (!Browser_IsWindow(w)) return false;
    b = BrOf(w);
    i = b->sel < 0 ? 0 : b->sel;
    AreaRect(w, &a);
    perPage = (short)(((a.bottom - a.top) / kCellH) * b->cols);
    if (perPage < b->cols) perPage = b->cols;

    switch (key) {
    case 0x1C: i--; break;                              /* left  */
    case 0x1D: i++; break;                              /* right */
    case 0x1E: if (i - b->cols >= 0) i = (short)(i - b->cols); break;           /* up   */
    case 0x1F: if (i + b->cols < b->count) i = (short)(i + b->cols); break;     /* down */
    case 0x0B: i = (short)(i - perPage); break;         /* page up   */
    case 0x0C: i = (short)(i + perPage); break;         /* page down */
    case 0x01: i = 0; break;                            /* home */
    case 0x04: i = (short)(b->count - 1); break;        /* end  */
    case 0x0D:                                          /* return */
    case 0x03:                                          /* enter  */
        OpenItem(b, b->sel);
        return true;
    default:
        return false;
    }
    if (i < 0) i = 0;
    if (i >= b->count) i = (short)(b->count - 1);
    Select(w, b, i);
    return true;
}

/* ---- loading the thumbnails ------------------------------------------- */

Boolean Browser_HasWork(void)
{
    WindowPtr w;

    for (w = FrontWindow(); w != NULL; w = (WindowPtr)((WindowPeek)w)->nextWindow)
        if (Browser_IsWindow(w) && BrOf(w)->pending > 0) return true;
    return false;
}

void Browser_Idle(void)
{
    WindowPtr    w;
    Browser     *b = NULL;
    BrowserItem *it;
    FSSpec       spec;
    GrafPtr      old;
    short        i, pick = -1;

    for (w = FrontWindow(); w != NULL; w = (WindowPtr)((WindowPeek)w)->nextWindow)
        if (Browser_IsWindow(w) && BrOf(w)->pending > 0) { b = BrOf(w); break; }
    if (b == NULL) return;

    /* what the user is looking at comes first */
    for (i = 0; i < b->count; i++)
        if (b->items[i].state == kPending && CellVisible(w, b, i)) { pick = i; break; }
    if (pick < 0)
        for (i = 0; i < b->count; i++)
            if (b->items[i].state == kPending) { pick = i; break; }
    if (pick < 0) { b->pending = 0; return; }

    it = &b->items[pick];
    it->state = kFailed;
    if (FSMakeFSSpec(b->vRefNum, b->dirID, it->name, &spec) == noErr &&
        NefDoc_MakeThumb(&spec, kThumbW, kThumbH, &it->gw, &it->w, &it->h) == noErr)
        it->state = kLoaded;
    b->pending--;

    GetPort(&old);
    SetPort(w);
    DrawCell(w, b, pick);
    if (b->pending == 0 || (b->pending % 5) == 0) DrawHeader(w, b);
    SetPort(old);
}
