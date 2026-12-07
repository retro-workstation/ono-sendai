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
 * NefDoc.c - Ono-Sendai: document windows
 *
 * Milestone 2: open the NEF read-only, parse it with the portable core
 *              through an FSRead-backed ns_source.
 * Milestone 3: decode an embedded JPEG with the QuickTime Graphics Importer
 *              straight into an offscreen GWorld, rotated by the TIFF
 *              orientation and scaled; "Save JPEG..." writes a preview
 *              unchanged.
 * Milestone 4: zoom levels (fit, 1:4, 1:2, 1:1 of the largest preview),
 *              scroll bars, dragging the picture with the mouse, resizable
 *              window with zoom box, arrow keys to step through the NEFs of
 *              the folder. Pictures wider than ~4000 px use 16-bit GWorlds
 *              (classic QuickDraw allows at most $3FFF bytes per row).
 *
 * RAW step 2:   "Develop RAW" runs dcraw (raw/rawdev.c) in half-size mode
 *              and shows the result instead of the camera's JPEG preview.
 *
 * RAW step 3:   develop settings (white balance, brightness, contrast curve),
 *              "Save RAW as TIFF" in half and full size.
 *
 * Window layout:  info bar (top) | picture area | scroll bars right/bottom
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
#include <Menus.h>
#include <TextUtils.h>
#include <Gestalt.h>
#include <Events.h>
#include <FixMath.h>
#include <Components.h>
#include <ImageCompression.h>
#include <QuickTimeComponents.h>
#include <Movies.h>
#include <Navigation.h>
#include <StandardFile.h>
#include <AppleEvents.h>
#include <Script.h>

#include "OnoSendai.h"
#include "NefDoc.h"
#include "rawdev.h"

#define kInfoBarH     18          /* info bar above the picture          */
#define kSB           15          /* scroll bar width (16 minus overlap)  */
#define kMaxPreviewW  2000        /* "display" preview: ~1620 px          */
#define kMaxRowBytes  16000       /* QuickDraw limit is $3FFF             */
#define kTextWinW     500         /* window without picture               */
#define kTextWinH     300
#define kMinWinW      360
#define kLineHeight   14
#define kLeftMargin   12
#define kTopMargin    (kInfoBarH + 20)
#define kArrowStep    32
#define kKeyStep      48

#define FIX(n)        ((Fixed)((long)(n) << 16))

/* our own reasons for "no picture" (positive, unlike Toolbox OSErrs) */
enum { kImgNoQuickTime = 1, kImgNoPreview = 2, kImgReadError = 3, kImgTooWide = 4,
       kImgRawUnsupported = 5, kImgRawFailed = 6 };

static short             gStagger = 0;
static Boolean           gHasQuickTime = false;
static ControlActionUPP  gScrollUPP = NULL;
static rawdev_opts       gRawOpts;           /* develop settings (Develop menu) */
static WindowPtr         gTrackWin = NULL;   /* window whose bar is being tracked */

static pascal void ScrollAction(ControlHandle c, short part);

void NefDoc_Init(void)
{
    long resp;
    gHasQuickTime = Gestalt(gestaltQuickTime, &resp) == noErr;
    if (gHasQuickTime && EnterMovies() != noErr) gHasQuickTime = false;
    gScrollUPP = NewControlActionUPP(ScrollAction);
    rawdev_default_opts(&gRawOpts);
    gRawOpts.contrast = RAWDEV_CONTRAST_MEDIUM;   /* closer to the camera's JPEG */
}

/* ---- ns_source backed by the File Manager ---------------------------- */

static int MacRead(void *ctx, ns_u32 offset, void *buf, ns_u32 len)
{
    NefDoc *d = (NefDoc *)ctx;
    long    count = (long)len;
    OSErr   err;

    err = SetFPos(d->refNum, fsFromStart, (long)offset);
    if (err != noErr) return -1;
    err = FSRead(d->refNum, &count, buf);
    return (err == noErr && count == (long)len) ? 0 : -1;
}

/* ---- helpers --------------------------------------------------------- */

static void PToCStr(ConstStr255Param src, char *dst)
{
    short n = src[0];
    BlockMoveData(src + 1, dst, n);
    dst[n] = '\0';
}

static NefDoc *DocOf(WindowPtr w)
{
    return (NefDoc *)GetWRefCon(w);
}

Boolean NefDoc_IsDocWindow(WindowPtr w)
{
    return w != NULL && ((WindowPeek)w)->windowKind == userKind && GetWRefCon(w) != 0;
}

static Boolean SameFile(const FSSpec *a, const FSSpec *b)
{
    return a->vRefNum == b->vRefNum && a->parID == b->parID &&
           EqualString(a->name, b->name, false, true);
}

static Boolean IsNEFName(ConstStr255Param name)
{
    short n = name[0];
    if (n < 4) return false;
    return name[n - 3] == '.' &&
           (name[n - 2] == 'N' || name[n - 2] == 'n') &&
           (name[n - 1] == 'E' || name[n - 1] == 'e') &&
           (name[n]     == 'F' || name[n]     == 'f');
}

static short Min(long a, long b) { return (short)(a < b ? a : b); }

/* "1/200 s", "2 s" */
static void FormatExposure(const nef_info *i, char *out)
{
    out[0] = '\0';
    if (i->exposure_num == 0 || i->exposure_den == 0) return;
    if (i->exposure_num < i->exposure_den)
        sprintf(out, "1/%lu s", (unsigned long)
                ((i->exposure_den + i->exposure_num / 2) / i->exposure_num));
    else
        sprintf(out, "%lu s", (unsigned long)(i->exposure_num / i->exposure_den));
}

/* value with one decimal, integer arithmetic only (no FPU on many 68k Macs) */
static void FormatDec1(ns_u32 num, ns_u32 den, char *out)
{
    ns_u32 v10;
    out[0] = '\0';
    if (den == 0 || num > 400000000UL) return;
    v10 = (num * 10 + den / 2) / den;
    if (v10 % 10 == 0) sprintf(out, "%lu", (unsigned long)(v10 / 10));
    else sprintf(out, "%lu.%lu", (unsigned long)(v10 / 10), (unsigned long)(v10 % 10));
}

static void FormatAperture(const nef_info *i, char *out)
{
    FormatDec1(i->fnumber_num, i->fnumber_den, out);
    if (out[0] && strchr(out, '.') == NULL) strcat(out, ".0");   /* f/3.0 */
}

/* "YYYY:MM:DD HH:MM:SS" -> "YYYY-MM-DD HH:MM" (ISO 8601) */
static void FormatDate(const char *exif, char *out)
{
    if (strlen(exif) < 16) { strcpy(out, exif); return; }
    sprintf(out, "%.4s-%.2s-%.2s %.5s", exif, exif + 5, exif + 8, exif + 11);
}

static const char *OrientationText(ns_u16 o)
{
    switch (o) {
    case 1: return "Landscape";
    case 3: return "Rotated 180\241";
    case 6: return "Portrait (rotated 90\241 clockwise)";
    case 8: return "Portrait (rotated 90\241 counter-clockwise)";
    }
    return "unknown";
}

static const char *ZoomText(short zoom)
{
    switch (zoom) {
    case kZoom14: return "1:4";
    case kZoom12: return "1:2";
    case kZoom11: return "1:1";
    case kZoomRaw: return "RAW";
    }
    return "Fit";
}

static void ImageErrorText(OSErr err, char *out)
{
    switch (err) {
    case kImgNoQuickTime: strcpy(out, "QuickTime is not installed."); break;
    case kImgNoPreview:   strcpy(out, "The file contains no JPEG preview."); break;
    case kImgReadError:   strcpy(out, "The preview could not be read."); break;
    case kImgTooWide:     strcpy(out, "The preview is too wide for QuickDraw."); break;
    case kImgRawUnsupported: strcpy(out, "The raw data of this camera cannot be decoded."); break;
    case kImgRawFailed:   strcpy(out, "The raw data could not be developed. There may not be enough free memory (about 90 MB for half size, 200 MB for full size)."); break;
    case memFullErr:      strcpy(out, "Not enough memory for the preview."); break;
    default:              sprintf(out, "The preview could not be decoded (error %d).", err);
    }
}

/* ---- geometry -------------------------------------------------------- */

/* picture area inside the window, local coordinates */
static void AreaRect(WindowPtr w, Rect *r)
{
    *r = w->portRect;
    r->top    = (short)(r->top + kInfoBarH);
    r->right  = (short)(r->right - kSB);
    r->bottom = (short)(r->bottom - kSB);
}

static Boolean Rotated(const NefDoc *d)
{
    return d->info.orientation == 6 || d->info.orientation == 8;
}

/* preview size after rotation */
static void RotatedSize(const NefDoc *d, const nef_preview *pv, long *w, long *h)
{
    *w = Rotated(d) ? pv->height : pv->width;
    *h = Rotated(d) ? pv->width : pv->height;
}

/* Which preview to decode and at what (rotated) size for a zoom level.
   areaW/areaH matter for kZoomFit only. */
