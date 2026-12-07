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
 * nef.c - Ono-Sendai portable core
 *
 * Walks IFD0, its SubIFDs, the Exif IFD and the Nikon MakerNote,
 * collects every embedded JPEG preview and the shooting data.
 * Plain C89, no dynamic memory, defensive against damaged files.
 */
#include <stdio.h>
#include <string.h>
#include "nef.h"
#include "tiff_ifd.h"

/* TIFF / Exif tags */
#define TAG_IMAGE_WIDTH     0x0100
#define TAG_IMAGE_LENGTH    0x0101
#define TAG_BITS            0x0102
#define TAG_COMPRESSION     0x0103
#define TAG_MAKE            0x010F
#define TAG_MODEL           0x0110
#define TAG_ORIENTATION     0x0112
#define TAG_SUBIFDS         0x014A
#define TAG_JPEG_OFFSET     0x0201
#define TAG_JPEG_LENGTH     0x0202
#define TAG_EXIF_IFD        0x8769
#define TAG_EXPOSURE        0x829A
#define TAG_FNUMBER         0x829D
#define TAG_ISO             0x8827
#define TAG_EXPOSURE_PROG   0x8822
#define TAG_DATETIME_ORIG   0x9003
#define TAG_EXPOSURE_BIAS   0x9204
#define TAG_METERING        0x9207
#define TAG_FLASH           0x9209
#define TAG_FOCAL           0x920A
#define TAG_MAKERNOTE       0x927C
#define TAG_WHITE_BALANCE   0xA403
#define TAG_FOCAL_35MM      0xA405
#define TAG_LENS_MODEL      0xA434

/* Nikon MakerNote (type 3) tags */
#define NIKON_ISO           0x0002
#define NIKON_QUALITY       0x0004
#define NIKON_WHITE_BALANCE 0x0005
#define NIKON_FOCUS_MODE    0x0007
#define NIKON_PREVIEW_IFD   0x0011
#define NIKON_LENS          0x0084

#define COMPRESSION_NEF     34713   /* Nikon lossless/lossy raw */

#define MAX_SUBIFDS   8
#define MAX_VISITED   32
#define MAX_DEPTH     3
#define MAX_IFD_CHAIN 4

enum { KIND_MAIN, KIND_EXIF, KIND_MAKERNOTE, KIND_NIKON_PREVIEW };

typedef struct ifd_fields {
    ns_u32 jpeg_off, jpeg_len;
    int    has_jpeg_off, has_jpeg_len;
    ns_u32 width, height, bits, compression;
    ns_u32 subifd[MAX_SUBIFDS];
    int    nsub;
    ns_u32 exif;          int has_exif;
    ns_u32 nikon_preview; int has_nikon_preview;
    ns_u32 mn_abs, mn_len; int has_mn;
} ifd_fields;

typedef struct parser {
    const ns_source *src;
    nef_info *info;
    ns_u32 visited[MAX_VISITED];
    int    nvisited;
} parser;

typedef struct walk_ctx {
    parser     *p;
    ifd_fields *f;
    int         kind;
} walk_ctx;

/* ------------------------------------------------------------------ */

static void copy_str(char *dst, const char *src, ns_u32 size)
{
    ns_u32 i;
    for (i = 0; i + 1 < size && src[i] != '\0'; i++) dst[i] = src[i];
    dst[i] = '\0';
}

/* Value with one decimal ("2.8", "16"), integer arithmetic only. */
static void fmt_dec1(char *out, ns_u32 num, ns_u32 den)
{
    ns_u32 v10;
    if (den == 0 || num > 400000000UL) { copy_str(out, "?", 4); return; }
    v10 = (num * 10 + den / 2) / den;
    if (v10 % 10 == 0) sprintf(out, "%lu", (unsigned long)(v10 / 10));
    else sprintf(out, "%lu.%lu", (unsigned long)(v10 / 10), (unsigned long)(v10 % 10));
}

static int jpeg_is_sof(ns_u8 m)
{
    return (m >= 0xC0 && m <= 0xC3) || (m >= 0xC5 && m <= 0xC7) ||
           (m >= 0xC9 && m <= 0xCB) || (m >= 0xCD && m <= 0xCF);
}

