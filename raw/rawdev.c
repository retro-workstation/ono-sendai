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
 * rawdev.c - Ono-Sendai: RAW development (wraps dcraw 9.28 as a library)
 *
 * dcraw is a single C file full of global state. It is included here
 * (patched by tools/patch_dcraw.py) so that this file can reach those
 * globals, with main() renamed and malloc/free redirected to rawmem.
 * No Mac headers may be included in this translation unit.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE             /* fopencookie */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <sys/types.h>

#include "rawdev.h"
#include "rawmem.h"

/* the preview copy outlives a development run, so it must not come from
   rawmem: ono_free_all() releases everything after each run */
static void *keep_malloc(size_t n) { return malloc(n); }
static void  keep_free(void *p)    { free(p); }

#define malloc  ono_malloc
#define calloc  ono_calloc
#define realloc ono_realloc
#define free    ono_free
#define main    dcraw_main
#ifndef NODEPS
#define NODEPS                  /* no libjpeg, lcms, jasper */
#endif

#include "../third_party/dcraw/dcraw_onosendai.c"

#undef main

/* ---- state of the current run ---------------------------------------- */

typedef struct { const ns_source *src; ns_u32 pos; } ono_cookie;

static ono_cookie        g_ck;
static const rawdev_sink *g_sink;
static int               g_cancel, g_done, g_sinkerr, g_half;
static double            g_pbase, g_pspan;   /* progress range of the current strip */

/* test only: take the white level from the full-size picture (a second
   pass over all strips), which makes the output identical to stock dcraw */
int rawdev_exact_white = 0;
static uchar             g_tone[256];

/* ---- input: a FILE on top of the ns_source ---------------------------- */

static ssize_t ck_read(void *c, char *buf, size_t n)
{
    ono_cookie *k = (ono_cookie *)c;
    ns_u32 left = k->pos < k->src->size ? k->src->size - k->pos : 0;

    if (n > left) n = left;
    if (n == 0) return 0;
    if (ns_src_read(k->src, k->pos, buf, (ns_u32)n) != NS_OK) return -1;
    k->pos += (ns_u32)n;
    return (ssize_t)n;
}

#if defined(__GLIBC__)
typedef off64_t ck_off;
#elif defined(__LARGE64_FILES)
typedef _off64_t ck_off;
#else
typedef off_t ck_off;
#endif

static int ck_seek(void *c, ck_off *off, int whence)
{
    ono_cookie *k = (ono_cookie *)c;
    long long p = *off;

    if (whence == SEEK_CUR) p += k->pos;
    else if (whence == SEEK_END) p += k->src->size;
    if (p < 0 || p > 0x7fffffffLL) return -1;
    k->pos = (ns_u32)p;
    *off = (ck_off)p;
    return 0;
}

static int ck_close(void *c)
{
    (void)c;
    return 0;
}

static FILE *ono_fopen_cb(const char *name)
{
    cookie_io_functions_t io;
    FILE *f;

    (void)name;
    io.read = ck_read;
    io.write = NULL;
    io.seek = ck_seek;
    io.close = ck_close;
    g_ck.pos = 0;
    f = fopencookie(&g_ck, "rb", io);
    if (f) setvbuf(f, NULL, _IOFBF, 32768);
    return f;
}

/* ---- progress -----------------------------------------------------------
   half size: decoding 0..80 %, output 80..100 %
   full size: decoding 0..30 %, white level 30..38 %, strips 38..100 %    */

static void report(int percent)
{
    if (g_sink->progress && g_sink->progress(g_sink->ctx, percent)) {
        g_cancel = 1;
        longjmp(failure, 1);
    }
}

static void ono_progress_cb(int row, int rows)
{
    report(rows > 0 ? row * (g_half ? 80 : 30) / rows : 0);
}

static void ono_progress2_cb(int row, int rows)
{
    report((int)(g_pbase + (rows > 0 ? g_pspan * row / rows : 0)));
}

/* S-curve y = x - a*sin(2*pi*x)/(2*pi): slope 1+a in the mid-tones, 1-a at
   both ends, black and white stay where they are. */