static const nef_preview *TargetFor(const NefDoc *d, short zoom, short areaW, short areaH,
                                    long *tw, long *th)
{
    const nef_preview *big  = nef_pick_largest(&d->info);
    const nef_preview *disp = nef_pick_display(&d->info, kMaxPreviewW);
    const nef_preview *pv;
    long fw = 0, fh = 0, w, h;

    if (big == NULL || disp == NULL) return NULL;
    RotatedSize(d, big, &fw, &fh);

    switch (zoom) {
    case kZoom14:
        *tw = fw / 4; *th = fh / 4;
        pv = (disp->width >= big->width / 4) ? disp : big;   /* small preview is enough */
        break;
    case kZoom12:
        *tw = fw / 2; *th = fh / 2; pv = big;
        break;
    case kZoom11:
        *tw = fw; *th = fh; pv = big;
        break;
    default:            /* fit the display preview into the area, never enlarge */
        pv = disp;
        RotatedSize(d, disp, &w, &h);
        if (w > areaW) { h = h * areaW / w; w = areaW; }
        if (h > areaH) { w = w * areaH / h; h = areaH; }
        *tw = w; *th = h;
    }
    return pv;
}

/* ---- decoding -------------------------------------------------------- */

/* Decode preview pv into a new GWorld of tw x th (already rotated size).
   The caller owns *outGw on success; d's current picture is not touched. */
static OSErr Decode(NefDoc *d, const nef_preview *pv, long tw, long th,
                    GWorldPtr *outGw, short *outDepth)
{
    Handle                  jpeg = NULL;
    GraphicsImportComponent gi = NULL;
    GWorldPtr               gw = NULL;
    PixMapHandle            pm;
    CGrafPtr                oldPort;
    GDHandle                oldDev;
    MatrixRecord            m;
    Rect                    nat, bounds;
    long                    w0, h0, rw = 0;
    short                   depth = 32;
    Fixed                   s;
    OSErr                   err = noErr;

    if (!gHasQuickTime) return kImgNoQuickTime;
    if (pv == NULL) return kImgNoPreview;
    if (tw < 1 || th < 1 || tw > 30000 || th > 30000) return kImgNoPreview;
    if (tw * 2 > kMaxRowBytes) return kImgTooWide;

    /* 1. JPEG bytes into a handle (app heap, else temporary memory) */
    jpeg = NewHandle((Size)pv->length);
    if (jpeg == NULL) jpeg = TempNewHandle((Size)pv->length, &err);
    if (jpeg == NULL) return memFullErr;
    HLock(jpeg);
    if (ns_src_read(&d->src, pv->offset, *jpeg, pv->length) != NS_OK) err = kImgReadError;
    HUnlock(jpeg);

    /* 2. Graphics Importer on that handle */
    if (err == noErr)
        err = (OSErr)OpenADefaultComponent(GraphicsImporterComponentType, kQTFileTypeJPEG, &gi);
    if (err == noErr) err = (OSErr)GraphicsImportSetDataHandle(gi, jpeg);
    if (err == noErr) err = (OSErr)GraphicsImportGetNaturalBounds(gi, &nat);

    /* 3. matrix: scale + rotate.  x' = x*m00 + y*m10 + m20,  y' = x*m01 + y*m11 + m21 */
    if (err == noErr) {
        w0 = nat.right - nat.left;
        h0 = nat.bottom - nat.top;
        rw = Rotated(d) ? h0 : w0;
        if (rw < 1 || rw > 32767) err = kImgNoPreview;
        /* QuickTime decodes full source rows at the destination depth before
           scaling, so the SOURCE width decides too: 5568 px at 32 bit would
           need 22272 bytes per row (limit $3FFF) -> Thousands of colours. */
        if (tw * 4 > kMaxRowBytes || w0 * 4 > kMaxRowBytes || h0 * 4 > kMaxRowBytes)
            depth = 16;
    }
    if (err == noErr) {
        s = FixRatio((short)tw, (short)rw);
        SetIdentityMatrix(&m);
        switch (d->info.orientation) {
        case 6:     /* rotate 90 deg clockwise */
            m.matrix[0][0] = 0;  m.matrix[1][0] = -s; m.matrix[2][0] = FIX(tw);
            m.matrix[0][1] = s;  m.matrix[1][1] = 0;
            break;
        case 8:     /* rotate 90 deg counter-clockwise */
            m.matrix[0][0] = 0;  m.matrix[1][0] = s;
            m.matrix[0][1] = -s; m.matrix[1][1] = 0;  m.matrix[2][1] = FIX(th);
            break;
        case 3:     /* rotate 180 deg */
            m.matrix[0][0] = -s; m.matrix[2][0] = FIX(tw);
            m.matrix[1][1] = -s; m.matrix[2][1] = FIX(th);
            break;
        default:
            m.matrix[0][0] = s;  m.matrix[1][1] = s;
        }

        /* 4. offscreen: temporary memory first, then the application heap */
        SetRect(&bounds, 0, 0, (short)tw, (short)th);
        err = NewGWorld(&gw, depth, &bounds, NULL, NULL, useTempMem);
        if (err != noErr) err = NewGWorld(&gw, depth, &bounds, NULL, NULL, 0);
    }
    if (err == noErr) err = (OSErr)GraphicsImportSetGWorld(gi, (CGrafPtr)gw, NULL);
    if (err == noErr) err = (OSErr)GraphicsImportSetMatrix(gi, &m);
    if (err == noErr) {
        pm = GetGWorldPixMap(gw);
        LockPixels(pm);
        GetGWorld(&oldPort, &oldDev);
        SetGWorld(gw, NULL);
        EraseRect(&bounds);
        SetGWorld(oldPort, oldDev);
        err = (OSErr)GraphicsImportDraw(gi);
        UnlockPixels(pm);
    }

    if (gi != NULL) CloseComponent(gi);
    DisposeHandle(jpeg);
    if (err != noErr) {
        if (gw != NULL) DisposeGWorld(gw);
        return err;
    }
    *outGw = gw;
    *outDepth = depth;
    return noErr;
}

/* f x f box filter: 16-bit (x555) GWorld sw x sh -> new 32-bit GWorld.
   Used for 1:2 because QuickTime cannot scale sources wider than ~4000 px
   (its full-width intermediate rows exceed the QuickDraw limit). */
static OSErr Reduce(GWorldPtr src, long sw, long sh, short f,
                    GWorldPtr *outGw, long *ow, long *oh)
{
    GWorldPtr    dst = NULL;
    PixMapHandle sp, dp;
    Ptr          sbase, dbase;
    long         srb, drb, dw = sw / f, dh = sh / f, x, y, i, j, n = (long)f * f;
    Rect         b;
    OSErr        err;

    if (dw * 4 > kMaxRowBytes) return kImgTooWide;
    SetRect(&b, 0, 0, (short)dw, (short)dh);
    err = NewGWorld(&dst, 32, &b, NULL, NULL, useTempMem);
    if (err != noErr) err = NewGWorld(&dst, 32, &b, NULL, NULL, 0);
    if (err != noErr) return err;

    sp = GetGWorldPixMap(src);
    dp = GetGWorldPixMap(dst);
    LockPixels(sp);
    LockPixels(dp);
    sbase = GetPixBaseAddr(sp);
    dbase = GetPixBaseAddr(dp);
    srb = (**sp).rowBytes & 0x3FFF;
    drb = (**dp).rowBytes & 0x3FFF;

    for (y = 0; y < dh; y++) {
        UInt32 *drow = (UInt32 *)(dbase + y * drb);
        for (x = 0; x < dw; x++) {
            long r = 0, g = 0, bl = 0;
            for (j = 0; j < f; j++) {
                UInt16 *srow = (UInt16 *)(sbase + (y * f + j) * srb) + x * f;
                for (i = 0; i < f; i++) {
                    UInt16 p = srow[i];
                    r  += (p >> 10) & 31;
                    g  += (p >> 5) & 31;
                    bl += p & 31;
                }
            }
            r  = r  * 255 / (31 * n);
            g  = g  * 255 / (31 * n);
            bl = bl * 255 / (31 * n);
            drow[x] = ((UInt32)r << 16) | ((UInt32)g << 8) | (UInt32)bl;
        }
    }
    UnlockPixels(dp);
    UnlockPixels(sp);
    *outGw = dst;
    *ow = dw;
    *oh = dh;
    return noErr;
}

/* ---- the developed picture and its reduced views ---------------------- */

/* dispose of the picture shown, unless it is the developed picture itself */
static void DropView(NefDoc *d)
{
    if (d->gw != NULL && d->gw != d->rawGw) DisposeGWorld(d->gw);
    d->gw = NULL;
}

static void DropRaw(NefDoc *d)
{
    if (d->rawGw != NULL) {
        if (d->gw == d->rawGw) d->gw = NULL;
        DisposeGWorld(d->rawGw);
        d->rawGw = NULL;
    }
    d->rawW = d->rawH = 0;
}

/* Reduce a 32-bit GWorld of sw x sh to dw x dh (smaller) by averaging the
   source pixels that fall into each target pixel. */