/* Find width/height in the JPEG frame header. Leaves 0 if not found. */
static void jpeg_dims(const ns_source *src, ns_u32 off, ns_u32 len,
                      ns_u16 *w, ns_u16 *h)
{
    ns_u8  b[9];
    ns_u32 pos = off + 2, end = off + len, seg;
    int    guard;

    *w = *h = 0;
    for (guard = 0; guard < 512; guard++) {
        if (pos > end || end - pos < 4) return;
        if (ns_src_read(src, pos, b, 4) != NS_OK) return;
        if (b[0] != 0xFF) return;
        if (b[1] == 0xFF) { pos++; continue; }             /* fill byte */
        if (b[1] == 0xD8 || b[1] == 0x01 ||
            (b[1] >= 0xD0 && b[1] <= 0xD7)) { pos += 2; continue; }
        if (b[1] == 0xD9 || b[1] == 0xDA) return;          /* EOI / SOS */
        seg = ((ns_u32)b[2] << 8) | b[3];
        if (seg < 2) return;
        if (jpeg_is_sof(b[1])) {
            if (end - pos < 9 || ns_src_read(src, pos, b, 9) != NS_OK) return;
            *h = (ns_u16)(((ns_u16)b[5] << 8) | b[6]);
            *w = (ns_u16)(((ns_u16)b[7] << 8) | b[8]);
            return;
        }
        pos += 2 + seg;
    }
}

static void add_preview(parser *p, const tiff_ctx *t,
                        ns_u32 rel_off, ns_u32 len, const char *where)
{
    nef_info *info = p->info;
    nef_preview *pv;
    ns_u32 abs_off;
    ns_u8  magic[2];
    int    i;

    if (info->npreviews >= NEF_MAX_PREVIEWS) return;
    if (len < 4 || tiff_abs(t, rel_off, &abs_off) != NS_OK) return;
    if (len > p->src->size - abs_off) return;
    if (ns_src_read(p->src, abs_off, magic, 2) != NS_OK) return;
    if (magic[0] != 0xFF || magic[1] != 0xD8) return;      /* not a JPEG */

    for (i = 0; i < info->npreviews; i++)                  /* duplicate? */
        if (info->previews[i].offset == abs_off) return;

    pv = &info->previews[info->npreviews++];
    pv->offset = abs_off;
    pv->length = len;
    copy_str(pv->where, where, sizeof pv->where);
    jpeg_dims(p->src, abs_off, len, &pv->width, &pv->height);
}

/* ------------------------------------------------------------------ */

