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
 * DevPal.c - Ono-Sendai: floating develop palette with instant preview
 *
 * White balance, brightness and contrast for the picture in front. The
 * preview is developed from the small copy of the sensor data that
 * Develop RAW keeps (raw/rawdev.c, rawdev_render_preview), so it follows
 * the controls at once, also while the brightness slider is dragged.
 * Apply develops the whole picture with dcraw, as Develop RAW does.
 */
#include <stdio.h>
#include <string.h>
#include <math.h>

#include <MacTypes.h>
#include <Memory.h>
#include <Quickdraw.h>
#include <QDOffscreen.h>
#include <Fonts.h>
#include <Windows.h>
#include <MacWindows.h>
#include <Controls.h>
#include <ControlDefinitions.h>
#include <TextUtils.h>
#include <Events.h>

#include "OnoSendai.h"
#include "NefDoc.h"
#include "rawdev.h"
#include "DevPal.h"

#define kDevKind      (userKind + 3)
#define kPalW         280
#define kPalH         452
#define kBoxX         12
#define kBoxY         10
#define kBox          256           /* preview box, square: fits both orientations */
#define kBrightSteps  12            /* slider: -2 ... +2 EV in 1/6 EV */

enum { cWBCamera = 0, cWBDaylight, cWBAuto, cBright, cConLinear, cConMedium, cConStrong,
       cReset, cApply, cCount };

static WindowPtr        gWin = NULL;
static Boolean          gShown = false;
static ControlHandle    gCtl[cCount];
static ControlActionUPP gSliderUPP = NULL;

/* the settings in the palette; may differ from the ones applied (dirty) */
static short            gWB = 0, gBright = 0, gCon = 1;

/* the picture the palette works on, and what the preview was made from */
static WindowPtr        gDocWin = NULL;
static rawdev_preview  *gKeyPrev = NULL;
static short            gKeyWB = -1, gKeyBrightPct = -1, gKeyCon = -1, gKeyZoom = -2;

static GWorldPtr        gPrevGW = NULL;
static short            gPW = 0, gPH = 0;
static Boolean          gHavePreview = false;

Boolean DevPal_IsWindow(WindowPtr w)
{
    return w != NULL && w == gWin;
}

Boolean DevPal_IsShown(void)
{
    return gShown;
}

/* ---- settings ---------------------------------------------------------- */

static short StepsToPct(short v)
{
    return (short)(100.0 * pow(2.0, v / 6.0) + 0.5);
}

static short PctToSteps(short pct)
{
    double v = pct > 0 ? 6.0 * log(pct / 100.0) / log(2.0) : 0.0;
    short  s = (short)floor(v + 0.5);
    if (s < -kBrightSteps) s = -kBrightSteps;
    if (s >  kBrightSteps) s =  kBrightSteps;
    return s;
}

static Boolean IsDirty(void)
{
    return gWB != NefDoc_GetRawSetting(kRawWB) ||
           StepsToPct(gBright) != NefDoc_GetRawSetting(kRawBrightness) ||
           gCon != NefDoc_GetRawSetting(kRawContrast);
}

static void TakeApplied(void)
{
    gWB     = NefDoc_GetRawSetting(kRawWB);
    gBright = PctToSteps(NefDoc_GetRawSetting(kRawBrightness));
    gCon    = NefDoc_GetRawSetting(kRawContrast);
}

/* ---- preview ----------------------------------------------------------- */

static void Render(const NefDoc *d)
{
    rawdev_opts    o;
    unsigned char *rgb;
    PixMapHandle   pm;
    Rect           r;
    int            w, h, x, y;
    Ptr            base;
    long           rb;

    gHavePreview = false;
    if (d == NULL || d->prev == NULL) return;
    rawdev_preview_size(d->prev, &w, &h);
    if (w < 1 || h < 1 || w > kBox || h > kBox) return;

    if (gPrevGW == NULL || gPW != w || gPH != h) {
        if (gPrevGW != NULL) DisposeGWorld(gPrevGW);
        gPrevGW = NULL;
        SetRect(&r, 0, 0, (short)w, (short)h);
        if (NewGWorld(&gPrevGW, 32, &r, NULL, NULL, 0) != noErr &&
            NewGWorld(&gPrevGW, 32, &r, NULL, NULL, useTempMem) != noErr) {
            gPrevGW = NULL;
            return;
        }
        gPW = (short)w;
        gPH = (short)h;
    }
    rgb = (unsigned char *)NewPtr((Size)w * h * 3);
    if (rgb == NULL) return;
    rawdev_default_opts(&o);
    o.wb = gWB;
    o.brightness = StepsToPct(gBright);
    o.contrast = gCon;
    if (rawdev_render_preview(d->prev, &o, rgb) == RAWDEV_OK) {
        pm = GetGWorldPixMap(gPrevGW);
        if (LockPixels(pm)) {
            base = GetPixBaseAddr(pm);
            rb = (**pm).rowBytes & 0x3FFF;
            for (y = 0; y < h; y++) {
                UInt32 *dst = (UInt32 *)(base + y * rb);
                const unsigned char *s = rgb + (long)y * w * 3;
                for (x = 0; x < w; x++, s += 3)
                    dst[x] = ((UInt32)s[0] << 16) | ((UInt32)s[1] << 8) | s[2];
            }
            UnlockPixels(pm);
            gHavePreview = true;
        }
    }
    DisposePtr((Ptr)rgb);
}

