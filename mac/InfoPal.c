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
 * InfoPal.c - Ono-Sendai: floating info palette (shooting data + histogram)
 *
 * Shows the shooting data of the picture in the front window, or of the
 * selected picture in a folder window, and a histogram of what is on
 * screen: the JPEG preview, the developed RAW picture or the thumbnail.
 * Luminance is drawn filled, red, green and blue as lines; below it the
 * share of pixels with a channel at 0 (shadows) or 255 (highlights).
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
#include <MacWindows.h>
#include <TextUtils.h>

#include "OnoSendai.h"
#include "NefDoc.h"
#include "Browser.h"
#include "InfoPal.h"

#define kInfoKind     (userKind + 2)
#define kPalW         280
#define kPalH         404
#define kLabelX       10
#define kValueX       84
#define kLineH        13
#define kHistW        256
#define kHistH        90
#define kMaxSamples   250000L       /* pixels looked at per histogram */

static WindowPtr gPal = NULL;
static Boolean   gShown = false;

/* what the palette shows */
static Boolean   gValid = false;       /* a picture is selected          */
static FSSpec    gSpec;
static nef_info  gInfo;
static long      gFileSize = 0;
static char      gShowing[64];
static Boolean   gHasHist = false;
static long      gHist[4][256];        /* luminance, red, green, blue    */
static long      gTotal = 0, gClipLo = 0, gClipHi = 0;

/* what it was computed from, to notice changes */
static WindowPtr gKeyWin = NULL;
static GWorldPtr gKeyGw = NULL;
static short     gKeyW = 0, gKeyH = 0, gKeyZoom = -2;
static long      gKeyTicks = -1;
static Str63     gKeyName;

Boolean InfoPal_IsWindow(WindowPtr w)
{
    return w != NULL && w == gPal;
}

Boolean InfoPal_IsShown(void)
{
    return gShown;
}

/* ---- histogram -------------------------------------------------------- */

static void ComputeHist(GWorldPtr gw, short w, short h)
{
    PixMapHandle pm;
    Ptr          base;
    long         rb, x, y, step = 1;
    short        depth;
    unsigned     r, g, b, lum;

    memset(gHist, 0, sizeof gHist);
    gTotal = gClipLo = gClipHi = 0;
    gHasHist = false;
    if (gw == NULL || w < 1 || h < 1) return;
    pm = GetGWorldPixMap(gw);
    depth = (**pm).pixelSize;
    if (depth != 32 && depth != 16) return;
    if (!LockPixels(pm)) return;
    base = GetPixBaseAddr(pm);
    rb = (**pm).rowBytes & 0x3FFF;
    while ((long)(w / step) * (long)(h / step) > kMaxSamples) step++;

    for (y = 0; y < h; y += step) {
        Ptr row = base + y * rb;
        for (x = 0; x < w; x += step) {
            if (depth == 32) {
                UInt32 p = ((UInt32 *)row)[x];
                r = (unsigned)(p >> 16) & 0xFF;
                g = (unsigned)(p >> 8) & 0xFF;
                b = (unsigned)p & 0xFF;
            } else {                        /* x555 */
                UInt16 p = ((UInt16 *)row)[x];
                r = (p >> 10) & 0x1F; r = (r << 3) | (r >> 2);
                g = (p >> 5) & 0x1F;  g = (g << 3) | (g >> 2);
                b = p & 0x1F;         b = (b << 3) | (b >> 2);
            }
            lum = (r * 77 + g * 150 + b * 29) >> 8;
            gHist[0][lum]++;
            gHist[1][r]++;
            gHist[2][g]++;
            gHist[3][b]++;
            if (r == 0 || g == 0 || b == 0) gClipLo++;
            if (r == 255 || g == 255 || b == 255) gClipHi++;
            gTotal++;
        }
    }
    UnlockPixels(pm);
    gHasHist = gTotal > 0;
}

/* ---- text helpers ----------------------------------------------------- */

static void FmtRat(char *out, ns_u32 n, ns_u32 d)
{
    if (d == 0) { out[0] = 0; return; }
    if (n % d == 0) sprintf(out, "%lu", (unsigned long)(n / d));
    else            sprintf(out, "%.1f", (double)n / (double)d);
}

static const char *ProgramName(ns_u16 p)
{
    switch (p) {
    case 1: return "Manual";
    case 2: return "Program";
    case 3: return "Aperture priority";
    case 4: return "Shutter priority";
    case 5: return "Creative";
    case 6: return "Action";
    case 7: return "Portrait";
    case 8: return "Landscape";
    }
    return "";
}