static int collect(const tiff_ctx *t, const tiff_entry *e, void *user)
{
    walk_ctx   *w = (walk_ctx *)user;
    ifd_fields *f = w->f;
    nef_info   *info = w->p->info;
    ns_u32 v, n, d, i;
    char   buf[64];

    switch (w->kind) {
    case KIND_MAIN:
        switch (e->tag) {
        case TAG_IMAGE_WIDTH:  if (tiff_get_uint(t, e, 0, &v) == NS_OK) f->width = v; break;
        case TAG_IMAGE_LENGTH: if (tiff_get_uint(t, e, 0, &v) == NS_OK) f->height = v; break;
        case TAG_BITS:         if (tiff_get_uint(t, e, 0, &v) == NS_OK) f->bits = v; break;
        case TAG_COMPRESSION:  if (tiff_get_uint(t, e, 0, &v) == NS_OK) f->compression = v; break;
        case TAG_MAKE:
            if (info->make[0] == '\0') tiff_get_ascii(t, e, info->make, sizeof info->make);
            break;
        case TAG_MODEL:
            if (info->model[0] == '\0') tiff_get_ascii(t, e, info->model, sizeof info->model);
            break;
        case TAG_ORIENTATION:
            if (info->orientation == 0 && tiff_get_uint(t, e, 0, &v) == NS_OK && v <= 8)
                info->orientation = (ns_u16)v;
            break;
        case TAG_SUBIFDS:
            for (i = 0; i < e->count && f->nsub < MAX_SUBIFDS; i++)
                if (tiff_get_uint(t, e, i, &v) == NS_OK) f->subifd[f->nsub++] = v;
            break;
        case TAG_JPEG_OFFSET:
            if (tiff_get_uint(t, e, 0, &v) == NS_OK) { f->jpeg_off = v; f->has_jpeg_off = 1; }
            break;
        case TAG_JPEG_LENGTH:
            if (tiff_get_uint(t, e, 0, &v) == NS_OK) { f->jpeg_len = v; f->has_jpeg_len = 1; }
            break;
        case TAG_EXIF_IFD:
            if (tiff_get_uint(t, e, 0, &v) == NS_OK) { f->exif = v; f->has_exif = 1; }
            break;
        }
        break;

    case KIND_EXIF:
        switch (e->tag) {
        case TAG_EXPOSURE:
            if (tiff_get_rational(t, e, 0, &n, &d) == NS_OK)
                { info->exposure_num = n; info->exposure_den = d; }
            break;
        /* a non-CPU (manual) lens leaves aperture and focal length at 0:
           treat 0 as "not recorded", so nothing shows "f/0.0" or "0 mm" */
        case TAG_FNUMBER:
            if (tiff_get_rational(t, e, 0, &n, &d) == NS_OK && n != 0)
                { info->fnumber_num = n; info->fnumber_den = d; }
            break;
        case TAG_FOCAL:
            if (tiff_get_rational(t, e, 0, &n, &d) == NS_OK && n != 0)
                { info->focal_num = n; info->focal_den = d; }
            break;
        case TAG_ISO:
            if (tiff_get_uint(t, e, 0, &v) == NS_OK) info->iso = v;
            break;
        case TAG_DATETIME_ORIG:
            tiff_get_ascii(t, e, info->datetime, sizeof info->datetime);
            break;
        case TAG_EXPOSURE_PROG:
            if (tiff_get_uint(t, e, 0, &v) == NS_OK)
                { info->exposure_program = (ns_u16)v; info->has_exposure_program = 1; }
            break;
        case TAG_EXPOSURE_BIAS:     /* SRATIONAL: the numerator is signed */
            if (tiff_get_rational(t, e, 0, &n, &d) == NS_OK && d != 0)
                { info->bias_num = n; info->bias_den = d; info->has_bias = 1; }
            break;
        case TAG_METERING:
            if (tiff_get_uint(t, e, 0, &v) == NS_OK)
                { info->metering = (ns_u16)v; info->has_metering = 1; }
            break;
        case TAG_FLASH:
            if (tiff_get_uint(t, e, 0, &v) == NS_OK)
                { info->flash = (ns_u16)v; info->has_flash = 1; }
            break;
        case TAG_WHITE_BALANCE:
            if (tiff_get_uint(t, e, 0, &v) == NS_OK)
                { info->white_balance = (ns_u16)v; info->has_white_balance = 1; }
            break;
        case TAG_FOCAL_35MM:
            if (tiff_get_uint(t, e, 0, &v) == NS_OK) info->focal35 = (ns_u16)v;
            break;
        case TAG_LENS_MODEL:
            if (tiff_get_ascii(t, e, buf, sizeof buf) == NS_OK && buf[0] != '\0')
                copy_str(info->lens, buf, sizeof info->lens);
            break;
        case TAG_MAKERNOTE:
            if (tiff_value_offset(t, e, &v) == NS_OK)
                { f->mn_abs = v; f->mn_len = e->count; f->has_mn = 1; }
            break;
        }
        break;

    case KIND_MAKERNOTE:
        switch (e->tag) {
        case NIKON_ISO:          /* SHORT[2]: 0, ISO */
            if (info->iso == 0 && tiff_get_uint(t, e, 1, &v) == NS_OK) info->iso = v;
            break;
        case NIKON_QUALITY:
            tiff_get_ascii(t, e, info->nikon_quality, sizeof info->nikon_quality);
            break;
        case NIKON_WHITE_BALANCE:
            tiff_get_ascii(t, e, info->nikon_wb, sizeof info->nikon_wb);
            break;
        case NIKON_FOCUS_MODE:
            tiff_get_ascii(t, e, info->nikon_focus, sizeof info->nikon_focus);
            break;
        case NIKON_PREVIEW_IFD:
            if (tiff_get_uint(t, e, 0, &v) == NS_OK)
                { f->nikon_preview = v; f->has_nikon_preview = 1; }
            break;
        case NIKON_LENS:         /* RATIONAL[4]: min/max focal, max aperture at both */
            if (info->lens[0] == '\0' && e->count >= 4) {
                ns_u32 fn[4], fd[4];
                char a[12], b[12], c[12], dd[12];
                for (i = 0; i < 4; i++)
                    if (tiff_get_rational(t, e, i, &fn[i], &fd[i]) != NS_OK) return 0;
                /* non-CPU lens without entered data: all values are 0 */
                if (fn[0] == 0 || fd[0] == 0) break;
                fmt_dec1(a, fn[0], fd[0]); fmt_dec1(b, fn[1], fd[1]);
                fmt_dec1(c, fn[2], fd[2]); fmt_dec1(dd, fn[3], fd[3]);
                if (strcmp(a, b) == 0) sprintf(buf, "%smm", a);
                else                   sprintf(buf, "%s-%smm", a, b);
                if (strcmp(c, dd) == 0) sprintf(buf + strlen(buf), " f/%s", c);
                else                    sprintf(buf + strlen(buf), " f/%s-%s", c, dd);
                copy_str(info->lens, buf, sizeof info->lens);
            }
            break;
        }
        break;

    case KIND_NIKON_PREVIEW:
        if (e->tag == TAG_JPEG_OFFSET && tiff_get_uint(t, e, 0, &v) == NS_OK)
            { f->jpeg_off = v; f->has_jpeg_off = 1; }
        if (e->tag == TAG_JPEG_LENGTH && tiff_get_uint(t, e, 0, &v) == NS_OK)
            { f->jpeg_len = v; f->has_jpeg_len = 1; }
        break;
    }
    return 0;   /* keep walking */
}