static OSErr Shrink32(GWorldPtr src, long sw, long sh, long dw, long dh, GWorldPtr *outGw)
{
    GWorldPtr    dst = NULL;
    PixMapHandle sp, dp;
    Ptr          sbase, dbase;
    long         srb, drb, x, y, i, j, *xs;
    Rect         b;
    OSErr        err;

    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    xs = (long *)NewPtr((Size)(dw + 1) * sizeof(long));
    if (xs == NULL) return memFullErr;
    for (x = 0; x <= dw; x++) xs[x] = x * sw / dw;

    SetRect(&b, 0, 0, (short)dw, (short)dh);
    err = NewGWorld(&dst, 32, &b, NULL, NULL, useTempMem);
    if (err != noErr) err = NewGWorld(&dst, 32, &b, NULL, NULL, 0);
    if (err != noErr) { DisposePtr((Ptr)xs); return err; }

    sp = GetGWorldPixMap(src);
    dp = GetGWorldPixMap(dst);
    LockPixels(sp);
    LockPixels(dp);
    sbase = GetPixBaseAddr(sp);
    dbase = GetPixBaseAddr(dp);
    srb = (**sp).rowBytes & 0x3FFF;
    drb = (**dp).rowBytes & 0x3FFF;

    for (y = 0; y < dh; y++) {
        UInt32 *drow = (UInt32 *)(dbase + y * drb);
        long    y0 = y * sh / dh, y1 = (y + 1) * sh / dh;
        if (y1 <= y0) y1 = y0 + 1;
        for (x = 0; x < dw; x++) {
            unsigned long r = 0, g = 0, bl = 0, n;
            long x0 = xs[x], x1 = xs[x + 1];
            if (x1 <= x0) x1 = x0 + 1;
            n = (unsigned long)((x1 - x0) * (y1 - y0));
            for (j = y0; j < y1; j++) {
                UInt32 *srow = (UInt32 *)(sbase + j * srb);
                for (i = x0; i < x1; i++) {
                    UInt32 p = srow[i];
                    r  += (p >> 16) & 255;
                    g  += (p >> 8) & 255;
                    bl += p & 255;
                }
            }
            drow[x] = ((UInt32)(r / n) << 16) | ((UInt32)(g / n) << 8) | (UInt32)(bl / n);
        }
    }
    UnlockPixels(dp);
    UnlockPixels(sp);
    DisposePtr((Ptr)xs);
    *outGw = dst;
    return noErr;
}

/* make d->gw show the developed picture as d->rawView asks; areaW/areaH
   matter for kZoomFit only */
static OSErr MakeRawView(NefDoc *d, short areaW, short areaH)
{
    GWorldPtr gw = NULL;
    long      w = d->rawW, h = d->rawH;
    OSErr     err;

    if (d->rawGw == NULL) return kImgRawFailed;
    if (d->rawView == kZoom14) {
        w /= 2; h /= 2;
    } else if (d->rawView == kZoomFit) {
        if (areaW < 16) areaW = 16;
        if (areaH < 16) areaH = 16;
        if (w > areaW) { h = h * areaW / w; w = areaW; }
        if (h > areaH) { w = w * areaH / h; h = areaH; }
    }
    if (w == d->rawW && h == d->rawH) {
        DropView(d);
        d->gw = d->rawGw;
    } else {
        SetCursor(*GetCursor(watchCursor));
        err = Shrink32(d->rawGw, d->rawW, d->rawH, w, h, &gw);
        InitCursor();
        if (err != noErr) return err;
        DropView(d);
        d->gw = gw;
    }
    d->imgW  = (short)w;
    d->imgH  = (short)h;
    d->depth = 32;
    return noErr;
}

static OSErr DecodeZoom(NefDoc *d, short zoom, short areaW, short areaH)
{
    const nef_preview *pv;
    GWorldPtr gw = NULL, full = NULL;
    long      tw = 0, th = 0, fw, fh, t0;
    short     depth = 32;
    OSErr     err;

    if (!gHasQuickTime) return kImgNoQuickTime;
    pv = TargetFor(d, zoom, areaW, areaH, &tw, &th);
    if (pv == NULL) return kImgNoPreview;
    SetCursor(*GetCursor(watchCursor));
    t0 = TickCount();

    RotatedSize(d, pv, &fw, &fh);
    if (tw < fw && (long)pv->width * 4 > kMaxRowBytes) {
        /* wide source that must be scaled: decode 1:1, reduce ourselves */
        short f = (short)((fw + tw / 2) / tw);
        err = Decode(d, pv, fw, fh, &full, &depth);
        if (err == noErr) {
            err = Reduce(full, fw, fh, f, &gw, &tw, &th);
            DisposeGWorld(full);
            depth = 32;
        }
    } else {
        err = Decode(d, pv, tw, th, &gw, &depth);
    }
    InitCursor();
    if (err != noErr) return err;

    DropView(d);                        /* back to the camera preview */
    DropRaw(d);
    d->gw    = gw;
    d->imgW  = (short)tw;
    d->imgH  = (short)th;
    d->depth = depth;
    d->shown = (int)(pv - d->info.previews);
    d->ticks = (long)(TickCount() - t0);
    return noErr;
}

/* ---- RAW development (dcraw, half size) ------------------------------- */

typedef struct RawSink {
    WindowPtr w;
    GWorldPtr gw;
    Ptr       base;
    long      rowBytes;
    short     imgW, imgH;
    long      lastTick;
} RawSink;

static int RawBegin(void *ctx, int width, int height)
{
    RawSink     *s = (RawSink *)ctx;
    PixMapHandle pm;
    Rect         b;
    OSErr        err;

    if (width < 1 || height < 1 || height > 30000 || (long)width * 4 > kMaxRowBytes) return 1;
    SetRect(&b, 0, 0, (short)width, (short)height);
    err = NewGWorld(&s->gw, 32, &b, NULL, NULL, useTempMem);
    if (err != noErr) err = NewGWorld(&s->gw, 32, &b, NULL, NULL, 0);
    if (err != noErr) { s->gw = NULL; return 1; }
    pm = GetGWorldPixMap(s->gw);
    LockPixels(pm);
    s->base = GetPixBaseAddr(pm);
    s->rowBytes = (**pm).rowBytes & 0x3FFF;
    s->imgW = (short)width;
    s->imgH = (short)height;
    return 0;
}

static int RawRow(void *ctx, int y, const unsigned char *rgb)
{
    RawSink *s = (RawSink *)ctx;
    UInt32  *dst = (UInt32 *)(s->base + (long)y * s->rowBytes);
    short    x;

    for (x = 0; x < s->imgW; x++, rgb += 3)
        dst[x] = ((UInt32)rgb[0] << 16) | ((UInt32)rgb[1] << 8) | (UInt32)rgb[2];
    return 0;
}

/* progress bar in the info bar; Command-period cancels */
static int RawProgress(void *ctx, int percent)
{
    RawSink    *s = (RawSink *)ctx;
    const char *t = "Developing RAW\311   Command-. cancels";
    EventRecord ev;
    Rect        bar, fill;
    short       winW;
    long        now = TickCount();

    if (percent > 0 && now - s->lastTick < 15) return 0;
    s->lastTick = now;

    SetPort(s->w);
    winW = (short)(s->w->portRect.right - s->w->portRect.left);
    SetRect(&bar, 0, 0, winW, kInfoBarH - 1);
    EraseRect(&bar);
    TextFont(applFont);
    TextSize(9);
    MoveTo(6, 12);
    DrawText(t, 0, (short)strlen(t));
    TextSize(10);
    SetRect(&bar, (short)(winW - 166), 4, (short)(winW - 6), 13);
    FrameRect(&bar);
    fill = bar;
    InsetRect(&fill, 1, 1);
    fill.right = (short)(fill.left + (long)(fill.right - fill.left) * percent / 100);
    PaintRect(&fill);

    if (GetNextEvent(keyDownMask | autoKeyMask, &ev) &&
        (ev.modifiers & cmdKey) && (ev.message & charCodeMask) == '.')
        return 1;
    return 0;
}

/* dcraw holds the raw data (2 bytes per pixel) in temporary memory, plus
   the picture: at half size another 2 bytes per pixel, at full size one
   strip at a time (about 32 MB, see raw/rawdev.c). Using up almost all of
   the machine's memory freezes Mac OS, and so does working in memory that
   virtual memory has to page in and out, so only real RAM counts here. */
static Boolean RawMemoryOK(const NefDoc *d, Boolean fullSize)
{
    unsigned long px = (unsigned long)d->info.raw_width * (unsigned long)d->info.raw_height;
    unsigned long img, need, avail, block, paged = 0;
    long          logical, physical;
    Size          grow;
    char          msg[200];

    if (px == 0) return true;                   /* size unknown: just try */
    img  = fullSize ? 32UL * 1024 * 1024 : px * 2;
    need = px * 2 + img + 16UL * 1024 * 1024;   /* + reserve for the system */
    if (Gestalt(gestaltLogicalRAMSize, &logical) == noErr &&
        Gestalt(gestaltPhysicalRAMSize, &physical) == noErr && logical > physical)
        paged = (unsigned long)(logical - physical);    /* virtual memory is on */
    block = (unsigned long)TempMaxMem(&grow);
    avail = (unsigned long)TempFreeMem();
    avail = avail > paged ? avail - paged : 0;
    block = block > paged ? block - paged : 0;
    if (avail >= need && block >= px * 2) return true;

    sprintf(msg, "About %lu MB of free memory are needed, %lu MB are available. "
                 "Quit other programs.",
            (need + 524288UL) / 1048576UL, avail / 1048576UL);
    ShowMessage(fullSize ? "Not enough memory to develop the picture at full size."
                         : "Not enough memory to develop the RAW file.", msg);
    return false;
}