static void DrawC(const char *s)
{
    DrawText(s, 0, (short)strlen(s));
}

static void DrawPreview(void)
{
    Rect         box, dst, src;
    PixMapHandle pm;
    const NefDoc *d = NefDoc_Get(gDocWin);

    SetRect(&box, kBoxX, kBoxY, kBoxX + kBox, kBoxY + kBox);
    ForeColor(blackColor);
    BackColor(whiteColor);
    InsetRect(&box, -1, -1);
    FrameRect(&box);
    InsetRect(&box, 1, 1);
    EraseRect(&box);
    TextFont(applFont);
    TextSize(9);
    if (gHavePreview && gPrevGW != NULL) {
        SetRect(&src, 0, 0, gPW, gPH);
        dst.left   = (short)(box.left + (kBox - gPW) / 2);
        dst.top    = (short)(box.top + (kBox - gPH) / 2);
        dst.right  = (short)(dst.left + gPW);
        dst.bottom = (short)(dst.top + gPH);
        pm = GetGWorldPixMap(gPrevGW);
        if (LockPixels(pm)) {
            CopyBits((BitMap *)*pm, &((GrafPtr)gWin)->portBits, &src, &dst, srcCopy, NULL);
            UnlockPixels(pm);
        }
    } else if (d == NULL) {
        MoveTo((short)(box.left + 70), (short)(box.top + kBox / 2));
        DrawC("No picture in front.");
    } else {
        MoveTo((short)(box.left + 20), (short)(box.top + kBox / 2 - 6));
        DrawC("The preview starts after the first");
        MoveTo((short)(box.left + 20), (short)(box.top + kBox / 2 + 8));
        DrawC("Develop RAW (Command-R) or Apply.");
    }
}

static void DrawLabels(void)
{
    Rect r;
    char t[32];
    short y0 = kBoxY + kBox;

    TextFont(applFont);
    TextSize(9);
    ForeColor(blackColor);
    SetRect(&r, 0, (short)(y0 + 2), kPalW, (short)(y0 + 24));
    EraseRect(&r);
    SetRect(&r, 0, (short)(y0 + 46), kPalW, (short)(y0 + 66));
    EraseRect(&r);
    SetRect(&r, 0, (short)(y0 + 92), kPalW, (short)(y0 + 112));
    EraseRect(&r);
    SetRect(&r, 0, (short)(y0 + 160), 108, (short)(y0 + 186));
    EraseRect(&r);

    TextFace(bold);
    MoveTo(kBoxX, (short)(y0 + 20));
    DrawC("White balance");
    MoveTo(kBoxX, (short)(y0 + 62));
    DrawC("Brightness");
    MoveTo(kBoxX, (short)(y0 + 108));
    DrawC("Contrast");
    TextFace(normal);
    if (gBright == 0) strcpy(t, "Normal");
    else sprintf(t, "%+.1f EV", gBright / 6.0);
    MoveTo((short)(kBoxX + kBox - TextWidth(t, 0, (short)strlen(t))), (short)(y0 + 62));
    DrawC(t);

    /* status, left of the buttons */
    MoveTo(kBoxX, (short)(y0 + 178));
    if (NefDoc_Get(gDocWin) == NULL)   DrawC("");
    else if (IsDirty())                DrawC("Not applied yet");
    else if (NefDoc_GetZoom(gDocWin) == kZoomRaw) DrawC("Applied");
}