static const char *MeteringName(ns_u16 m)
{
    switch (m) {
    case 1: return "Average";
    case 2: return "Centre-weighted";
    case 3: return "Spot";
    case 4: return "Multi-spot";
    case 5: return "Matrix";
    case 6: return "Partial";
    }
    return "Other";
}

/* exposure compensation in the camera's steps: -1/3, +2/3, -1 1/3, 0 */
static void FmtBias(char *out, ns_u32 num, ns_u32 den)
{
    long  sixths = (long)((double)(ns_s32)num * 6.0 / (double)den +
                          ((ns_s32)num < 0 ? -0.5 : 0.5));
    long  a = sixths < 0 ? -sixths : sixths, whole = a / 6, rest = a % 6;
    char  sign = sixths < 0 ? '-' : '+';
    const char *frac = "";

    if (sixths == 0) { strcpy(out, "0 EV"); return; }
    if (rest == 2) frac = "1/3";
    else if (rest == 4) frac = "2/3";
    else if (rest == 3) frac = "1/2";
    if (rest == 1 || rest == 5) {           /* not a camera step: decimal */
        sprintf(out, "%+.2f EV", (double)(ns_s32)num / (double)den);
        return;
    }
    if (whole == 0)       sprintf(out, "%c%s EV", sign, frac);
    else if (rest == 0)   sprintf(out, "%c%ld EV", sign, whole);
    else                  sprintf(out, "%c%ld %s EV", sign, whole, frac);
}

static void FmtWB(char *out)
{
    const char *s = gInfo.nikon_wb, *name = NULL;

    if (strncmp(s, "AUTO", 4) == 0)            name = "Auto";
    else if (strcmp(s, "SUNNY") == 0 ||
             strcmp(s, "DIRECT SUNLIGHT") == 0) name = "Daylight";
    else if (strcmp(s, "CLOUDY") == 0)         name = "Cloudy";
    else if (strcmp(s, "SHADE") == 0)          name = "Shade";
    else if (strcmp(s, "INCANDESCENT") == 0)   name = "Incandescent";
    else if (strncmp(s, "FLUORESCENT", 11) == 0) name = "Fluorescent";
    else if (strcmp(s, "FLASH") == 0)          name = "Flash";
    else if (strncmp(s, "PRESET", 6) == 0)     name = "Preset";

    if (s[0] != 0 && name != NULL && strcmp(name, s) != 0) sprintf(out, "%s (%s)", name, s);
    else if (s[0] != 0)                        strcpy(out, s);
    else if (gInfo.has_white_balance)          strcpy(out, gInfo.white_balance == 0 ? "Auto" : "Manual");
    else                                       out[0] = 0;
}

/* ---- drawing ---------------------------------------------------------- */

static short gY;

static void DrawC(const char *s)
{
    DrawText(s, 0, (short)strlen(s));
}

static void Row(const char *label, const char *value)
{
    if (value == NULL || value[0] == 0) return;
    ForeColor(blackColor);
    MoveTo(kLabelX, gY);
    TextFace(bold);
    DrawText(label, 0, (short)strlen(label));
    TextFace(normal);
    MoveTo(kValueX, gY);
    DrawText(value, 0, (short)strlen(value));
    gY = (short)(gY + kLineH);
}

static void DrawHistogram(short top)
{
    Rect     frame;
    long     maxv = 1, v;
    short    i, c, x0 = (short)((kPalW - kHistW) / 2), base;
    RGBColor col[4] = { { 0xB000, 0xB000, 0xB000 },
                        { 0xDD00, 0x0000, 0x0000 },
                        { 0x0000, 0xA000, 0x0000 },
                        { 0x0000, 0x0000, 0xDD00 } };
    char     t[80];

    SetRect(&frame, (short)(x0 - 1), top, (short)(x0 + kHistW + 1), (short)(top + kHistH + 2));
    ForeColor(blackColor);
    FrameRect(&frame);
    base = (short)(top + kHistH);
    if (!gHasHist) {
        MoveTo((short)(x0 + 70), (short)(top + kHistH / 2 + 4));
        DrawC("no picture data");
        return;
    }
    /* scale to the highest bin, leaving out the clipped ends so that a
       spike at 0 or 255 does not flatten the rest */
    for (c = 0; c < 4; c++)
        for (i = 1; i < 255; i++)
            if (gHist[c][i] > maxv) maxv = gHist[c][i];

    RGBForeColor(&col[0]);                  /* luminance, filled */
    for (i = 0; i < 256; i++) {
        v = gHist[0][i] * kHistH / maxv;
        if (v > kHistH) v = kHistH;
        if (v > 0) {
            MoveTo((short)(x0 + i), base);
            LineTo((short)(x0 + i), (short)(base - v + 1));
        }
    }
    for (c = 1; c < 4; c++) {               /* red, green, blue as lines */
        RGBForeColor(&col[c]);
        for (i = 0; i < 256; i++) {
            v = gHist[c][i] * kHistH / maxv;
            if (v > kHistH) v = kHistH;
            if (i == 0) MoveTo(x0, (short)(base - v));
            else        LineTo((short)(x0 + i), (short)(base - v));
        }
    }
    ForeColor(blackColor);
    sprintf(t, "Shadows %.1f %%    Highlights %.1f %%",
            100.0 * (double)gClipLo / (double)gTotal,
            100.0 * (double)gClipHi / (double)gTotal);
    MoveTo(x0, (short)(top + kHistH + 16));
    DrawText(t, 0, (short)strlen(t));
}

