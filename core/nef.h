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
 * nef.h - Ono-Sendai portable core
 *
 * Finds the embedded JPEG previews in a Nikon NEF file and reads
 * the shooting data. Raw sensor data is only located, never decoded.
 */
#ifndef NEF_H
#define NEF_H

#include "ns_types.h"

#define NEF_MAX_PREVIEWS 8

typedef struct nef_preview {
    ns_u32 offset;      /* absolute file offset of the JPEG (starts FF D8) */
    ns_u32 length;      /* JPEG size in bytes */
    ns_u16 width;       /* from the JPEG frame header, 0 if unknown */
    ns_u16 height;
    char   where[24];   /* e.g. "SubIFD 0", "MakerNote preview" */
} nef_preview;

typedef struct nef_info {
    char   make[32];
    char   model[32];
    char   lens[48];        /* LensModel, or built from Nikon lens tag */
    char   datetime[20];    /* "YYYY:MM:DD HH:MM:SS" */
    ns_u32 exposure_num, exposure_den;   /* 0/0 if unknown */
    ns_u32 fnumber_num,  fnumber_den;
    ns_u32 focal_num,    focal_den;
    ns_u32 iso;             /* 0 if unknown */
    ns_u16 orientation;     /* TIFF orientation 1..8, 0 if unknown */

    /* more shooting data (G3). The has_ flags say whether a value was found. */
    ns_u16 exposure_program; int has_exposure_program; /* Exif 1..8, e.g. 3 = aperture priority */
    ns_u16 metering;         int has_metering;         /* Exif: 2 centre, 3 spot, 5 matrix ...  */
    ns_u16 flash;            int has_flash;            /* Exif flash bits, bit 0 = fired       */
    ns_u16 white_balance;    int has_white_balance;    /* Exif: 0 auto, 1 manual               */
    ns_u16 focal35;                                    /* 35 mm equivalent, 0 if unknown       */
    ns_u32 bias_num, bias_den; int has_bias;           /* exposure compensation, signed num    */
    char   nikon_wb[16];    /* Nikon MakerNote, e.g. "AUTO1", "SUNNY", empty if unknown */
    char   nikon_focus[12]; /* Nikon MakerNote, e.g. "AF-C", "MANUAL"                   */
    char   nikon_quality[12]; /* Nikon MakerNote, e.g. "RAW", "RAW+FINE"                */

    ns_u32 raw_width, raw_height;        /* raw IFD, 0 if not found */
    ns_u16 raw_bits, raw_compression;

    int         npreviews;
    nef_preview previews[NEF_MAX_PREVIEWS];
} nef_info;

/* Parse the file. Returns NS_OK even without previews (npreviews == 0),
   NS_ERR_NOT_TIFF / NS_ERR_CORRUPT on structural failure. */
int nef_parse(const ns_source *src, nef_info *info);

/* Largest preview by pixel count (or by bytes if sizes unknown). NULL if none. */
const nef_preview *nef_pick_largest(const nef_info *info);

/* Smallest preview at least min_width wide; falls back to the largest. */
const nef_preview *nef_pick_smallest(const nef_info *info, ns_u16 min_width);

/* Preview for on-screen display: the largest one at most max_width wide
   (on a D500/Z50/D600 the 1620/1632 x 1080 one for max_width 2000);
   falls back to the smallest if all are wider. NULL if none. */
const nef_preview *nef_pick_display(const nef_info *info, ns_u16 max_width);

/* Stream a preview out unchanged, in chunks, through a write callback
   (stdio in the tool, FSWrite on the Mac). write returns 0 on success. */
typedef int (*nef_write_fn)(void *ctx, const void *buf, ns_u32 len);
int nef_copy_preview(const ns_source *src, const nef_preview *p,
                     nef_write_fn write, void *ctx);

#endif /* NEF_H */
