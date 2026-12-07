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
/* Host test for raw/rawdev.c: develop a NEF and write a PPM, to compare
   with the output of the stock dcraw (make raw-check).
   usage: rawdev_test [-f] [-d|-a] [-b percent] [-k 0..2] in.NEF out.ppm [cancel-at-percent]
   -f full size (-x: white level from the full-size picture, as stock dcraw), -d daylight / -a auto white balance, -b brightness, -k contrast */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rawdev.h"

extern size_t ono_peak, ono_live;
extern int rawdev_exact_white;
static int cancel_at = -1;

static int rd(void *ctx, ns_u32 off, void *buf, ns_u32 len)
{
    FILE *f = (FILE *)ctx;
    if (fseek(f, (long)off, SEEK_SET)) return -1;
    return fread(buf, 1, len, f) == len ? 0 : -1;
}
typedef struct { FILE *out; int w; } Out;
static int begin(void *c, int w, int h) { Out *o = c; o->w = w; fprintf(o->out, "P6\n%d %d\n255\n", w, h); return 0; }
static int row(void *c, int y, const unsigned char *rgb) { Out *o = c; (void)y; return fwrite(rgb, 3, o->w, o->out) != (size_t)o->w; }
static int progress(void *c, int p) { (void)c; return cancel_at >= 0 && p >= cancel_at; }

int main(int argc, char **argv)
{
    int a = 1, rc;
    rawdev_opts opts;
    ns_source src;
    rawdev_sink sink;
    Out o;
    FILE *in;

    rawdev_default_opts(&opts);
    for (; a < argc && argv[a][0] == '-'; a++) {
        if (!strcmp(argv[a], "-f")) opts.half_size = 0;
        else if (!strcmp(argv[a], "-x")) rawdev_exact_white = 1;
        else if (!strcmp(argv[a], "-d")) opts.wb = RAWDEV_WB_DAYLIGHT;
        else if (!strcmp(argv[a], "-a")) opts.wb = RAWDEV_WB_AUTO;
        else if (!strcmp(argv[a], "-b") && a + 1 < argc) opts.brightness = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-k") && a + 1 < argc) opts.contrast = atoi(argv[++a]);
    }
    if (argc < a + 2) { fprintf(stderr, "usage: rawdev_test [-f] [-d|-a] [-b pct] [-k 0..2] in.NEF out.ppm [cancel%%]\n"); return 1; }
    if (argc > a + 2) cancel_at = atoi(argv[a + 2]);
    in = fopen(argv[a], "rb");
    if (!in) { perror(argv[a]); return 2; }
    fseek(in, 0, SEEK_END);
    src.ctx = in; src.size = (ns_u32)ftell(in); src.read = rd;
    o.out = fopen(argv[a + 1], "wb");
    sink.ctx = &o; sink.begin = begin; sink.row = row; sink.progress = progress;
    rc = rawdev_develop(&src, argv[a], &opts, &sink);
    fclose(o.out);
    fclose(in);
    printf("rc=%d peak=%.1f MB live=%lu\n", rc, ono_peak / 1048576.0, (unsigned long)ono_live);
    return rc;
}