static OSErr DevelopRaw(WindowPtr w, NefDoc *d, short areaW, short areaH)
{
    RawSink     s;
    rawdev_sink sink;
    rawdev_opts opts = gRawOpts;
    char        name[64];
    long        t0;
    int         rc;

    if (!RawMemoryOK(d, false)) return userCanceledErr;   /* told the user already */
    opts.half_size = 1;
    memset(&s, 0, sizeof s);
    s.w = w;
    sink.ctx = &s;
    sink.begin = RawBegin;
    sink.row = RawRow;
    sink.progress = RawProgress;
    PToCStr(d->spec.name, name);

    SetCursor(*GetCursor(watchCursor));
    t0 = TickCount();
    RawProgress(&s, 0);
    rawdev_want_preview(256);           /* copy for the develop palette */
    rc = rawdev_develop(&d->src, name, &opts, &sink);
    rawdev_want_preview(0);
    InitCursor();
    {
        rawdev_preview *p = rawdev_take_preview();
        if (rc == RAWDEV_OK && p != NULL) {
            rawdev_free_preview(d->prev);
            d->prev = p;
        } else {
            rawdev_free_preview(p);
        }
    }

    if (s.gw != NULL) UnlockPixels(GetGWorldPixMap(s.gw));
    if (rc != RAWDEV_OK) {
        if (s.gw != NULL) DisposeGWorld(s.gw);
        if (rc == RAWDEV_CANCELLED) return userCanceledErr;
        return rc == RAWDEV_ERR_UNSUPPORTED ? kImgRawUnsupported : kImgRawFailed;
    }
    DropView(d);
    DropRaw(d);
    d->rawGw = s.gw;
    d->rawW  = s.imgW;
    d->rawH  = s.imgH;
    d->ticks = (long)(TickCount() - t0);
    if (MakeRawView(d, areaW, areaH) != noErr) {     /* no memory for the */
        d->rawView = kZoom12;                         /* reduced copy: 1:2 */
        MakeRawView(d, areaW, areaH);
    }
    return noErr;
}

/* ---- scroll bars ------------------------------------------------------ */

static void LayoutControls(WindowPtr w, NefDoc *d)
{
    Rect r = w->portRect;

    if (d->hBar == NULL || d->vBar == NULL) return;
    MoveControl(d->hBar, (short)(r.left - 1), (short)(r.bottom - kSB));
    SizeControl(d->hBar, (short)(r.right - r.left - kSB + 2), 16);
    MoveControl(d->vBar, (short)(r.right - kSB), (short)(r.top + kInfoBarH - 1));
    SizeControl(d->vBar, 16, (short)(r.bottom - r.top - kInfoBarH - kSB + 2));
}

static void UpdateBars(WindowPtr w, NefDoc *d)
{
    Rect    a;
    short   maxX = 0, maxY = 0;
    Boolean active = ((WindowPeek)w)->hilited;

    AreaRect(w, &a);
    if (d->gw != NULL) {
        if (d->imgW > a.right - a.left)  maxX = (short)(d->imgW - (a.right - a.left));
        if (d->imgH > a.bottom - a.top)  maxY = (short)(d->imgH - (a.bottom - a.top));
    }
    if (d->scrollX > maxX) d->scrollX = maxX;
    if (d->scrollY > maxY) d->scrollY = maxY;
    if (d->scrollX < 0) d->scrollX = 0;
    if (d->scrollY < 0) d->scrollY = 0;
    if (d->hBar == NULL || d->vBar == NULL) return;

    SetControlMaximum(d->hBar, maxX);
    SetControlValue(d->hBar, d->scrollX);
    SetControlMaximum(d->vBar, maxY);
    SetControlValue(d->vBar, d->scrollY);
    HiliteControl(d->hBar, (active && maxX > 0) ? 0 : 255);
    HiliteControl(d->vBar, (active && maxY > 0) ? 0 : 255);
}

/* ---- drawing --------------------------------------------------------- */

static void DrawImage(WindowPtr w, NefDoc *d)
{
    PixMapHandle pm;
    Rect         a, src, dst;
    short        aw, ah, vw, vh;

    AreaRect(w, &a);
    aw = (short)(a.right - a.left);
    ah = (short)(a.bottom - a.top);
    vw = Min(d->imgW, aw);
    vh = Min(d->imgH, ah);

    /* centre a picture smaller than the area */
    dst.left   = (short)(a.left + (aw - vw) / 2);
    dst.top    = (short)(a.top + (ah - vh) / 2);
    dst.right  = (short)(dst.left + vw);
    dst.bottom = (short)(dst.top + vh);
    if (vw < aw || vh < ah) EraseRect(&a);

    SetRect(&src, d->scrollX, d->scrollY, (short)(d->scrollX + vw), (short)(d->scrollY + vh));
    pm = GetGWorldPixMap(d->gw);
    if (LockPixels(pm)) {
        ForeColor(blackColor);
        BackColor(whiteColor);
        CopyBits((BitMap *)*pm, &((GrafPtr)w)->portBits, &src, &dst, srcCopy, NULL);
        UnlockPixels(pm);
    }
}

static void ScrollTo(WindowPtr w, NefDoc *d, long x, long y)
{
    short ox = d->scrollX, oy = d->scrollY;

    d->scrollX = (short)(x < 0 ? 0 : (x > 32000 ? 32000 : x));
    d->scrollY = (short)(y < 0 ? 0 : (y > 32000 ? 32000 : y));
    UpdateBars(w, d);                    /* clamps */
    if (d->scrollX != ox || d->scrollY != oy) {
        SetPort(w);
        if (d->gw != NULL) DrawImage(w, d);
    }
}

static pascal void ScrollAction(ControlHandle c, short part)
{
    NefDoc *d;
    Rect    a;
    short   page, step;
    Boolean horiz;

    if (gTrackWin == NULL || !NefDoc_IsDocWindow(gTrackWin)) return;
    d = DocOf(gTrackWin);
    horiz = (c == d->hBar);
    AreaRect(gTrackWin, &a);
    page = (short)((horiz ? a.right - a.left : a.bottom - a.top) - kArrowStep);
    if (page < kArrowStep) page = kArrowStep;
    switch (part) {
    case kControlUpButtonPart:   step = -kArrowStep; break;
    case kControlDownButtonPart: step =  kArrowStep; break;
    case kControlPageUpPart:     step = (short)-page; break;
    case kControlPageDownPart:   step = page; break;
    default: return;
    }
    if (horiz) ScrollTo(gTrackWin, d, (long)d->scrollX + step, d->scrollY);
    else       ScrollTo(gTrackWin, d, d->scrollX, (long)d->scrollY + step);
}

static void InfoLine(short *y, const char *label, const char *value)
{
    MoveTo(kLeftMargin, *y);
    TextFace(bold);
    DrawText(label, 0, (short)strlen(label));
    TextFace(normal);
    MoveTo(kLeftMargin + 90, *y);
    DrawText(value, 0, (short)strlen(value));
    *y = (short)(*y + kLineHeight);
}

/* view without picture: the milestone-2 text listing plus the reason */
static void DrawDetails(WindowPtr w, NefDoc *d)
{
    const nef_info    *i = &d->info;
    const nef_preview *big = nef_pick_largest(i), *small = nef_pick_smallest(i, 320);
    char  buf[160], a[24], b[24];
    short y = kTopMargin;
    int   k;
    Rect  area;

    AreaRect(w, &area);
    EraseRect(&area);
    TextSize(10);
    PToCStr(d->spec.name, buf);
    InfoLine(&y, "File", buf);
    InfoLine(&y, "Camera", i->model[0] ? i->model : "unknown");
    if (i->lens[0]) InfoLine(&y, "Lens", i->lens);
    if (i->datetime[0]) { FormatDate(i->datetime, buf); InfoLine(&y, "Taken", buf); }

    buf[0] = '\0';
    FormatExposure(i, a);
    if (a[0]) { strcat(buf, a); strcat(buf, "   "); }
    FormatAperture(i, a);
    if (a[0]) { sprintf(b, "f/%s   ", a); strcat(buf, b); }
    FormatDec1(i->focal_num, i->focal_den, a);
    if (a[0]) { sprintf(b, "%s mm   ", a); strcat(buf, b); }
    if (i->iso) { sprintf(b, "ISO %lu", (unsigned long)i->iso); strcat(buf, b); }
    if (buf[0]) InfoLine(&y, "Exposure", buf);
    if (i->orientation) InfoLine(&y, "Orientation", OrientationText(i->orientation));
    if (i->raw_width) {
        sprintf(buf, "%lu x %lu pixels, %u bit", (unsigned long)i->raw_width,
                (unsigned long)i->raw_height, (unsigned)i->raw_bits);
        InfoLine(&y, "RAW data", buf);
    }

    y = (short)(y + kLineHeight / 2);
    sprintf(buf, "%d found", i->npreviews);
    InfoLine(&y, "Previews", buf);
    for (k = 0; k < i->npreviews; k++) {
        const nef_preview *p = &i->previews[k];
        sprintf(buf, "%u x %u, %lu KB  (%s)%s", (unsigned)p->width, (unsigned)p->height,
                (unsigned long)((p->length + 512) / 1024), p->where,
                p == big ? "  \321 largest" : (p == small ? "  \321 smallest" : ""));
        InfoLine(&y, "", buf);
    }

    y = (short)(y + kLineHeight / 2);
    ImageErrorText(d->imgErr, buf);
    MoveTo(kLeftMargin, y);
    TextFace(italic);
    DrawText(buf, 0, (short)strlen(buf));
    TextFace(normal);
}

