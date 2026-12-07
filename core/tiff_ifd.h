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
 * tiff_ifd.h - Ono-Sendai portable core
 *
 * Minimal, endian-neutral TIFF directory reader. Works on any
 * TIFF-structured data inside a byte source, including the
 * embedded TIFF of a Nikon MakerNote (via a non-zero base).
 */
#ifndef TIFF_IFD_H
#define TIFF_IFD_H

#include "ns_types.h"

enum {
    TIFF_BYTE = 1, TIFF_ASCII = 2, TIFF_SHORT = 3, TIFF_LONG = 4,
    TIFF_RATIONAL = 5, TIFF_SBYTE = 6, TIFF_UNDEFINED = 7,
    TIFF_SSHORT = 8, TIFF_SLONG = 9, TIFF_SRATIONAL = 10,
    TIFF_FLOAT = 11, TIFF_DOUBLE = 12, TIFF_IFD = 13
};

#define TIFF_MAX_ENTRIES 1024   /* sanity limit per directory */

typedef struct tiff_ctx {
    const ns_source *src;
    int    big_endian;  /* 1 = "MM", 0 = "II" */
    ns_u32 base;        /* absolute offset that relative offsets refer to */
} tiff_ctx;

typedef struct tiff_entry {
    ns_u16 tag;
    ns_u16 type;
    ns_u32 count;
    ns_u8  raw[4];      /* value (if it fits) or offset, as stored */
} tiff_entry;

/* Called once per directory entry. Return non-zero to stop the walk. */
typedef int (*tiff_entry_cb)(const tiff_ctx *t, const tiff_entry *e, void *user);

/* Read the TIFF header at absolute offset base.
   On success *first_ifd receives the first IFD offset (relative to base). */
int tiff_open(tiff_ctx *t, const ns_source *src, ns_u32 base, ns_u32 *first_ifd);

ns_u16 tiff_u16(const tiff_ctx *t, const ns_u8 *p);
ns_u32 tiff_u32(const tiff_ctx *t, const ns_u8 *p);
ns_u32 tiff_type_size(ns_u16 type);

/* Convert an offset relative to base into an absolute one.
   Returns NS_OK or NS_ERR_CORRUPT (overflow / outside the source). */
int tiff_abs(const tiff_ctx *t, ns_u32 rel, ns_u32 *abs_out);

/* Walk one directory at ifd_rel (relative to base). *next_rel (may be NULL)
   receives the offset of the next IFD in the chain, 0 if none. */
int tiff_walk_ifd(const tiff_ctx *t, ns_u32 ifd_rel,
                  tiff_entry_cb cb, void *user, ns_u32 *next_rel);

/* Value accessors. They handle inline vs. offset storage. */
int tiff_get_uint(const tiff_ctx *t, const tiff_entry *e, ns_u32 index, ns_u32 *out);
int tiff_get_rational(const tiff_ctx *t, const tiff_entry *e, ns_u32 index,
                      ns_u32 *num, ns_u32 *den);
/* Copies an ASCII value, always NUL-terminated, trailing blanks trimmed. */
int tiff_get_ascii(const tiff_ctx *t, const tiff_entry *e, char *buf, ns_u32 bufsize);
/* Absolute offset of the value data (for UNDEFINED blobs such as a MakerNote). */
int tiff_value_offset(const tiff_ctx *t, const tiff_entry *e, ns_u32 *abs_out);

#endif /* TIFF_IFD_H */