void InfoPal_Draw(WindowPtr w)
{
    char  v[96], a[16], b[16];
    Rect  r;
    short histTop;

    if (!InfoPal_IsWindow(w)) return;
    SetPort(w);
    r = w->portRect;
    ForeColor(blackColor);
    BackColor(whiteColor);
    EraseRect(&r);
    TextFont(applFont);
    TextSize(9);
    TextFace(normal);
    histTop = (short)(r.bottom - kHistH - 28);

    if (!gValid) {
        MoveTo(kLabelX, 22);
        DrawC("No picture selected.");
        DrawHistogram(histTop);
        return;
    }

    /* file name */
    TextSize(10);
    TextFace(bold);
    MoveTo(kLabelX, 18);
    DrawString(gSpec.name);
    TextFace(normal);
    TextSize(9);
    gY = 36;

    Row("Camera", gInfo.model[0] ? gInfo.model : gInfo.make);
    Row("Lens", gInfo.lens);
    v[0] = 0;
    if (gInfo.focal_den) {
        FmtRat(a, gInfo.focal_num, gInfo.focal_den);
        if (gInfo.focal35) sprintf(v, "%s mm  (35 mm: %u mm)", a, (unsigned)gInfo.focal35);
        else               sprintf(v, "%s mm", a);
    }
    Row("Focal length", v);
    v[0] = 0;
    if (gInfo.exposure_num && gInfo.exposure_den) {
        if (gInfo.exposure_num < gInfo.exposure_den)
            sprintf(a, "1/%.0f s", (double)gInfo.exposure_den / (double)gInfo.exposure_num);
        else
            sprintf(a, "%.1f s", (double)gInfo.exposure_num / (double)gInfo.exposure_den);
        if (gInfo.fnumber_den) {
            sprintf(b, "f/%.1f", (double)gInfo.fnumber_num / (double)gInfo.fnumber_den);
            sprintf(v, "%s at %s", a, b);
        } else strcpy(v, a);
    }
    Row("Exposure", v);
    Row("Program", gInfo.has_exposure_program ? ProgramName(gInfo.exposure_program) : "");
    v[0] = 0;
    if (gInfo.has_bias) FmtBias(v, gInfo.bias_num, gInfo.bias_den);
    Row("Exp. comp.", v);
    Row("Metering", gInfo.has_metering ? MeteringName(gInfo.metering) : "");
    v[0] = 0;
    if (gInfo.iso) sprintf(v, "%lu", (unsigned long)gInfo.iso);
    Row("ISO", v);
    v[0] = 0;
    if (gInfo.has_flash) strcpy(v, (gInfo.flash & 0x20) ? "No flash" :
                                   (gInfo.flash & 1) ? "Fired" : "Did not fire");
    Row("Flash", v);
    FmtWB(v);
    Row("White balance", v);
    if (strcmp(gInfo.nikon_focus, "MANUAL") == 0) Row("Focus", "Manual");
    else Row("Focus", gInfo.nikon_focus);
    v[0] = 0;
    if (strlen(gInfo.datetime) >= 19)       /* "YYYY:MM:DD HH:MM:SS" */
        sprintf(v, "%.4s-%.2s-%.2s %.8s", gInfo.datetime, gInfo.datetime + 5,
                gInfo.datetime + 8, gInfo.datetime + 11);
    Row("Taken", v);
    Row("Orientation", gInfo.orientation == 6 || gInfo.orientation == 8 ? "Portrait" :
                       gInfo.orientation == 3 ? "Upside down" :
                       gInfo.orientation ? "Landscape" : "");
    v[0] = 0;
    if (gInfo.raw_width)
        sprintf(v, "%lu x %lu, %u bit", (unsigned long)gInfo.raw_width,
                (unsigned long)gInfo.raw_height, (unsigned)gInfo.raw_bits);
    Row("RAW data", v);
    Row("Quality", gInfo.nikon_quality);
    sprintf(v, "%.1f MB", (double)gFileSize / 1048576.0);
    Row("File size", v);
    Row("Showing", gShowing);

    /* histogram */
    ForeColor(blackColor);
    MoveTo(kLabelX, (short)(histTop - 6));
    TextFace(bold);
    DrawC("Histogram");
    TextFace(normal);
    DrawHistogram(histTop);
}