/* "NIKON D500 * 70-200mm f/2.8 * 1/500 s f/2.8 ISO 900 * 2024-12-26 20:02"
   and on the right "1:2  2784 x 1856  6.1 s" */
static void DrawInfoBar(WindowPtr w, NefDoc *d)
{
    const nef_info *i = &d->info;
    char  left[200], right[80], a[32];
    Rect  bar;
    short winW = (short)(w->portRect.right - w->portRect.left);

    SetRect(&bar, 0, 0, winW, kInfoBarH - 1);
    EraseRect(&bar);
    MoveTo(0, kInfoBarH - 1);
    LineTo(winW, kInfoBarH - 1);

    strcpy(left, i->model[0] ? i->model : "NEF");
    if (i->lens[0]) { strcat(left, "  \245  "); strcat(left, i->lens); }
    FormatExposure(i, a);
    if (a[0]) { strcat(left, "  \245  "); strcat(left, a); }
    FormatAperture(i, a);
    if (a[0]) { strcat(left, "  f/"); strcat(left, a); }
    if (i->iso) { sprintf(a, "  ISO %lu", (unsigned long)i->iso); strcat(left, a); }
    if (i->datetime[0]) { FormatDate(i->datetime, a); strcat(left, "  \245  "); strcat(left, a); }

    if (d->gw != NULL)
        sprintf(right, "%s%s  %d x %d  %ld.%ld s",
                ZoomText(d->zoom),
                d->zoom != kZoomRaw ? "" :
                    d->rawView == kZoomFit ? " fit" : d->rawView == kZoom14 ? " 1:4" : " 1:2",
                d->imgW, d->imgH, d->ticks / 60, (d->ticks % 60) / 6);
    else
        right[0] = '\0';

    TextFont(applFont);
    TextSize(9);
    {
        /* narrow windows: shorten the left text with an ellipsis */
        short room = (short)(winW - 12 - TextWidth(right, 0, (short)strlen(right)) - 12);
        short n = (short)strlen(left);
        if (TextWidth(left, 0, n) > room) {
            while (n > 0 && TextWidth(left, 0, n) + CharWidth(0xC9) > room) n--;
            while (n > 0 && left[n - 1] == ' ') n--;
            left[n++] = '\311';
            left[n] = '\0';
        }
    }
    MoveTo(6, 12);
    DrawText(left, 0, (short)strlen(left));
    MoveTo((short)(winW - 6 - TextWidth(right, 0, (short)strlen(right))), 12);
    DrawText(right, 0, (short)strlen(right));
    TextSize(10);
}

void NefDoc_Draw(WindowPtr w)
{
    NefDoc *d = DocOf(w);

    if (d == NULL) return;
    SetPort(w);
    DrawInfoBar(w, d);
    if (d->gw != NULL) DrawImage(w, d);
    else DrawDetails(w, d);
    DrawControls(w);
    DrawGrowIcon(w);
}

/* ---- open / close ---------------------------------------------------- */

/* open + parse a NEF into d (no window). Returns 0 or shows an alert. */
static Boolean OpenFile(NefDoc *d, const FSSpec *spec, Boolean quiet)
{
    OSErr err;
    long  eof;
    int   perr;
    char  name[64], msg[160];

    d->spec = *spec;
    d->shown = -1;
    PToCStr(spec->name, name);

    err = FSpOpenDF(spec, fsRdPerm, &d->refNum);
    if (err == noErr) err = GetEOF(d->refNum, &eof);
    if (err != noErr) {
        if (!quiet) {
            sprintf(msg, "The file \322%s\323 cannot be opened.", name);
            ShowMessage(msg, "File system error.");
        }
        if (d->refNum != 0) FSClose(d->refNum);
        d->refNum = 0;
        return false;
    }
    d->src.ctx  = d;
    d->src.size = (ns_u32)eof;
    d->src.read = MacRead;
    perr = nef_parse(&d->src, &d->info);
    if (perr != NS_OK) {
        if (!quiet) {
            sprintf(msg, "\322%s\323 is not a readable NEF file.", name);
            ShowMessage(msg, ns_strerror(perr));
        }
        FSClose(d->refNum);
        d->refNum = 0;
        return false;
    }
    return true;
}

static void FreeDoc(NefDoc *d)
{
    if (d == NULL) return;
    DropView(d);
    DropRaw(d);
    rawdev_free_preview(d->prev);
    if (d->refNum != 0) FSClose(d->refNum);
    DisposePtr((Ptr)d);
}

OSErr NefDoc_Open(const FSSpec *spec)
{
    WindowPtr w;
    NefDoc   *d;
    Rect      r, screen;
    short     maxW, maxH, top, left, winW, winH, mbar;

    /* already open? bring it to the front */
    for (w = FrontWindow(); w != NULL; w = (WindowPtr)((WindowPeek)w)->nextWindow) {
        if (NefDoc_IsDocWindow(w) && SameFile(&DocOf(w)->spec, spec)) {
            SelectWindow(w);
            return noErr;
        }
    }

    d = (NefDoc *)NewPtrClear(sizeof(NefDoc));
    if (d == NULL) {
        ShowMessage("Not enough memory.", "Please give Ono-Sendai more memory in its Get Info window.");
        return memFullErr;
    }
    if (!OpenFile(d, spec, false)) { DisposePtr((Ptr)d); return noErr; }

    /* screen space for the picture: below the menu bar, room for title,
       info bar and scroll bars */
    screen = qd.screenBits.bounds;
    mbar = GetMBarHeight();
    maxW = (short)(screen.right - screen.left - 40 - kSB);
    maxH = (short)(screen.bottom - screen.top - mbar - 22 - kInfoBarH - kSB - 30);

    d->zoom = kZoomFit;
    d->imgErr = DecodeZoom(d, kZoomFit, maxW, maxH);

    if (d->gw != NULL) { winW = (short)(d->imgW + kSB); winH = (short)(d->imgH + kInfoBarH + kSB); }
    else               { winW = kTextWinW; winH = kTextWinH; }
    if (winW < kMinWinW) winW = kMinWinW;

    left = (short)(screen.left + 10 + gStagger * 20);
    top  = (short)(screen.top + mbar + 22 + gStagger * 20);
    if (top + winH > screen.bottom - 4 || left + winW > screen.right - 4) {
        left = (short)(screen.left + 10);
        top  = (short)(screen.top + mbar + 22);
    }
    gStagger = (short)((gStagger + 1) % 8);
    SetRect(&r, left, top, (short)(left + winW), (short)(top + winH));

    w = NewCWindow(NULL, &r, spec->name, true, zoomDocProc,
                   (WindowPtr)-1L, true, (long)d);
    if (w == NULL) {
        ShowMessage("The window cannot be opened.", "Not enough memory.");
        FreeDoc(d);
        return memFullErr;
    }
    SetPort(w);
    TextFont(applFont);
    TextSize(10);

    SetRect(&r, 0, 0, 16, 16);
    d->hBar = NewControl(w, &r, (ConstStr255Param)"\000", true, 0, 0, 0, scrollBarProc, 0);
    d->vBar = NewControl(w, &r, (ConstStr255Param)"\000", true, 0, 0, 0, scrollBarProc, 0);
    LayoutControls(w, d);
    UpdateBars(w, d);
    return noErr;
}

Boolean NefDoc_IsNEFName(ConstStr255Param name)
{
    return IsNEFName(name);
}

Boolean NefDoc_GetSpec(WindowPtr w, FSSpec *spec)
{
    if (!NefDoc_IsDocWindow(w)) return false;
    *spec = DocOf(w)->spec;
    return true;
}

const NefDoc *NefDoc_Get(WindowPtr w)
{
    return NefDoc_IsDocWindow(w) ? DocOf(w) : NULL;
}

OSErr NefDoc_ReadInfo(const FSSpec *spec, nef_info *info, long *fileSize)
{
    NefDoc *d = (NefDoc *)NewPtrClear(sizeof(NefDoc));

    if (d == NULL) return memFullErr;
    if (!OpenFile(d, spec, true)) { DisposePtr((Ptr)d); return kImgReadError; }
    *info = d->info;
    *fileSize = (long)d->src.size;
    FreeDoc(d);
    return noErr;
}

