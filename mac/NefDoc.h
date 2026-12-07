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
 * NefDoc.h - Ono-Sendai: one open NEF file = one document window
 */
#ifndef NEFDOC_H
#define NEFDOC_H

#include <Files.h>
#include <Windows.h>
#include <Controls.h>
#include <QDOffscreen.h>
#include "nef.h"
#include "rawdev.h"

/* zoom levels (milestone 4); 1:x refers to the largest embedded preview */
enum { kZoomFit = 0, kZoom14 = 1, kZoom12 = 2, kZoom11 = 3,
       kZoomRaw = 4 };   /* developed from the raw data (half size), see raw/rawdev.h */

typedef struct NefDoc {
    FSSpec        spec;       /* the NEF file                         */
    short         refNum;     /* data fork, open read-only             */
    ns_source     src;        /* core byte source backed by FSRead     */
    nef_info      info;       /* parse result from the portable core   */

    /* the decoded picture */
    GWorldPtr     gw;         /* offscreen picture; NULL if none        */
    short         imgW, imgH; /* its size (rotated + scaled)            */
    short         depth;      /* 32, or 16 for very wide pictures        */
    int           shown;      /* index into info.previews, -1 if none    */
    long          ticks;      /* decode time in ticks (1/60 s)           */
    OSErr         imgErr;     /* why there is no picture (0 = ok)        */

    /* milestone 4: view state */
    short         zoom;       /* kZoomFit ... kZoom11                    */
    short         scrollX;    /* top-left of the visible part            */
    short         scrollY;
    ControlHandle hBar, vBar;

    /* G2: small copy of the sensor data for the develop palette,
       made by Develop RAW; NULL until then */
    rawdev_preview *prev;

    /* developed RAW picture (half size), kept while zoom == kZoomRaw.
       gw/imgW/imgH above then hold what is shown: rawGw itself (1:2) or a
       reduced copy (fit, 1:4). rawView is kZoomFit, kZoom14 or kZoom12. */
    GWorldPtr     rawGw;
    short         rawW, rawH;
    short         rawView;
} NefDoc;

/* Global setup: call once at startup (checks for QuickTime). */
void    NefDoc_Init(void);

/* Open a NEF in a new window (or bring an existing window to the front).
   Shows an alert itself on failure. */
OSErr   NefDoc_Open(const FSSpec *spec);

Boolean NefDoc_IsDocWindow(WindowPtr w);

/* true for file names ending in .NEF (any case) */
Boolean NefDoc_IsNEFName(ConstStr255Param name);

/* the file shown in a document window; false if w is not one */
Boolean NefDoc_GetSpec(WindowPtr w, FSSpec *spec);

/* the document behind a window, for read-only use (info palette); NULL if
   w is not a document window */
const NefDoc *NefDoc_Get(WindowPtr w);

/* parse a NEF without opening a window (info palette for the folder
   window). *fileSize receives the file size in bytes. */
OSErr   NefDoc_ReadInfo(const FSSpec *spec, nef_info *info, long *fileSize);

/* Thumbnail for the folder browser: the smallest embedded preview, rotated
   and fitted into boxW x boxH, in a new GWorld (temporary memory). */
OSErr   NefDoc_MakeThumb(const FSSpec *spec, short boxW, short boxH,
                         GWorldPtr *gw, short *w, short *h);
void    NefDoc_Draw(WindowPtr w);
void    NefDoc_Close(WindowPtr w);
void    NefDoc_CloseAll(void);

/* milestone 4: events and view */
void    NefDoc_Activate(WindowPtr w, Boolean active);
void    NefDoc_Click(WindowPtr w, const EventRecord *ev);
void    NefDoc_Grow(WindowPtr w, Point where);
void    NefDoc_ZoomBox(WindowPtr w, Point where, short part);
Boolean NefDoc_Key(WindowPtr w, unsigned char key);   /* arrows; true if handled */
short   NefDoc_GetZoom(WindowPtr w);
void    NefDoc_SetZoom(WindowPtr w, short zoom);

/* Save an embedded JPEG unchanged. forMacOS9 = false: the largest one
   ("Save JPEG..."); true: the display-sized one (<= 2000 px), because
   classic QuickDraw cannot show images wider than about 4000 pixels. */
Boolean NefDoc_CanSave(WindowPtr w);
void    NefDoc_SaveJPEG(WindowPtr w, Boolean forMacOS9);

/* RAW development (dcraw). The settings are global; changing one while the
   front window shows a developed picture develops it again. */
enum { kRawWB = 0, kRawBrightness = 1, kRawContrast = 2 };
short   NefDoc_GetRawSetting(short which);
void    NefDoc_SetRawSetting(WindowPtr front, short which, short value);
void    NefDoc_DevelopRaw(WindowPtr w);

/* leave the developed picture and show the camera's embedded preview,
   fitted to the window */
void    NefDoc_ShowCameraPreview(WindowPtr w);

/* develop palette: set all three settings at once and develop the picture
   in w with them (one run instead of three) */
void    NefDoc_ApplyRaw(WindowPtr w, short wb, short brightness, short contrast);
/* Save the developed picture as an uncompressed 8-bit RGB TIFF. Half size
   is what "Develop RAW" shows; full size is developed straight into the
   file (too wide for QuickDraw to display). */
void    NefDoc_SaveTIFF(WindowPtr w, Boolean fullSize);

#endif /* NEFDOC_H */