/* ---- window ----------------------------------------------------------- */

static Boolean CreatePalette(void)
{
    Rect     r, screen = qd.screenBits.bounds;
    short    mbar = GetMBarHeight();
    Str255   title;
    OSStatus st;

    r.right  = (short)(screen.right - 12);
    r.left   = (short)(r.right - kPalW);
    r.top    = (short)(screen.top + mbar + 40);
    r.bottom = (short)(r.top + kPalH);
    if (r.bottom > screen.bottom - 8) r.bottom = (short)(screen.bottom - 8);
    if (!AppHasFloatingWindows()) {
        ShowMessage("The palettes need Mac OS 8.6 or later.", "");
        return false;
    }
    st = CreateNewWindow(kFloatingWindowClass, kWindowCloseBoxAttribute, &r, &gPal);
    if (st != noErr || gPal == NULL) {
        gPal = NULL;
        ShowMessage("The info palette cannot be opened.",
                    "It needs Mac OS 8.5 or later and some free memory.");
        return false;
    }
    CToPStr("Info", title);
    SetWTitle(gPal, title);
    return true;
}

static void Invalidate(void)
{
    GrafPtr old;

    if (gPal == NULL || !gShown) return;
    GetPort(&old);
    SetPort(gPal);
    InvalRect(&gPal->portRect);
    SetPort(old);
}

void InfoPal_Toggle(void)
{
    if (gPal == NULL && !CreatePalette()) return;
    gShown = !gShown;
    if (gShown) {
        gKeyWin = (WindowPtr)-1L;           /* recompute on the next Sync */
        ShowWindow(gPal);
    } else {
        HideWindow(gPal);
    }
}

void InfoPal_Sync(WindowPtr front)
{
    const NefDoc *d;
    FSSpec        spec;
    GWorldPtr     gw = NULL;
    short         tw = 0, th = 0, zoom = -1;
    long          ticks = 0;
    Boolean       isDoc, isBrowser;
    static const char *zoomName[] = { "fitted", "1:4", "1:2", "1:1", "" };

    if (!gShown) return;
    d = NefDoc_Get(front);
    isDoc = d != NULL;
    isBrowser = !isDoc && Browser_GetSelection(front, &spec, &gw, &tw, &th);
    if (isDoc) {
        spec = d->spec; gw = d->gw; tw = d->imgW; th = d->imgH;
        zoom = d->zoom; ticks = d->ticks;
    }
    if (!isDoc && !isBrowser) {
        if (gKeyWin == NULL) return;        /* already showing "nothing" */
        gKeyWin = NULL;
        gValid = false;
        gHasHist = false;
        Invalidate();
        return;
    }
    /* unchanged? */
    if (front == gKeyWin && gw == gKeyGw && tw == gKeyW && th == gKeyH &&
        zoom == gKeyZoom && ticks == gKeyTicks && EqualString(spec.name, gKeyName, true, true))
        return;
    gKeyWin = front; gKeyGw = gw; gKeyW = tw; gKeyH = th; gKeyZoom = zoom; gKeyTicks = ticks;
    BlockMoveData(spec.name, gKeyName, (spec.name[0] > 63 ? 63 : spec.name[0]) + 1);
    if (gKeyName[0] > 63) gKeyName[0] = 63;

    gSpec = spec;
    gShowing[0] = 0;
    if (isDoc) {
        gInfo = d->info;
        gFileSize = (long)d->src.size;
        gValid = true;
        if (gw != NULL) {
            if (zoom == kZoomRaw)
                sprintf(gShowing, "RAW, developed, %d x %d, %s", d->rawW, d->rawH,
                        d->rawView == kZoomFit ? "fitted" : zoomName[d->rawView & 3]);
            else if (d->shown >= 0 && d->shown < d->info.npreviews)
                sprintf(gShowing, "Preview %u x %u, %s",
                        (unsigned)d->info.previews[d->shown].width,
                        (unsigned)d->info.previews[d->shown].height, zoomName[zoom & 3]);
            else sprintf(gShowing, "%d x %d", tw, th);
        }
    } else {
        gValid = NefDoc_ReadInfo(&spec, &gInfo, &gFileSize) == noErr;
        if (gw != NULL) sprintf(gShowing, "Thumbnail %d x %d", tw, th);
        else strcpy(gShowing, "Thumbnail (loading)");
    }
    ComputeHist(gw, tw, th);
    Invalidate();
}