OSErr NefDoc_MakeThumb(const FSSpec *spec, short boxW, short boxH,
                       GWorldPtr *gw, short *w, short *h)
{
    NefDoc            *d;
    const nef_preview *pv;
    long               rw, rh, tw, th;
    short              depth;
    OSErr              err;

    *gw = NULL;
    d = (NefDoc *)NewPtrClear(sizeof(NefDoc));
    if (d == NULL) return memFullErr;
    if (!OpenFile(d, spec, true)) { DisposePtr((Ptr)d); return kImgNoPreview; }

    pv = nef_pick_smallest(&d->info, 120);
    err = kImgNoPreview;
    if (pv != NULL) {
        RotatedSize(d, pv, &rw, &rh);
        if (rw > 0 && rh > 0) {
            tw = boxW;
            th = rh * boxW / rw;
            if (th > boxH) { th = boxH; tw = rw * boxH / rh; }
            if (tw < 1) tw = 1;
            if (th < 1) th = 1;
            err = Decode(d, pv, tw, th, gw, &depth);
            if (err == noErr) { *w = (short)tw; *h = (short)th; }
        }
    }
    FreeDoc(d);                 /* closes the file; the GWorld belongs to the caller */
    return err;
}

void NefDoc_Close(WindowPtr w)
{
    NefDoc *d;

    if (!NefDoc_IsDocWindow(w)) return;
    d = DocOf(w);
    SetWRefCon(w, 0);
    DisposeWindow(w);            /* also disposes the scroll bars */
    FreeDoc(d);
}

void NefDoc_CloseAll(void)
{
    WindowPtr w = FrontWindow(), next;

    while (w != NULL) {
        next = (WindowPtr)((WindowPeek)w)->nextWindow;
        if (NefDoc_IsDocWindow(w)) NefDoc_Close(w);
        w = next;
    }
}

/* ---- milestone 4: events --------------------------------------------- */

void NefDoc_Activate(WindowPtr w, Boolean active)
{
    NefDoc *d;

    if (!NefDoc_IsDocWindow(w)) return;
    d = DocOf(w);
    SetPort(w);
    (void)active;
    UpdateBars(w, d);            /* hilites according to WindowRecord.hilited */
    DrawGrowIcon(w);
}

/* after the window size changed */
static void Resized(WindowPtr w, NefDoc *d)
{
    Rect a;

    SetPort(w);
    LayoutControls(w, d);
    AreaRect(w, &a);
    if (d->zoom == kZoomFit && d->gw != NULL)
        d->imgErr = DecodeZoom(d, kZoomFit, (short)(a.right - a.left), (short)(a.bottom - a.top));
    else if (d->zoom == kZoomRaw && d->rawView == kZoomFit && d->rawGw != NULL)
        MakeRawView(d, (short)(a.right - a.left), (short)(a.bottom - a.top));
    UpdateBars(w, d);
    InvalRect(&w->portRect);
}

void NefDoc_Grow(WindowPtr w, Point where)
{
    Rect limits;
    long size;

    if (!NefDoc_IsDocWindow(w)) return;
    SetRect(&limits, 200, 120, 32000, 32000);
    size = GrowWindow(w, where, &limits);
    if (size != 0) {
        SizeWindow(w, LoWord(size), HiWord(size), true);
        Resized(w, DocOf(w));
    }
}

void NefDoc_ZoomBox(WindowPtr w, Point where, short part)
{
    if (!NefDoc_IsDocWindow(w)) return;
    if (TrackBox(w, where, part)) {
        SetPort(w);
        EraseRect(&w->portRect);
        ZoomWindow(w, part, false);
        Resized(w, DocOf(w));
    }
}

void NefDoc_Click(WindowPtr w, const EventRecord *ev)
{
    NefDoc       *d;
    Point         pt = ev->where, now, last;
    ControlHandle c = NULL;
    short         part;
    Rect          a;

    if (!NefDoc_IsDocWindow(w)) return;
    d = DocOf(w);
    SetPort(w);
    GlobalToLocal(&pt);

    part = FindControl(pt, w, &c);
    if (c != NULL && part != 0) {
        if (part == kControlIndicatorPart) {
            if (TrackControl(c, pt, NULL) != 0) {
                if (c == d->hBar) ScrollTo(w, d, GetControlValue(c), d->scrollY);
                else              ScrollTo(w, d, d->scrollX, GetControlValue(c));
            }
        } else {
            gTrackWin = w;
            TrackControl(c, pt, gScrollUPP);
            gTrackWin = NULL;
        }
        return;
    }

    /* drag the picture with the mouse ("hand") when it is larger than the area */
    AreaRect(w, &a);
    if (d->gw != NULL && PtInRect(pt, &a) &&
        (d->imgW > a.right - a.left || d->imgH > a.bottom - a.top)) {
        last = pt;
        while (StillDown()) {
            GetMouse(&now);
            if (now.h != last.h || now.v != last.v) {
                ScrollTo(w, d, (long)d->scrollX + (last.h - now.h),
                               (long)d->scrollY + (last.v - now.v));
                last = now;
            }
        }
    }
}

short NefDoc_GetZoom(WindowPtr w)
{
    return NefDoc_IsDocWindow(w) ? DocOf(w)->zoom : -1;
}

/* zoom: kZoomRaw develops the RAW file; while a developed picture is
   shown, kZoomFit/kZoom14/kZoom12 only change its scale (1:1 does not exist
   for it), unless leaveRaw asks for the camera preview again. */
static void SetZoomEx(WindowPtr w, short zoom, Boolean force, Boolean leaveRaw)
{
    NefDoc *d;
    Rect    a;
    long    cx, cy, oldW, oldH;
    short   aw, ah;
    Boolean rawScale;
    OSErr   err;
    char    msg[120];

    if (!NefDoc_IsDocWindow(w)) return;
    d = DocOf(w);
    rawScale = d->zoom == kZoomRaw && zoom != kZoomRaw && !leaveRaw && d->rawGw != NULL;
    if (rawScale && zoom == kZoom11) return;
    if (rawScale && !force && zoom == d->rawView) return;
    if (!rawScale && !force && zoom == d->zoom && d->gw != NULL) return;
    SetPort(w);
    AreaRect(w, &a);
    aw = (short)(a.right - a.left);
    ah = (short)(a.bottom - a.top);

    /* keep the centre of the view */
    oldW = d->imgW > 0 ? d->imgW : 1;
    oldH = d->imgH > 0 ? d->imgH : 1;
    cx = (long)d->scrollX + Min(d->imgW, aw) / 2;
    cy = (long)d->scrollY + Min(d->imgH, ah) / 2;

    if (rawScale) {
        short old = d->rawView;
        d->rawView = zoom;
        err = MakeRawView(d, aw, ah);
        if (err != noErr) d->rawView = old;
        zoom = kZoomRaw;
    } else if (zoom == kZoomRaw) {
        if (d->zoom != kZoomRaw) d->rawView = kZoomFit;    /* whole picture first */
        err = DevelopRaw(w, d, aw, ah);
    } else {
        err = DecodeZoom(d, zoom, aw, ah);
    }
    if (err != noErr) {
        InvalRect(&w->portRect);            /* progress bar -> info bar again */
        if (err == userCanceledErr) return;
        ImageErrorText(err, msg);
        ShowMessage(zoom == kZoomRaw && !rawScale ? "The RAW file could not be developed."
                                                  : "This zoom level is not possible.", msg);
        return;
    }
    d->zoom = zoom;
    d->imgErr = noErr;
    d->scrollX = (short)(cx * d->imgW / oldW - aw / 2);
    d->scrollY = (short)(cy * d->imgH / oldH - ah / 2);
    UpdateBars(w, d);
    InvalRect(&w->portRect);
}

void NefDoc_SetZoom(WindowPtr w, short zoom)
{
    SetZoomEx(w, zoom, false, false);
}

void NefDoc_DevelopRaw(WindowPtr w)
{
    SetZoomEx(w, kZoomRaw, true, false);
}

void NefDoc_ShowCameraPreview(WindowPtr w)
{
    if (NefDoc_GetZoom(w) == kZoomRaw) SetZoomEx(w, kZoomFit, true, true);
}

void NefDoc_ApplyRaw(WindowPtr w, short wb, short brightness, short contrast)
{
    gRawOpts.wb = wb;
    gRawOpts.brightness = brightness;
    gRawOpts.contrast = contrast;
    if (NefDoc_IsDocWindow(w)) SetZoomEx(w, kZoomRaw, true, false);
}

short NefDoc_GetRawSetting(short which)
{
    switch (which) {
    case kRawWB:         return (short)gRawOpts.wb;
    case kRawBrightness: return (short)gRawOpts.brightness;
    case kRawContrast:   return (short)gRawOpts.contrast;
    }
    return 0;
}

void NefDoc_SetRawSetting(WindowPtr front, short which, short value)
{
    switch (which) {
    case kRawWB:         gRawOpts.wb = value; break;
    case kRawBrightness: gRawOpts.brightness = value; break;
    case kRawContrast:   gRawOpts.contrast = value; break;
    }
    if (NefDoc_IsDocWindow(front) && DocOf(front)->zoom == kZoomRaw)
        SetZoomEx(front, kZoomRaw, true, false);        /* show the effect */
}

/* ---- milestone 4: step through the NEFs of the folder ---------------- */

/* Find the previous (delta < 0) or next (delta > 0) NEF in cur's folder,
   in catalog (= alphabetical) order. */