static int already_visited(parser *p, ns_u32 abs_off)
{
    int i;
    for (i = 0; i < p->nvisited; i++)
        if (p->visited[i] == abs_off) return 1;
    if (p->nvisited < MAX_VISITED) p->visited[p->nvisited++] = abs_off;
    else return 1;   /* too many directories: stop descending */
    return 0;
}

static void parse_makernote(parser *p, ns_u32 mn_abs, ns_u32 mn_len);

/* Walk one directory and everything hanging off it. */
static int visit(parser *p, const tiff_ctx *t, ns_u32 rel, int kind,
                 const char *where, int depth, ns_u32 *next)
{
    ifd_fields f;
    walk_ctx   w;
    ns_u32     abs_off;
    int        err, i;
    char       label[24];

    if (next) *next = 0;
    if (depth > MAX_DEPTH) return NS_OK;
    if ((err = tiff_abs(t, rel, &abs_off)) != NS_OK) return err;
    if (already_visited(p, abs_off)) return NS_OK;

    memset(&f, 0, sizeof f);
    w.p = p; w.f = &f; w.kind = kind;
    if ((err = tiff_walk_ifd(t, rel, collect, &w, next)) != NS_OK) return err;

    if (f.has_jpeg_off && f.has_jpeg_len)
        add_preview(p, t, f.jpeg_off, f.jpeg_len, where);

    if (kind == KIND_MAIN) {
        if (f.compression == COMPRESSION_NEF && p->info->raw_width == 0) {
            p->info->raw_width = f.width;
            p->info->raw_height = f.height;
            p->info->raw_bits = (ns_u16)f.bits;
            p->info->raw_compression = (ns_u16)f.compression;
        }
        for (i = 0; i < f.nsub; i++) {
            sprintf(label, "SubIFD %d", i);
            visit(p, t, f.subifd[i], KIND_MAIN, label, depth + 1, NULL);  /* errors ignored */
        }
        if (f.has_exif)
            visit(p, t, f.exif, KIND_EXIF, "Exif", depth + 1, NULL);
    }
    if (kind == KIND_EXIF && f.has_mn)
        parse_makernote(p, f.mn_abs, f.mn_len);
    if (kind == KIND_MAKERNOTE && f.has_nikon_preview)
        visit(p, t, f.nikon_preview, KIND_NIKON_PREVIEW, "MakerNote preview",
              depth + 1, NULL);
    return NS_OK;
}