static void SetControls(void)
{
    const NefDoc *d = NefDoc_Get(gDocWin);
    short i, on = d != NULL ? 0 : 255;
    Str255 s;

    SetControlValue(gCtl[cWBCamera],   gWB == 0);
    SetControlValue(gCtl[cWBDaylight], gWB == 1);
    SetControlValue(gCtl[cWBAuto],     gWB == 2);
    SetControlValue(gCtl[cBright],     gBright);
    SetControlValue(gCtl[cConLinear],  gCon == 0);
    SetControlValue(gCtl[cConMedium],  gCon == 1);
    SetControlValue(gCtl[cConStrong],  gCon == 2);
    for (i = 0; i < cCount; i++) HiliteControl(gCtl[i], on);
    if (d != NULL) {
        /* Apply: develops a picture not yet developed, otherwise only
           when the palette differs from what the picture shows */
        CToPStr(d->zoom == kZoomRaw ? "Apply" : "Develop", s);
        SetControlTitle(gCtl[cApply], s);
        HiliteControl(gCtl[cApply], (d->zoom != kZoomRaw || IsDirty()) ? 0 : 255);
        HiliteControl(gCtl[cReset], IsDirty() ? 0 : 255);
    }
}

void DevPal_Draw(WindowPtr w)
{
    if (!DevPal_IsWindow(w)) return;
    SetPort(w);
    ForeColor(blackColor);
    BackColor(whiteColor);
    EraseRect(&w->portRect);
    DrawPreview();
    DrawLabels();
    DrawControls(w);
}

/* settings changed in the palette: new preview, new labels */
static void Changed(void)
{
    GrafPtr old;

    Render(NefDoc_Get(gDocWin));
    GetPort(&old);
    SetPort(gWin);
    DrawPreview();
    DrawLabels();
    SetControls();
    SetPort(old);
}

/* live feedback while the slider thumb is dragged */
static pascal void SliderAction(ControlHandle c, short part)
{
    short v = GetControlValue(c);

    (void)part;
    if (v == gBright) return;
    gBright = v;
    Changed();
}

/* ---- window ------------------------------------------------------------ */

static ControlHandle MakeControl(short l, short t, short r, short b, const char *title, short proc)
{
    Rect   rr;
    Str255 s;

    SetRect(&rr, l, t, r, b);
    CToPStr(title, s);
    return NewControl(gWin, &rr, s, true, 0, 0, 1, proc, 0);
}

static Boolean CreatePalette(void)
{
    Rect     r, screen = qd.screenBits.bounds;
    short    mbar = GetMBarHeight(), y0 = kBoxY + kBox;
    Str255   title;
    OSStatus st;

    r.right  = (short)(screen.right - 12 - 280 - 8);
    r.left   = (short)(r.right - kPalW);
    r.top    = (short)(screen.top + mbar + 40);
    r.bottom = (short)(r.top + kPalH);
    if (r.left < screen.left + 4) { r.left = (short)(screen.left + 4); r.right = (short)(r.left + kPalW); }
    if (r.bottom > screen.bottom - 8) r.bottom = (short)(screen.bottom - 8);
    if (!AppHasFloatingWindows()) {
        ShowMessage("The palettes need Mac OS 8.6 or later.", "");
        return false;
    }
    st = CreateNewWindow(kFloatingWindowClass, kWindowCloseBoxAttribute, &r, &gWin);
    if (st != noErr || gWin == NULL) {
        gWin = NULL;
        ShowMessage("The develop palette cannot be opened.",
                    "It needs Mac OS 8.5 or later and some free memory.");
        return false;
    }
    CToPStr("Develop", title);
    SetWTitle(gWin, title);
    SetPort(gWin);
    TextFont(applFont);
    TextSize(9);

    gCtl[cWBCamera]   = MakeControl(kBoxX,        (short)(y0 + 26), kBoxX + 78,  (short)(y0 + 42), "Camera",   radioButProc);
    gCtl[cWBDaylight] = MakeControl(kBoxX + 84,   (short)(y0 + 26), kBoxX + 166, (short)(y0 + 42), "Daylight", radioButProc);
    gCtl[cWBAuto]     = MakeControl(kBoxX + 172,  (short)(y0 + 26), kBoxX + 256, (short)(y0 + 42), "Auto",     radioButProc);
    SetRect(&r, kBoxX, (short)(y0 + 68), kBoxX + kBox, (short)(y0 + 88));
    gCtl[cBright] = NewControl(gWin, &r, (ConstStr255Param)"\000", true, 0,
                               -kBrightSteps, kBrightSteps,
                               kControlSliderProc + kControlSliderLiveFeedback, 0);
    gCtl[cConLinear]  = MakeControl(kBoxX,        (short)(y0 + 114), kBoxX + 78,  (short)(y0 + 130), "Linear", radioButProc);
    gCtl[cConMedium]  = MakeControl(kBoxX + 84,   (short)(y0 + 114), kBoxX + 166, (short)(y0 + 130), "Medium", radioButProc);
    gCtl[cConStrong]  = MakeControl(kBoxX + 172,  (short)(y0 + 114), kBoxX + 256, (short)(y0 + 130), "Strong", radioButProc);
    gCtl[cReset] = MakeControl(112, (short)(y0 + 162), 182, (short)(y0 + 182), "Reset", pushButProc);
    gCtl[cApply] = MakeControl(192, (short)(y0 + 162), 268, (short)(y0 + 182), "Apply", pushButProc);
    gSliderUPP = NewControlActionUPP(SliderAction);
    return true;
}