static Boolean FindSibling(const FSSpec *cur, short delta, FSSpec *out)
{
    CInfoPBRec pb;
    Str255     name, prev;
    short      idx;
    Boolean    found = false, havePrev = false;

    for (idx = 1; ; idx++) {
        memset(&pb, 0, sizeof pb);
        pb.hFileInfo.ioNamePtr   = name;
        pb.hFileInfo.ioVRefNum   = cur->vRefNum;
        pb.hFileInfo.ioDirID     = cur->parID;
        pb.hFileInfo.ioFDirIndex = idx;
        if (PBGetCatInfoSync(&pb) != noErr) break;
        if (pb.hFileInfo.ioFlAttrib & ioDirMask) continue;
        if (!IsNEFName(name)) continue;
        if (EqualString(name, cur->name, false, true)) {
            if (delta < 0) {
                if (!havePrev) return false;
                return FSMakeFSSpec(cur->vRefNum, cur->parID, prev, out) == noErr;
            }
            found = true;
            continue;
        }
        if (found && delta > 0)
            return FSMakeFSSpec(cur->vRefNum, cur->parID, name, out) == noErr;
        BlockMoveData(name, prev, name[0] + 1);
        havePrev = true;
    }
    return false;
}

static void Navigate(WindowPtr w, short delta)
{
    NefDoc *d = DocOf(w), *nd;
    FSSpec  spec;
    Rect    a;

    if (!FindSibling(&d->spec, delta, &spec)) { SysBeep(5); return; }

    nd = (NefDoc *)NewPtrClear(sizeof(NefDoc));
    if (nd == NULL) { SysBeep(5); return; }
    if (!OpenFile(nd, &spec, false)) { DisposePtr((Ptr)nd); return; }

    SetPort(w);
    AreaRect(w, &a);
    nd->zoom = (d->zoom == kZoomRaw) ? kZoomFit : d->zoom;   /* developing takes too long for browsing */
    nd->imgErr = DecodeZoom(nd, nd->zoom, (short)(a.right - a.left), (short)(a.bottom - a.top));
    if (nd->imgErr != noErr && nd->zoom != kZoomFit) {      /* fall back to fit */
        nd->zoom = kZoomFit;
        nd->imgErr = DecodeZoom(nd, kZoomFit, (short)(a.right - a.left), (short)(a.bottom - a.top));
    }

    /* swap the document in the window; the scroll bars stay */
    nd->hBar = d->hBar;
    nd->vBar = d->vBar;
    d->hBar = d->vBar = NULL;
    SetWRefCon(w, (long)nd);
    FreeDoc(d);
    SetWTitle(w, spec.name);
    UpdateBars(w, nd);
    InvalRect(&w->portRect);
}

Boolean NefDoc_Key(WindowPtr w, unsigned char key)
{
    NefDoc *d;

    if (!NefDoc_IsDocWindow(w)) return false;
    d = DocOf(w);
    SetPort(w);
    switch (key) {
    case 0x1C: Navigate(w, -1); return true;                                   /* left  */
    case 0x1D: Navigate(w, +1); return true;                                   /* right */
    case 0x1E: ScrollTo(w, d, d->scrollX, (long)d->scrollY - kKeyStep); return true; /* up */
    case 0x1F: ScrollTo(w, d, d->scrollX, (long)d->scrollY + kKeyStep); return true; /* down */
    }
    return false;
}

/* ---- "Save JPEG..." ------------------------------------------------- */

#define kJPEGType     'JPEG'
#define kJPEGCreator  'ogle'      /* PictureViewer (QuickTime) */

Boolean NefDoc_CanSave(WindowPtr w)
{
    return NefDoc_IsDocWindow(w) && nef_pick_largest(&DocOf(w)->info) != NULL;
}

static int MacWrite(void *ctx, const void *buf, ns_u32 len)
{
    long  count = (long)len;
    OSErr err = FSWrite(*(short *)ctx, &count, buf);
    return (err == noErr && count == (long)len) ? 0 : -1;
}

/* "9AF_0820-04.NEF" -> "9AF_0820-04.jpg" or "9AF_0820-04_1620.jpg"
   (suffix = width for the Mac OS 9 copy), within the 31-character HFS limit */
static void DefaultJPEGName(ConstStr255Param nef, unsigned width, Str255 out)
{
    char  suffix[16];
    short n = nef[0], k;

    if (width) sprintf(suffix, "_%u.jpg", width); else strcpy(suffix, ".jpg");
    k = (short)strlen(suffix);
    if (n >= 4 && nef[n - 3] == '.') n = (short)(n - 4);    /* drop ".NEF" */
    if (n > 31 - k) n = (short)(31 - k);
    BlockMoveData(nef + 1, out + 1, n);
    BlockMoveData(suffix, out + 1 + n, k);
    out[0] = (unsigned char)(n + k);
}

static OSErr WriteJPEG(NefDoc *d, const nef_preview *pv, const FSSpec *spec, Boolean replacing)
{
    short ref = 0;
    OSErr err;
    int   cerr;

    if (replacing) FSpDelete(spec);
    err = FSpCreate(spec, kJPEGCreator, kJPEGType, smSystemScript);
    if (err == noErr) err = FSpOpenDF(spec, fsRdWrPerm, &ref);
    if (err != noErr) return err;

    SetCursor(*GetCursor(watchCursor));
    cerr = nef_copy_preview(&d->src, pv, MacWrite, &ref);
    InitCursor();
    if (cerr == NS_OK) err = SetEOF(ref, (long)pv->length);
    else err = (cerr == NS_ERR_WRITE) ? dskFulErr : ioErr;
    FSClose(ref);
    if (err != noErr) FSpDelete(spec);       /* no half-written files */
    else FlushVol(NULL, spec->vRefNum);
    return err;
}

void NefDoc_SaveJPEG(WindowPtr w, Boolean forMacOS9)
{
    NefDoc            *d;
    const nef_preview *pv;
    Str255             name;
    FSSpec             spec;
    Boolean            ok = false;
    OSErr              err = noErr;
    char               msg[120];

    if (!NefDoc_CanSave(w)) return;
    d  = DocOf(w);
    pv = forMacOS9 ? nef_pick_display(&d->info, kMaxPreviewW) : nef_pick_largest(&d->info);
    if (pv == NULL) return;
    DefaultJPEGName(d->spec.name, forMacOS9 ? pv->width : 0, name);

#if TARGET_CPU_PPC
    if (AppHasNavServices()) {
        NavDialogOptions opts;
        NavReplyRecord   reply;

        NavGetDefaultDialogOptions(&opts);
        opts.dialogOptionFlags |= kNavNoTypePopup;
        opts.dialogOptionFlags &= ~kNavAllowStationery;
        BlockMoveData(name, opts.savedFileName, name[0] + 1);
        CToPStr("Ono-Sendai", opts.clientName);
        CToPStr(forMacOS9 ? "Save JPEG for Mac OS 9" : "Save Preview as JPEG", opts.windowTitle);

        err = NavPutFile(NULL, &reply, &opts, NULL, kJPEGType, kJPEGCreator, NULL);
        if (err == noErr && reply.validRecord) {
            AEKeyword key;
            DescType  type;
            Size      size;
            err = AEGetNthPtr(&reply.selection, 1, typeFSS, &key, &type,
                              &spec, sizeof spec, &size);
            if (err == noErr) {
                err = WriteJPEG(d, pv, &spec, reply.replacing);
                ok = (err == noErr);
                if (ok) NavCompleteSave(&reply, kNavTranslateInPlace);
            }
            NavDisposeReply(&reply);
        } else if (err == userCanceledErr) {
            err = noErr;
        }
    } else
#endif
    {
        StandardFileReply sf;
        Str255 prompt;
        CToPStr("Save preview as JPEG:", prompt);
        StandardPutFile(prompt, name, &sf);
        if (sf.sfGood) {
            err = WriteJPEG(d, pv, &sf.sfFile, sf.sfReplacing);
            ok = (err == noErr);
        }
    }

    if (!ok && err != noErr) {
        sprintf(msg, "The JPEG file could not be saved (error %d).", err);
        ShowMessage(msg, err == dskFulErr ? "The volume is full." : "");
    }
}

/* ---- "Save RAW as TIFF..." --------------------------------------------- */

#define kTIFFType  'TIFF'
#define kTiffHead  192          /* header + IFD + extra values */

typedef struct TiffSink {
    RawSink rs;                 /* first member: RawProgress() uses it */
    short   ref;
    long    width, height;
    OSErr   err;
} TiffSink;

#if TARGET_CPU_PPC
static NavReplyRecord gSaveReply;
#endif
static Boolean gSaveNav = false;