/* Nikon type-3 MakerNote: "Nikon\0" + version + embedded TIFF at +10. */
static void parse_makernote(parser *p, ns_u32 mn_abs, ns_u32 mn_len)
{
    ns_u8    h[10];
    tiff_ctx mt;
    ns_u32   first;

    if (mn_len < 18) return;
    if (ns_src_read(p->src, mn_abs, h, 10) != NS_OK) return;
    if (memcmp(h, "Nikon\0", 6) != 0 || h[6] != 0x02) return;   /* other types: skip */
    if (tiff_open(&mt, p->src, mn_abs + 10, &first) != NS_OK) return;
    visit(p, &mt, first, KIND_MAKERNOTE, "MakerNote", 1, NULL);
}

/* ------------------------------------------------------------------ */

int nef_parse(const ns_source *src, nef_info *info)
{
    parser   p;
    tiff_ctx t;
    ns_u32   ifd, next;
    int      err, i;
    char     label[24];

    memset(info, 0, sizeof *info);
    memset(&p, 0, sizeof p);
    p.src = src;
    p.info = info;

    if ((err = tiff_open(&t, src, 0, &ifd)) != NS_OK) return err;

    /* IFD0 must be readable; later IFDs in the chain are optional */
    for (i = 0; i < MAX_IFD_CHAIN && ifd != 0; i++) {
        sprintf(label, "IFD%d", i);
        err = visit(&p, &t, ifd, KIND_MAIN, label, 0, &next);
        if (err != NS_OK) return i == 0 ? err : NS_OK;
        ifd = next;
    }
    return NS_OK;
}

const nef_preview *nef_pick_largest(const nef_info *info)
{
    const nef_preview *best = NULL;
    ns_u32 best_px = 0, px;
    int i;

    for (i = 0; i < info->npreviews; i++) {
        const nef_preview *pv = &info->previews[i];
        px = (ns_u32)pv->width * pv->height;
        if (best == NULL || px > best_px ||
            (px == best_px && pv->length > best->length)) {
            best = pv;
            best_px = px;
        }
    }
    return best;
}

const nef_preview *nef_pick_smallest(const nef_info *info, ns_u16 min_width)
{
    const nef_preview *best = NULL;
    ns_u32 best_px = 0, px;
    int i;

    for (i = 0; i < info->npreviews; i++) {
        const nef_preview *pv = &info->previews[i];
        if (pv->width == 0 || pv->width < min_width) continue;
        px = (ns_u32)pv->width * pv->height;
        if (best == NULL || px < best_px) { best = pv; best_px = px; }
    }
    return best ? best : nef_pick_largest(info);
}

const nef_preview *nef_pick_display(const nef_info *info, ns_u16 max_width)
{
    const nef_preview *best = NULL;
    int i;

    for (i = 0; i < info->npreviews; i++) {
        const nef_preview *pv = &info->previews[i];
        if (pv->width == 0 || pv->width > max_width) continue;
        if (best == NULL || pv->width > best->width) best = pv;
    }
    return best ? best : nef_pick_smallest(info, 0);
}

int nef_copy_preview(const ns_source *src, const nef_preview *pv,
                     nef_write_fn write, void *ctx)
{
    /* static: classic Mac stacks are small (8-32 KB on 68k) */
    static ns_u8 buf[16384];
    ns_u32 done = 0, n;

    if (pv == NULL) return NS_ERR_NO_PREVIEW;
    while (done < pv->length) {
        n = pv->length - done;
        if (n > sizeof buf) n = sizeof buf;
        if (ns_src_read(src, pv->offset + done, buf, n) != NS_OK) return NS_ERR_IO;
        if (write(ctx, buf, n) != 0) return NS_ERR_WRITE;
        done += n;
    }
    return NS_OK;
}
