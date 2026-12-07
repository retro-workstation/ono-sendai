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
 * tiff_ifd.c - Ono-Sendai portable core
 * Endian-neutral TIFF directory reader. Plain C89.
 */
#include <string.h>
#include "tiff_ifd.h"

int ns_src_read(const ns_source *src, ns_u32 offset, void *buf, ns_u32 len)
{
    if (src == NULL || src->read == NULL) return NS_ERR_IO;
    if (offset > src->size || len > src->size - offset) return NS_ERR_IO;
    if (len == 0) return NS_OK;
    return src->read(src->ctx, offset, buf, len) == 0 ? NS_OK : NS_ERR_IO;
}

const char *ns_strerror(int code)
{
    switch (code) {
    case NS_OK:             return "ok";
    case NS_ERR_IO:         return "read error or offset out of range";
    case NS_ERR_NOT_TIFF:   return "not a TIFF/NEF file";
    case NS_ERR_CORRUPT:    return "file structure is damaged";
    case NS_ERR_NO_PREVIEW: return "no embedded JPEG preview found";
    case NS_ERR_WRITE:      return "write error";
    }
    return "unknown error";
}

ns_u16 tiff_u16(const tiff_ctx *t, const ns_u8 *p)
{
    if (t->big_endian)
        return (ns_u16)(((ns_u16)p[0] << 8) | p[1]);
    return (ns_u16)(((ns_u16)p[1] << 8) | p[0]);
}

ns_u32 tiff_u32(const tiff_ctx *t, const ns_u8 *p)
{
    if (t->big_endian)
        return ((ns_u32)p[0] << 24) | ((ns_u32)p[1] << 16) |
               ((ns_u32)p[2] << 8)  |  (ns_u32)p[3];
    return ((ns_u32)p[3] << 24) | ((ns_u32)p[2] << 16) |
           ((ns_u32)p[1] << 8)  |  (ns_u32)p[0];
}

ns_u32 tiff_type_size(ns_u16 type)
{
    switch (type) {
    case TIFF_BYTE: case TIFF_ASCII: case TIFF_SBYTE: case TIFF_UNDEFINED:
        return 1;
    case TIFF_SHORT: case TIFF_SSHORT:
        return 2;
    case TIFF_LONG: case TIFF_SLONG: case TIFF_FLOAT: case TIFF_IFD:
        return 4;
    case TIFF_RATIONAL: case TIFF_SRATIONAL: case TIFF_DOUBLE:
        return 8;
    }
    return 0;
}

int tiff_abs(const tiff_ctx *t, ns_u32 rel, ns_u32 *abs_out)
{
    if (rel > 0xFFFFFFFFUL - t->base) return NS_ERR_CORRUPT;
    if (t->base + rel > t->src->size) return NS_ERR_CORRUPT;
    *abs_out = t->base + rel;
    return NS_OK;
}

int tiff_open(tiff_ctx *t, const ns_source *src, ns_u32 base, ns_u32 *first_ifd)
{
    ns_u8 h[8];

    t->src = src;
    t->base = base;
    t->big_endian = 1;
    if (ns_src_read(src, base, h, 8) != NS_OK) return NS_ERR_NOT_TIFF;

    if (h[0] == 'M' && h[1] == 'M')      t->big_endian = 1;
    else if (h[0] == 'I' && h[1] == 'I') t->big_endian = 0;
    else return NS_ERR_NOT_TIFF;

    if (tiff_u16(t, h + 2) != 42) return NS_ERR_NOT_TIFF;
    *first_ifd = tiff_u32(t, h + 4);
    return NS_OK;
}

int tiff_walk_ifd(const tiff_ctx *t, ns_u32 ifd_rel,
                  tiff_entry_cb cb, void *user, ns_u32 *next_rel)
{
    ns_u8  buf[12];
    ns_u32 pos, n, i;
    int    err;
    tiff_entry e;

    if (next_rel) *next_rel = 0;
    if ((err = tiff_abs(t, ifd_rel, &pos)) != NS_OK) return err;
    if (ns_src_read(t->src, pos, buf, 2) != NS_OK) return NS_ERR_CORRUPT;
    n = tiff_u16(t, buf);
    if (n == 0 || n > TIFF_MAX_ENTRIES) return NS_ERR_CORRUPT;
    /* entire directory plus next-pointer must lie inside the source */
    if (pos + 2 > t->src->size || n * 12 + 4 > t->src->size - (pos + 2))
        return NS_ERR_CORRUPT;
    pos += 2;

    for (i = 0; i < n; i++, pos += 12) {
        if (ns_src_read(t->src, pos, buf, 12) != NS_OK) return NS_ERR_CORRUPT;
        e.tag   = tiff_u16(t, buf);
        e.type  = tiff_u16(t, buf + 2);
        e.count = tiff_u32(t, buf + 4);
        memcpy(e.raw, buf + 8, 4);
        if (cb && cb(t, &e, user)) return NS_OK;   /* callback asked to stop */
    }

    if (next_rel) {
        if (ns_src_read(t->src, pos, buf, 4) != NS_OK) return NS_ERR_CORRUPT;
        *next_rel = tiff_u32(t, buf);
    }
    return NS_OK;
}