/* Ask where to save. Call FinishSave() afterwards when this returned true. */
static Boolean AskSaveFile(ConstStr255Param defName, const char *title, OSType type,
                           FSSpec *spec, Boolean *replacing)
{
#if TARGET_CPU_PPC
    if (AppHasNavServices()) {
        NavDialogOptions opts;
        AEKeyword key;
        DescType  dtype;
        Size      size;
        OSErr     err;

        NavGetDefaultDialogOptions(&opts);
        opts.dialogOptionFlags |= kNavNoTypePopup;
        opts.dialogOptionFlags &= ~kNavAllowStationery;
        BlockMoveData(defName, opts.savedFileName, defName[0] + 1);
        CToPStr("Ono-Sendai", opts.clientName);
        CToPStr(title, opts.windowTitle);
        err = NavPutFile(NULL, &gSaveReply, &opts, NULL, type, kJPEGCreator, NULL);
        if (err != noErr) return false;
        if (!gSaveReply.validRecord ||
            AEGetNthPtr(&gSaveReply.selection, 1, typeFSS, &key, &dtype,
                        spec, sizeof(FSSpec), &size) != noErr) {
            NavDisposeReply(&gSaveReply);
            return false;
        }
        *replacing = gSaveReply.replacing;
        gSaveNav = true;
        return true;
    }
#endif
    {
        StandardFileReply sf;
        Str255 prompt;
        CToPStr(title, prompt);
        StandardPutFile(prompt, defName, &sf);
        if (!sf.sfGood) return false;
        *spec = sf.sfFile;
        *replacing = sf.sfReplacing;
        return true;
    }
}

static void FinishSave(Boolean ok)
{
#if TARGET_CPU_PPC
    if (gSaveNav) {
        if (ok) NavCompleteSave(&gSaveReply, kNavTranslateInPlace);
        NavDisposeReply(&gSaveReply);
    }
#else
    (void)ok;
#endif
    gSaveNav = false;
}

/* "9AF_0820-04.NEF" + ".tif" -> "9AF_0820-04.tif" (31-character HFS limit) */
static void DefaultName(ConstStr255Param nef, const char *suffix, Str255 out)
{
    short n = nef[0], k = (short)strlen(suffix);

    if (n >= 4 && nef[n - 3] == '.') n = (short)(n - 4);
    if (n > 31 - k) n = (short)(31 - k);
    BlockMoveData(nef + 1, out + 1, n);
    BlockMoveData(suffix, out + 1 + n, k);
    out[0] = (unsigned char)(n + k);
}

static void Put16(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v;
}

static void Put32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);  p[3] = (unsigned char)v;
}

/* one IFD entry; type 3 = SHORT, 4 = LONG, 5 = RATIONAL */
static void PutTag(unsigned char **pp, unsigned tag, unsigned type,
                   unsigned long count, unsigned long value)
{
    unsigned char *p = *pp;

    Put16(p, tag);
    Put16(p + 2, type);
    Put32(p + 4, count);
    if (type == 3 && count == 1) { Put16(p + 8, value); Put16(p + 10, 0); }
    else Put32(p + 8, value);
    *pp = p + 12;
}

/* big-endian baseline TIFF: 8-bit RGB, one uncompressed strip */
static int TiffBegin(void *ctx, int width, int height)
{
    TiffSink     *t = (TiffSink *)ctx;
    unsigned char h[kTiffHead], *p = h;
    long          count = kTiffHead;

    t->width = width;
    t->height = height;
    memset(h, 0, sizeof h);
    h[0] = 'M'; h[1] = 'M'; Put16(h + 2, 42); Put32(h + 4, 8);
    Put16(h + 8, 13);                           /* 13 entries */
    p = h + 10;
    PutTag(&p, 256, 4, 1, (unsigned long)width);
    PutTag(&p, 257, 4, 1, (unsigned long)height);
    PutTag(&p, 258, 3, 3, 170);                 /* BitsPerSample -> 8,8,8 */
    PutTag(&p, 259, 3, 1, 1);                   /* no compression */
    PutTag(&p, 262, 3, 1, 2);                   /* RGB */
    PutTag(&p, 273, 4, 1, kTiffHead);           /* StripOffsets */
    PutTag(&p, 274, 3, 1, 1);                   /* Orientation: top-left */
    PutTag(&p, 277, 3, 1, 3);                   /* SamplesPerPixel */
    PutTag(&p, 278, 4, 1, (unsigned long)height);
    PutTag(&p, 279, 4, 1, (unsigned long)width * (unsigned long)height * 3);
    PutTag(&p, 282, 5, 1, 176);                 /* XResolution */
    PutTag(&p, 283, 5, 1, 184);                 /* YResolution */
    PutTag(&p, 296, 3, 1, 2);                   /* inches */
    Put32(p, 0);                                /* no further IFD (offset 166) */
    Put16(h + 170, 8); Put16(h + 172, 8); Put16(h + 174, 8);
    Put32(h + 176, 300); Put32(h + 180, 1);
    Put32(h + 184, 300); Put32(h + 188, 1);

    t->err = FSWrite(t->ref, &count, h);
    return t->err != noErr;
}

static int TiffRow(void *ctx, int y, const unsigned char *rgb)
{
    TiffSink *t = (TiffSink *)ctx;
    long      count = t->width * 3;

    (void)y;
    t->err = FSWrite(t->ref, &count, rgb);
    return t->err != noErr;
}

void NefDoc_SaveTIFF(WindowPtr w, Boolean fullSize)
{
    NefDoc     *d;
    TiffSink    ts;
    rawdev_sink sink;
    rawdev_opts opts = gRawOpts;
    Str255      name;
    FSSpec      spec;
    Boolean     replacing = false, ok;
    OSErr       err;
    int         rc = RAWDEV_OK;
    Boolean     fromScreen;
    Rect        area;
    char        cname[64], msg[200];

    if (!NefDoc_CanSave(w)) return;
    d = DocOf(w);
    fromScreen = !fullSize && d->zoom == kZoomRaw && d->rawGw != NULL;
    if (!fromScreen && !RawMemoryOK(d, fullSize)) return;
    DefaultName(d->spec.name, fullSize ? "_full.tif" : ".tif", name);
    if (!AskSaveFile(name, fullSize ? "Save RAW as Full-Size TIFF" : "Save RAW as TIFF",
                     kTIFFType, &spec, &replacing))
        return;

    memset(&ts, 0, sizeof ts);
    ts.rs.w = w;
    if (replacing) FSpDelete(&spec);
    err = FSpCreate(&spec, kJPEGCreator, kTIFFType, smSystemScript);
    if (err == noErr) err = FSpOpenDF(&spec, fsRdWrPerm, &ts.ref);
    if (err != noErr) {
        FinishSave(false);
        sprintf(msg, "The TIFF file could not be created (error %d).", err);
        ShowMessage(msg, "");
        return;
    }

    SetPort(w);
    NefDoc_Draw(w);                     /* repair what the dialog covered */
    SetCursor(*GetCursor(watchCursor));
    sink.ctx = &ts;
    sink.begin = TiffBegin;
    sink.row = TiffRow;
    sink.progress = RawProgress;

    if (fromScreen) {
        /* the developed picture is on screen: write it out directly */
        PixMapHandle pm = GetGWorldPixMap(d->rawGw);
        Ptr          buf = NewPtr((Size)d->rawW * 3);
        short        x, y;

        if (buf == NULL) ts.err = memFullErr;
        else if (LockPixels(pm)) {
            Ptr  base = GetPixBaseAddr(pm);
            long rb = (**pm).rowBytes & 0x3FFF;

            if (TiffBegin(&ts, d->rawW, d->rawH) == 0)
                for (y = 0; y < d->rawH; y++) {
                    UInt32        *src = (UInt32 *)(base + (long)y * rb);
                    unsigned char *q = (unsigned char *)buf;
                    for (x = 0; x < d->rawW; x++, q += 3) {
                        UInt32 px = src[x];
                        q[0] = (unsigned char)(px >> 16);
                        q[1] = (unsigned char)(px >> 8);
                        q[2] = (unsigned char)px;
                    }
                    if (TiffRow(&ts, y, (unsigned char *)buf)) break;
                }
            UnlockPixels(pm);
        }
        if (buf != NULL) DisposePtr(buf);
    } else {
        opts.half_size = !fullSize;
        PToCStr(d->spec.name, cname);
        RawProgress(&ts.rs, 0);
        rc = rawdev_develop(&d->src, cname, &opts, &sink);
    }
    InitCursor();

    ok = (rc == RAWDEV_OK && ts.err == noErr);
    FSClose(ts.ref);
    if (ok) FlushVol(NULL, spec.vRefNum);
    else FSpDelete(&spec);              /* no half-written files */
    FinishSave(ok);
    if (d->gw == NULL) {                /* bring the picture back */
        AreaRect(w, &area);
        d->zoom = kZoomFit;
        d->scrollX = d->scrollY = 0;
        d->imgErr = DecodeZoom(d, kZoomFit, (short)(area.right - area.left),
                               (short)(area.bottom - area.top));
        UpdateBars(w, d);
    }
    InvalRect(&w->portRect);            /* progress bar -> info bar again */

    if (!ok && rc != RAWDEV_CANCELLED) {
        if (ts.err != noErr) {
            sprintf(msg, "The TIFF file could not be saved (error %d).", ts.err);
            ShowMessage(msg, ts.err == dskFulErr ? "The volume is full." : "");
        } else {
            ImageErrorText(rc == RAWDEV_ERR_UNSUPPORTED ? kImgRawUnsupported : kImgRawFailed, msg);
            ShowMessage("The RAW file could not be developed.", msg);
        }
    }
}
