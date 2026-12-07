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
 * rawdev.h - Ono-Sendai: RAW development (wraps dcraw 9.28 as a library)
 *
 * Portable C interface, no Mac headers. The input comes through an
 * ns_source, the developed 8-bit RGB picture is handed over row by row.
 * dcraw is GPLv2+; a program linked with this module must be distributed
 * under the GPL with its source code.
 */
#ifndef RAWDEV_H
#define RAWDEV_H

#include "ns_types.h"

enum {
    RAWDEV_OK = 0,
    RAWDEV_ERR_UNSUPPORTED,   /* dcraw cannot decode this file            */
    RAWDEV_ERR_FAILED,        /* decoding failed (usually out of memory)  */
    RAWDEV_ERR_SINK,          /* the sink refused the picture             */
    RAWDEV_CANCELLED          /* progress callback asked to stop          */
};

typedef struct rawdev_sink {
    void *ctx;
    /* picture size is known (already rotated). Return non-zero to abort. */
    int (*begin)(void *ctx, int width, int height);
    /* one row of width*3 bytes R,G,B, top to bottom. Non-zero aborts.    */
    int (*row)(void *ctx, int y, const unsigned char *rgb);
    /* 0..100, may be NULL. Return non-zero to cancel.                    */
    int (*progress)(void *ctx, int percent);
} rawdev_sink;

enum { RAWDEV_WB_CAMERA = 0, RAWDEV_WB_DAYLIGHT = 1, RAWDEV_WB_AUTO = 2 };
enum { RAWDEV_CONTRAST_LINEAR = 0, RAWDEV_CONTRAST_MEDIUM = 1, RAWDEV_CONTRAST_STRONG = 2 };

typedef struct rawdev_opts {
    int half_size;      /* != 0: one output pixel per 2x2 sensor cell (fast,
                           no interpolation, a quarter of the memory)        */
    int wb;             /* RAWDEV_WB_...                                      */
    int brightness;     /* percent, 100 = dcraw's automatic level; 50 = -1 EV,
                           200 = +1 EV                                        */
    int contrast;       /* RAWDEV_CONTRAST_...: S-curve on top of dcraw's
                           plain gamma, to come closer to the camera's JPEG   */
} rawdev_opts;

/* dcraw's defaults with camera white balance, half size */
void rawdev_default_opts(rawdev_opts *opts);

int rawdev_develop(const ns_source *src, const char *name, const rawdev_opts *opts,
                   const rawdev_sink *sink);

/* ---- small preview for the develop palette (G2) -------------------------
   A half-size rawdev_develop() can keep a small copy of the sensor data,
   taken after the black level and before white balance. From it the
   preview is developed again in a fraction of a second for any white
   balance, brightness and contrast, without reading the file. */

typedef struct rawdev_preview rawdev_preview;     /* opaque */

/* the next half-size rawdev_develop() keeps a copy at most maxdim pixels
   on its longer side (0 = none). Collect it with rawdev_take_preview(). */
void rawdev_want_preview(int maxdim);

/* the copy made by the last run, now owned by the caller; NULL if none
   (full size, unusual sensor, out of memory) */
rawdev_preview *rawdev_take_preview(void);
void rawdev_free_preview(rawdev_preview *p);

/* size of the rendered preview, already rotated like the picture */
void rawdev_preview_size(const rawdev_preview *p, int *w, int *h);

/* develop the copy with opts (half_size is ignored) into rgb: w*h*3 bytes,
   R,G,B, rows top to bottom. Returns RAWDEV_OK or RAWDEV_ERR_FAILED. */
int  rawdev_render_preview(const rawdev_preview *p, const rawdev_opts *opts,
                           unsigned char *rgb);

#endif /* RAWDEV_H */