static void Invalidate(void)
{
    GrafPtr old;

    if (gWin == NULL || !gShown) return;
    GetPort(&old);
    SetPort(gWin);
    InvalRect(&gWin->portRect);
    SetPort(old);
}

void DevPal_Toggle(void)
{
    if (gWin == NULL && !CreatePalette()) return;
    gShown = !gShown;
    if (gShown) {
        gDocWin = (WindowPtr)-1L;       /* recompute on the next Sync */
        ShowWindow(gWin);
    } else {
        HideWindow(gWin);
    }
}

void DevPal_Sync(WindowPtr front)
{
    const NefDoc *d;
    WindowPtr     docWin;
    GrafPtr       old;

    if (!gShown) return;
    d = NefDoc_Get(front);
    docWin = d != NULL ? front : NULL;
    /* nothing changed: same picture, same copy, same applied settings */
    if (docWin == gDocWin && (d == NULL || (d->prev == gKeyPrev && d->zoom == gKeyZoom)) &&
        gKeyWB == NefDoc_GetRawSetting(kRawWB) &&
        gKeyBrightPct == NefDoc_GetRawSetting(kRawBrightness) &&
        gKeyCon == NefDoc_GetRawSetting(kRawContrast))
        return;

    /* the applied settings changed (Develop menu, Apply): follow them */
    if (gKeyWB != NefDoc_GetRawSetting(kRawWB) ||
        gKeyBrightPct != NefDoc_GetRawSetting(kRawBrightness) ||
        gKeyCon != NefDoc_GetRawSetting(kRawContrast) || docWin != gDocWin)
        TakeApplied();
    gKeyWB = NefDoc_GetRawSetting(kRawWB);
    gKeyBrightPct = NefDoc_GetRawSetting(kRawBrightness);
    gKeyCon = NefDoc_GetRawSetting(kRawContrast);
    gDocWin = docWin;
    gKeyPrev = d != NULL ? d->prev : NULL;
    gKeyZoom = d != NULL ? d->zoom : -2;

    Render(d);
    GetPort(&old);
    SetPort(gWin);
    SetControls();
    SetPort(old);
    Invalidate();
}

void DevPal_Click(WindowPtr w, const EventRecord *ev, WindowPtr front)
{
    Point         pt = ev->where;
    ControlHandle c = NULL;
    short         part, i, which = -1;

    if (!DevPal_IsWindow(w)) return;
    SetPort(w);
    GlobalToLocal(&pt);
    part = FindControl(pt, w, &c);
    if (c == NULL || part == 0) return;
    for (i = 0; i < cCount; i++) if (gCtl[i] == c) which = i;
    if (which < 0) return;

    if (which == cBright) {
        if (part == kControlIndicatorPart)
            TrackControl(c, pt, (ControlActionUPP)gSliderUPP);
        else
            TrackControl(c, pt, NULL);
        gBright = GetControlValue(c);
        Changed();
        return;
    }
    if (TrackControl(c, pt, NULL) == 0) return;
    switch (which) {
    case cWBCamera: case cWBDaylight: case cWBAuto:
        gWB = (short)(which - cWBCamera);
        Changed();
        break;
    case cConLinear: case cConMedium: case cConStrong:
        gCon = (short)(which - cConLinear);
        Changed();
        break;
    case cReset:
        TakeApplied();
        Changed();
        break;
    case cApply:
        if (NefDoc_Get(front) != NULL)
            NefDoc_ApplyRaw(front, gWB, StepsToPct(gBright), gCon);
        gDocWin = (WindowPtr)-1L;       /* refresh on the next Sync */
        break;
    }
}