static void make_tone(int contrast)
{
    double a = contrast == RAWDEV_CONTRAST_STRONG ? 0.6 :
               contrast == RAWDEV_CONTRAST_MEDIUM ? 0.35 : 0.0;
    int i;

    for (i = 0; i < 256; i++) {
        double x = i / 255.0;
        double y = x - a * sin(2 * 3.14159265358979 * x) / (2 * 3.14159265358979);
        int v = (int)(y * 255.0 + 0.5);
        g_tone[i] = (uchar)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
}

/* ---- output: dcraw's write_ppm_tiff() for 8 bit, into the sink --------- */

static void ono_write_cb(void)
{
    uchar *ppm;
    int c, row, col, soff, rstep, cstep;
    int perc, val, total, white = 0x2000;

    if (colors != 3) { g_sinkerr = 1; longjmp(failure, 1); }

    perc = width * height * 0.01;         /* 99th percentile white level */
    if (fuji_width) perc /= 2;
    if (!((highlight & ~2) || no_auto_bright))
        for (white = c = 0; c < colors; c++) {
            for (val = 0x2000, total = 0; --val > 32; )
                if ((total += histogram[c][val]) > perc) break;
            if (white < val) white = val;
        }
    gamma_curve(gamm[0], gamm[1], 2, (white << 3) / bright);
    iheight = height;
    iwidth  = width;
    if (flip & 4) SWAP(height, width);
    ppm = (uchar *)calloc(width, 3);
    merror(ppm, "ono_write_cb()");

    if (g_sink->begin(g_sink->ctx, width, height)) { g_sinkerr = 1; longjmp(failure, 1); }

    soff  = flip_index(0, 0);
    cstep = flip_index(0, 1) - soff;
    rstep = flip_index(1, 0) - flip_index(0, width);
    for (row = 0; row < height; row++, soff += rstep) {
        for (col = 0; col < width; col++, soff += cstep)
            FORCC ppm[col * 3 + c] = g_tone[curve[image[soff][c]] >> 8];
        if (g_sink->row(g_sink->ctx, row, ppm)) { g_sinkerr = 1; longjmp(failure, 1); }
        if (!(row & 63)) report(80 + row * 20 / height);
    }
    free(ppm);
    g_done = 1;
}

/* ---- full size in strips ------------------------------------------------
   Stock dcraw unpacks the sensor data (2 bytes per pixel) into a picture of
   8 bytes per pixel and works on that in one piece: 210 MB for 21 megapixels.
   Here the raw data stay loaded and the picture is developed in strips of
   STRIP rows (or columns, for pictures taken upright), each with MARGIN
   extra rows on both sides so that the interpolation sees the same
   neighbours as in the whole picture. Each strip runs through dcraw's own
   scale_colors / pre_interpolate / ahd_interpolate / convert_to_rgb.

   Two things need the whole picture and are done beforehand on the raw data:
   automatic white balance, and the white level (99th percentile of the
   histogram). The white level is taken from a half-size development, which
   needs no interpolation; it can differ from the full-size one by a notch. */

#define STRIP  512
#define MARGIN 16               /* multiple of 16: keeps the filter pattern */

typedef struct {
    unsigned height, width, iheight, iwidth, top_margin, left_margin, shrink;
    unsigned filters, colors, maximum, black, mix_green, raw_color;
    int      half_size, use_auto_wb, use_camera_wb;
    float    pre_mul[4];
    ushort   cblack[4102];
} strip_state;

static strip_state g_base;
static int         g_hist[3][0x2000];

static void st_save(strip_state *t)
{
    t->height = height; t->width = width; t->iheight = iheight; t->iwidth = iwidth;
    t->top_margin = top_margin; t->left_margin = left_margin; t->shrink = shrink;
    t->filters = filters; t->colors = colors; t->maximum = maximum; t->black = black;
    t->mix_green = mix_green; t->raw_color = raw_color;
    t->half_size = half_size; t->use_auto_wb = use_auto_wb; t->use_camera_wb = use_camera_wb;
    memcpy(t->pre_mul, pre_mul, sizeof pre_mul);
    memcpy(t->cblack, cblack, sizeof cblack);
}

static void st_restore(const strip_state *t)
{
    height = t->height; width = t->width; iheight = t->iheight; iwidth = t->iwidth;
    top_margin = t->top_margin; left_margin = t->left_margin; shrink = t->shrink;
    filters = t->filters; colors = t->colors; maximum = t->maximum; black = t->black;
    mix_green = t->mix_green; raw_color = t->raw_color;
    half_size = t->half_size; use_auto_wb = t->use_auto_wb; use_camera_wb = t->use_camera_wb;
    memcpy(pre_mul, t->pre_mul, sizeof pre_mul);
    memcpy(cblack, t->cblack, sizeof cblack);
}

/* the automatic white balance of scale_colors(), read from the raw data */
static void st_auto_wb(void)
{
    unsigned bottom, right, row, col, x, y, c, sum[8];
    int val;
    double dsum[8];

    memset(dsum, 0, sizeof dsum);
    bottom = MIN(greybox[1] + greybox[3], height);
    right  = MIN(greybox[0] + greybox[2], width);
    for (row = greybox[1]; row < bottom; row += 8)
        for (col = greybox[0]; col < right; col += 8) {
            memset(sum, 0, sizeof sum);
            for (y = row; y < row + 8 && y < bottom; y++)
                for (x = col; x < col + 8 && x < right; x++) {
                    c = fcol(y, x);
                    val = RAW(y + top_margin, x + left_margin);
                    if (val > maximum - 25) goto skip_block;
                    if ((val -= cblack[c]) < 0) val = 0;
                    sum[c] += val;
                    sum[c + 4]++;
                }
            FORC(8) dsum[c] += sum[c];
skip_block: ;
        }
    FORC4 if (dsum[c]) pre_mul[c] = dsum[c + 4] / dsum[c];
}

/* unpack sensor rows/columns [lo,hi) into the strip buffer and set dcraw's
   geometry to that strip. cols != 0: the strip runs along columns. */
static void st_load(ushort (*buf)[4], int cols, int lo, int hi)
{
    int row, col;

    st_restore(&g_base);
    if (cols) { width  = hi - lo; left_margin = g_base.left_margin + lo; }
    else      { height = hi - lo; top_margin  = g_base.top_margin  + lo; }
    iheight = (height + shrink) >> shrink;
    iwidth  = (width  + shrink) >> shrink;
    image = buf;
    memset(image, 0, (size_t)iheight * iwidth * sizeof *image);
    for (row = 0; row < height; row++)
        for (col = 0; col < width; col++)
            BAYER2(row, col) = RAW(row + top_margin, col + left_margin);
}

static void st_to_rgb(void)
{
    convert_to_rgb();
    if (oprof) { free(oprof); oprof = 0; }      /* allocated on every call */
}

/* white level as in write_ppm_tiff(), from g_hist */
static void st_curve(int pixels)
{
    int c, val, total, white = 0x2000;
    int perc = pixels * 0.01;

    for (white = c = 0; c < 3; c++) {
        for (val = 0x2000, total = 0; --val > 32; )
            if ((total += g_hist[c][val]) > perc) break;
        if (white < val) white = val;
    }
    gamma_curve(gamm[0], gamm[1], 2, (white << 3) / bright);
}

/* histogram of a half-size development, strip by strip */
static void st_half_histogram(ushort (*buf)[4])
{
    int lo, hi, i, c, H = g_base.height;

    for (lo = 0; lo < H; lo = hi) {
        hi = MIN(lo + STRIP / 2, H);
        g_base.half_size = g_base.shrink = 1;
        st_load(buf, 0, lo, hi);
        g_base.half_size = g_base.shrink = 0;
        scale_colors();
        pre_interpolate();
        if (mix_green)
            for (colors = 3, i = 0; i < height * width; i++)
                image[i][1] = (image[i][1] + image[i][3]) >> 1;
        st_to_rgb();
        FORC3 for (i = 0; i < 0x2000; i++) g_hist[c][i] += histogram[c][i];
        image = 0;
        report(30 + 8 * hi / H);
    }
}

/* develop sensor rows/columns [lo,hi); returns the first one in the buffer */
static int st_develop(ushort (*buf)[4], int cols, int lo, int hi, int first)
{
    int L  = cols ? g_base.width : g_base.height;
    int e0 = MAX(lo - MARGIN, 0), e1 = MIN(hi + MARGIN, L);

    st_load(buf, cols, e0, e1);
    scale_colors();
    pre_interpolate();
    ono_keep_cielab = !first;
    ahd_interpolate();
    ono_keep_cielab = 0;
    st_to_rgb();
    return e0;
}

/* pass 0: histogram of the full-size picture (rawdev_exact_white)
   pass 1: hand the rows to the sink, in the order the flip asks for */
static void st_pass(ushort (*buf)[4], int pass, uchar *ppm)
{
    int H = g_base.height, W = g_base.width;
    int cols = (flip & 4) != 0;
    int L = cols ? W : H;                   /* strips run along this axis   */
    int N = cols ? H : W;                   /* pixels per output row        */
    int rev  = cols ? (flip & 1) : (flip & 2);      /* strips back to front */
    int mirr = cols ? (flip & 2) : (flip & 1);      /* row right to left    */
    int nb = (L + STRIP - 1) / STRIP, b, k, lo, hi, e0, n, s, i, j, c, orow = 0;
    ushort (*pix)[4];
    double p0 = pass ? (rawdev_exact_white ? 69 : 38) : 38;
    double p1 = pass ? 100 : 69;

    if (!rawdev_exact_white) p1 = 100;
    for (k = 0; k < nb; k++) {
        b  = rev ? nb - 1 - k : k;
        lo = b * STRIP;
        hi = MIN(lo + STRIP, L);
        g_pbase = p0 + (p1 - p0) * k / nb;
        g_pspan = (p1 - p0) / nb * 0.8;
        e0 = st_develop(buf, cols, lo, hi, k == 0 && (pass == 0 || !rawdev_exact_white));
        n  = cols ? width : W;              /* width of the strip buffer    */
        for (i = 0; i < hi - lo; i++) {
            s = rev ? hi - 1 - i : lo + i;  /* sensor row or column         */
            for (j = 0; j < N; j++) {
                int t = mirr ? N - 1 - j : j;
                pix = cols ? image + (long)t * n + (s - e0)
                           : image + (long)(s - e0) * n + t;
                if (pass) FORC3 ppm[j * 3 + c] = g_tone[curve[pix[0][c]] >> 8];
                else      FORC3 g_hist[c][pix[0][c] >> 3]++;
            }
            if (pass && g_sink->row(g_sink->ctx, orow, ppm)) { g_sinkerr = 1; longjmp(failure, 1); }
            orow++;
        }
        image = 0;
    }
    report((int)p1);
}

/* called by dcraw's main() when the raw data are loaded */
static int ono_strips_cb(void)
{
    ushort (*buf)[4];
    uchar *ppm;
    unsigned i, c;
    int cols = (flip & 4) != 0, bw, bh;

    /* only what the strips handle exactly like main(): a plain Bayer sensor,
       AHD interpolation, dcraw's default options */
    if (filters <= 1000 || colors != 3 || is_foveon || fuji_width || shrink ||
        zero_is_bad || document_mode || highlight || med_passes ||
        four_color_rgb || user_mul[0] || threshold ||
        aber[0] != 1 || aber[2] != 1 ||
        load_raw == &phase_one_load_raw || load_raw == &phase_one_load_raw_c ||
        load_raw == &canon_600_load_raw) {
        g_sinkerr = 0;
        longjmp(failure, 1);                /* -> RAWDEV_ERR_FAILED */
    }

    /* main(): black level from the masked pixels, then the black arithmetic */
    ono_nocrop = 1;
    crop_masked_pixels();
    ono_nocrop = 0;
    i = cblack[3];
    FORC3 if (i > cblack[c]) i = cblack[c];
    FORC4 cblack[c] -= i;
    black += i;
    i = cblack[6];
    FORC (cblack[4] * cblack[5])
        if (i > cblack[6 + c]) i = cblack[6 + c];
    FORC (cblack[4] * cblack[5])
        cblack[6 + c] -= i;
    black += i;
    FORC4 cblack[c] += black;
    if (cblack[4] && cblack[5]) longjmp(failure, 1);    /* per-pixel black pattern */

    if (use_auto_wb || (use_camera_wb && cam_mul[0] == -1)) {
        st_auto_wb();
        use_auto_wb = use_camera_wb = 0;    /* pre_mul is final */
    }
    st_save(&g_base);

    bw = cols ? STRIP + 2 * MARGIN : width;
    bh = cols ? height : STRIP + 2 * MARGIN;
    buf = (ushort (*)[4])calloc(bh, bw * sizeof *buf);
    merror(buf, "ono_strips_cb()");
    ppm = (uchar *)calloc(cols ? height : width, 3);
    merror(ppm, "ono_strips_cb()");

    memset(g_hist, 0, sizeof g_hist);
    if (rawdev_exact_white) {
        st_pass(buf, 0, ppm);
        st_curve(g_base.width * g_base.height);
    } else {
        st_half_histogram(buf);
        st_curve(((g_base.width + 1) >> 1) * ((g_base.height + 1) >> 1));
    }

    if (g_sink->begin(g_sink->ctx, cols ? g_base.height : g_base.width,
                                   cols ? g_base.width : g_base.height)) {
        g_sinkerr = 1;
        longjmp(failure, 1);
    }
    st_pass(buf, 1, ppm);

    st_restore(&g_base);
    image = 0;
    free(ppm);
    free(buf);
    g_done = 1;
    return 1;
}

/* ---- small preview for the develop palette ----------------------------- */

struct rawdev_preview {
    int             w, h;           /* sensor orientation, half-size grid / k */
    unsigned short *px;             /* w*h*9 per preview pixel: average of the
                                       cells that are not clipped (4 colours),
                                       share of clipped cells (0..65535), and
                                       one cell as it is (4 colours) for the
                                       white level                             */
    float           cam_mul[4];     /* white balance: camera (MakerNote)      */
    float           day_mul[4];     /*                daylight (colour matrix)*/
    float           auto_mul[4];    /*                grey world, as dcraw -a */
    int             cam_ok;
    unsigned        cblack[4], black, maximum;
    float           rgb_cam[3][4];
    unsigned        flip;
};

static int             g_wantdim = 0;
static rawdev_preview *g_prev = NULL;
static int             g_phist[3][0x2000];

void rawdev_want_preview(int maxdim) { g_wantdim = maxdim; }

rawdev_preview *rawdev_take_preview(void)
{
    rawdev_preview *p = g_prev;
    g_prev = NULL;
    return p;
}

void rawdev_free_preview(rawdev_preview *p)
{
    if (p == NULL) return;
    if (p->px != NULL) keep_free(p->px);
    keep_free(p);
}

void rawdev_preview_size(const rawdev_preview *p, int *w, int *h)
{
    if (p->flip & 4) { *w = p->h; *h = p->w; }
    else             { *w = p->w; *h = p->h; }
}

/* called by dcraw's main() (half size) after the black level is known,
   before scale_colors(): image[] holds all four colours of each 2x2 cell */
static void ono_capture_cb(void)
{
    rawdev_preview *p;
    unsigned long   sum[4], nsat, ncell;
    unsigned        bottom, right, row, col, x, y, c, s[8];
    int             k, w, h, i, j, val;
    double          dsum[8];

    if (g_wantdim <= 0 || !half_size || shrink != 1 || filters <= 1000 ||
        colors != 3 || cblack[4] || cblack[5] || !image) return;
    k = ((iwidth > iheight ? iwidth : iheight) + g_wantdim - 1) / g_wantdim;
    if (k < 1) k = 1;
    w = iwidth / k;
    h = iheight / k;
    if (w < 1 || h < 1) return;
    p = (rawdev_preview *)keep_malloc(sizeof *p);
    if (p == NULL) return;
    memset(p, 0, sizeof *p);
    p->px = (unsigned short *)keep_malloc((size_t)w * h * 9 * sizeof(unsigned short));
    if (p->px == NULL) { keep_free(p); return; }
    p->w = w;
    p->h = h;

    /* k x k cells per preview pixel. Clipped cells are counted, not
       averaged: dcraw turns each of them into white after the white
       balance, while an average of clipped and dark cells would come out
       tinted (the multiplied red and blue outgrow the clipped green). */
    for (y = 0; y < (unsigned)h; y++)
        for (x = 0; x < (unsigned)w; x++) {
            unsigned short *d = p->px + (y * w + x) * 9;
            ushort *mid = image[(y * k + k / 2) * iwidth + x * k + k / 2];
            sum[0] = sum[1] = sum[2] = sum[3] = 0;
            nsat = ncell = 0;
            for (j = 0; j < k; j++)
                for (i = 0; i < k; i++) {
                    ushort *cell = image[(y * k + j) * iwidth + x * k + i];
                    if (cell[0] > maximum - 25 || cell[1] > maximum - 25 ||
                        cell[2] > maximum - 25 || cell[3] > maximum - 25) { nsat++; continue; }
                    FORC4 sum[c] += cell[c];
                    ncell++;
                }
            FORC4 d[c] = ncell ? (unsigned short)(sum[c] / ncell) : 0;
            d[4] = (unsigned short)(nsat * 65535UL / (unsigned long)(k * k));
            FORC4 d[5 + c] = mid[c];
        }

    FORC4 p->cblack[c] = cblack[c];
    p->black   = black;
    p->maximum = maximum;
    memcpy(p->rgb_cam, rgb_cam, sizeof p->rgb_cam);
    FORC4 p->day_mul[c] = pre_mul[c];   /* scale_colors() has not run yet */
    FORC4 p->cam_mul[c] = cam_mul[c];
    p->cam_ok = cam_mul[0] != -1 && cam_mul[0] > 0 && cam_mul[2] > 0;
    p->flip   = flip;

    /* automatic white balance exactly as scale_colors() does it */
    memset(dsum, 0, sizeof dsum);
    bottom = MIN(greybox[1] + greybox[3], height);
    right  = MIN(greybox[0] + greybox[2], width);
    for (row = greybox[1]; row < bottom; row += 8)
        for (col = greybox[0]; col < right; col += 8) {
            memset(s, 0, sizeof s);
            for (y = row; y < row + 8 && y < bottom; y++)
                for (x = col; x < col + 8 && x < right; x++) {
                    c = fcol(y, x);
                    val = BAYER2(y, x);
                    if (val > (int)maximum - 25) goto skip_block;
                    if ((val -= cblack[c]) < 0) val = 0;
                    s[c] += val;
                    s[c + 4]++;
                }
            FORC(8) dsum[c] += s[c];
skip_block: ;
        }
    FORC4 p->auto_mul[c] = dsum[c] ? (float)(dsum[c + 4] / dsum[c]) : p->day_mul[c];

    if (g_prev != NULL) rawdev_free_preview(g_prev);
    g_prev = p;
}

/* flip_index() for the copy */
static int prev_index(const rawdev_preview *p, int row, int col)
{
    int t;
    if (p->flip & 4) { t = row; row = col; col = t; }
    if (p->flip & 2) row = p->h - 1 - row;
    if (p->flip & 1) col = p->w - 1 - col;
    return row * p->w + col;
}

/* the rest of dcraw's half-size path, on the small copy: scale_colors(),
   mixing the greens, convert_to_rgb(), the white level and gamma of
   write_ppm_tiff(), then our tone curve */
int rawdev_render_preview(const rawdev_preview *p, const rawdev_opts *o,
                          unsigned char *rgb)
{
    const float    *m;
    float           mul[4], scale[4], dmin, out[3], wout[3], f;
    unsigned short *lin;
    int             n, i, c, v[4], val, total, white, perc, ow, oh;
    int             row, col, soff, cstep, rstep;
    float           br;

    if (p == NULL || rgb == NULL) return RAWDEV_ERR_FAILED;
    n = p->w * p->h;
    lin = (unsigned short *)keep_malloc((size_t)n * 3 * sizeof(unsigned short));
    if (lin == NULL) return RAWDEV_ERR_FAILED;

    if (o->wb == RAWDEV_WB_AUTO)                     m = p->auto_mul;
    else if (o->wb == RAWDEV_WB_CAMERA && p->cam_ok) m = p->cam_mul;
    else if (o->wb == RAWDEV_WB_CAMERA)              m = p->auto_mul;  /* as dcraw */
    else                                             m = p->day_mul;
    FORC4 mul[c] = m[c];
    if (mul[1] == 0) mul[1] = 1;
    if (mul[3] == 0) mul[3] = mul[1];
    for (dmin = mul[0], c = 1; c < 4; c++) if (mul[c] < dmin) dmin = mul[c];
    FORC4 scale[c] = mul[c] / dmin * 65535.0 / (double)(p->maximum - p->black);

    /* a clipped cell: every colour at 65535 after scaling */
    FORC3 wout[c] = 0;
    for (i = 0; i < 3; i++) {
        float t = 0;
        FORC3 t += p->rgb_cam[i][c] * 65535.0f;
        wout[i] = (float)CLIP((int)t);
    }

    /* white level from the single cells, each developed as dcraw would.
       Averaged cells would hide the brightest one percent (small lights)
       and the whole picture would come out too bright. */
    memset(g_phist, 0, sizeof g_phist);
    for (i = 0; i < n; i++) {
        const unsigned short *s = p->px + i * 9 + 5;
        FORC4 {
            if (!(val = s[c])) { v[c] = 0; continue; }
            val -= p->cblack[c];
            val *= scale[c];
            v[c] = CLIP(val);
        }
        v[1] = (v[1] + v[3]) >> 1;
        out[0] = out[1] = out[2] = 0;
        FORC3 {
            out[0] += p->rgb_cam[0][c] * v[c];
            out[1] += p->rgb_cam[1][c] * v[c];
            out[2] += p->rgb_cam[2][c] * v[c];
        }
        FORC3 g_phist[c][CLIP((int)out[c]) >> 3]++;
    }
    perc = n * 0.01;
    for (white = c = 0; c < 3; c++) {
        for (val = 0x2000, total = 0; --val > 32; )
            if ((total += g_phist[c][val]) > perc) break;
        if (white < val) white = val;
    }

    /* the picture itself from the averages */
    for (i = 0; i < n; i++) {
        const unsigned short *s = p->px + i * 9;
        FORC4 {
            if (!(val = s[c])) { v[c] = 0; continue; }
            val -= p->cblack[c];
            val *= scale[c];
            v[c] = CLIP(val);
        }
        v[1] = (v[1] + v[3]) >> 1;
        out[0] = out[1] = out[2] = 0;
        FORC3 {
            out[0] += p->rgb_cam[0][c] * v[c];
            out[1] += p->rgb_cam[1][c] * v[c];
            out[2] += p->rgb_cam[2][c] * v[c];
        }
        f = s[4] / 65535.0f;
        FORC3 {
            val = CLIP((int)out[c]);
            lin[i * 3 + c] = (unsigned short)((1.0f - f) * val + f * wout[c] + 0.5f);
        }
    }
    br = o->brightness > 0 ? o->brightness / 100.0f : 1.0f;
    gamma_curve(gamm[0], gamm[1], 2, (white << 3) / br);
    make_tone(o->contrast);

    /* rotate like ono_write_cb() / flip_index() */
    ow = p->w; oh = p->h;
    if (p->flip & 4) { ow = p->h; oh = p->w; }
    soff  = prev_index(p, 0, 0);
    cstep = prev_index(p, 0, 1) - soff;
    rstep = prev_index(p, 1, 0) - prev_index(p, 0, ow);
    for (row = 0; row < oh; row++, soff += rstep)
        for (col = 0; col < ow; col++, soff += cstep)
            FORC3 *rgb++ = g_tone[curve[lin[soff * 3 + c]] >> 8];

    keep_free(lin);
    return RAWDEV_OK;
}

/* ---- public ----------------------------------------------------------- */

void rawdev_default_opts(rawdev_opts *o)
{
    o->half_size = 1;
    o->wb = RAWDEV_WB_CAMERA;
    o->brightness = 100;
    o->contrast = RAWDEV_CONTRAST_LINEAR;
}

int rawdev_develop(const ns_source *src, const char *name, const rawdev_opts *opts,
                   const rawdev_sink *sink)
{
    const char *argv[3];

    g_ck.src = src;
    g_ck.pos = 0;
    g_sink = sink;
    g_cancel = g_done = g_sinkerr = 0;
    g_half = opts->half_size != 0;
    make_tone(opts->contrast);

    ono_fopen     = ono_fopen_cb;
    ono_write     = ono_write_cb;
    ono_progress  = ono_progress_cb;
    ono_progress2 = ono_progress2_cb;
    ono_strips    = g_half ? NULL : ono_strips_cb;   /* full size: always in strips */
    ono_capture   = (g_half && g_wantdim > 0) ? ono_capture_cb : NULL;
    ono_nocrop = ono_keep_cielab = 0;

    /* dcraw's option variables are globals that survive between runs:
       set them directly instead of passing -h -w -a -b on the command line */
    half_size     = g_half;
    use_camera_wb = opts->wb == RAWDEV_WB_CAMERA;
    use_auto_wb   = opts->wb == RAWDEV_WB_AUTO;
    bright        = opts->brightness > 0 ? opts->brightness / 100.0f : 1.0f;

    argv[0] = "dcraw";
    argv[1] = name;
    argv[2] = NULL;
    dcraw_main(2, argv);
    ono_free_all();                       /* leftovers of a failed run */

    if (g_cancel)  return RAWDEV_CANCELLED;
    if (g_done)    return RAWDEV_OK;
    if (g_sinkerr) return RAWDEV_ERR_SINK;
    return is_raw ? RAWDEV_ERR_FAILED : RAWDEV_ERR_UNSUPPORTED;
}