/* Read item #index (each `size` bytes) of an entry's value into out. */
static int read_item(const tiff_ctx *t, const tiff_entry *e,
                     ns_u32 index, ns_u32 size, ns_u8 *out)
{
    ns_u32 total, off, abs_off;

    if (size == 0 || index >= e->count) return NS_ERR_CORRUPT;
    if (e->count > 0xFFFFFFFFUL / size) return NS_ERR_CORRUPT;
    total = e->count * size;

    if (total <= 4) {                       /* stored inline */
        memcpy(out, e->raw + index * size, size);
        return NS_OK;
    }
    off = tiff_u32(t, e->raw);
    if (tiff_abs(t, off, &abs_off) != NS_OK) return NS_ERR_CORRUPT;
    if (total > t->src->size - abs_off) return NS_ERR_CORRUPT;
    return ns_src_read(t->src, abs_off + index * size, out, size) == NS_OK
           ? NS_OK : NS_ERR_CORRUPT;
}

int tiff_get_uint(const tiff_ctx *t, const tiff_entry *e, ns_u32 index, ns_u32 *out)
{
    ns_u8 b[4];
    ns_u32 size = tiff_type_size(e->type);
    int err;

    if (e->type != TIFF_BYTE && e->type != TIFF_SHORT &&
        e->type != TIFF_LONG && e->type != TIFF_IFD &&
        e->type != TIFF_UNDEFINED)
        return NS_ERR_CORRUPT;
    if ((err = read_item(t, e, index, size, b)) != NS_OK) return err;
    if (size == 1)      *out = b[0];
    else if (size == 2) *out = tiff_u16(t, b);
    else                *out = tiff_u32(t, b);
    return NS_OK;
}

int tiff_get_rational(const tiff_ctx *t, const tiff_entry *e, ns_u32 index,
                      ns_u32 *num, ns_u32 *den)
{
    ns_u8 b[8];
    int err;

    if (e->type != TIFF_RATIONAL && e->type != TIFF_SRATIONAL) return NS_ERR_CORRUPT;
    if ((err = read_item(t, e, index, 8, b)) != NS_OK) return err;
    *num = tiff_u32(t, b);
    *den = tiff_u32(t, b + 4);
    return NS_OK;
}

int tiff_get_ascii(const tiff_ctx *t, const tiff_entry *e, char *buf, ns_u32 bufsize)
{
    ns_u32 n, i, abs_off;

    if (bufsize == 0) return NS_ERR_CORRUPT;
    buf[0] = '\0';
    if (e->type != TIFF_ASCII && e->type != TIFF_UNDEFINED) return NS_ERR_CORRUPT;

    n = e->count;
    if (n > bufsize - 1) n = bufsize - 1;
    if (e->count <= 4) {
        memcpy(buf, e->raw, n);
    } else {
        if (tiff_abs(t, tiff_u32(t, e->raw), &abs_off) != NS_OK) return NS_ERR_CORRUPT;
        if (ns_src_read(t->src, abs_off, buf, n) != NS_OK) return NS_ERR_CORRUPT;
    }
    buf[n] = '\0';
    /* stop at the first NUL, then trim trailing blanks */
    for (i = 0; i < n && buf[i] != '\0'; i++) {
        unsigned char c = (unsigned char)buf[i];
        if (c < 32 || c > 126) buf[i] = '?';   /* keep output printable */
    }
    buf[i] = '\0';
    while (i > 0 && buf[i - 1] == ' ') buf[--i] = '\0';
    return NS_OK;
}

int tiff_value_offset(const tiff_ctx *t, const tiff_entry *e, ns_u32 *abs_out)
{
    ns_u32 size = tiff_type_size(e->type);

    if (size == 0 || e->count > 0xFFFFFFFFUL / size) return NS_ERR_CORRUPT;
    if (e->count * size <= 4) return NS_ERR_CORRUPT;   /* inline, no offset */
    return tiff_abs(t, tiff_u32(t, e->raw), abs_out);
}
