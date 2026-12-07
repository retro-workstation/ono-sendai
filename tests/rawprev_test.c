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
/* Host test for the develop palette preview: develops a NEF at half size
   (keeping the preview copy), writes that picture and the preview rendered
   with the same settings, so they can be compared.
   usage: rawprev_test [-d|-a] [-b pct] [-k 0..2] in.NEF half.ppm prev.ppm */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rawdev.h"

static int rd(void *ctx, ns_u32 off, void *buf, ns_u32 len)
{
    FILE *f = (FILE *)ctx;
    if (fseek(f, (long)off, SEEK_SET)) return -1;
    return fread(buf, 1, len, f) == len ? 0 : -1;
}
typedef struct { FILE *out; int w; } Out;
static int begin(void *c, int w, int h) { Out *o = c; o->w = w; fprintf(o->out, "P6\n%d %d\n255\n", w, h); return 0; }
static int row(void *c, int y, const unsigned char *rgb) { Out *o = c; (void)y; return fwrite(rgb, 3, o->w, o->out) != (size_t)o->w; }

int main(int argc, char **argv)
{
    int a = 1, rc, w, h;
    rawdev_opts opts;
    ns_source src;
    rawdev_sink sink;
    rawdev_preview *p;
    unsigned char *rgb;
    Out o;
    FILE *in, *pf;

    rawdev_default_opts(&opts);
    for (; a < argc && argv[a][0] == '-'; a++) {
        if (!strcmp(argv[a], "-d")) opts.wb = RAWDEV_WB_DAYLIGHT;
        else if (!strcmp(argv[a], "-a")) opts.wb = RAWDEV_WB_AUTO;
        else if (!strcmp(argv[a], "-b") && a + 1 < argc) opts.brightness = atoi(argv[++a]);
        else if (!strcmp(argv[a], "-k") && a + 1 < argc) opts.contrast = atoi(argv[++a]);
    }
    if (argc < a + 3) { fprintf(stderr, "usage: rawprev_test [-d|-a] [-b pct] [-k n] in.NEF half.ppm prev.ppm\n"); return 1; }
    in = fopen(argv[a], "rb");
    if (!in) { perror(argv[a]); return 2; }
    fseek(in, 0, SEEK_END);
    src.ctx = in; src.size = (ns_u32)ftell(in); src.read = rd;
    o.out = fopen(argv[a + 1], "wb");
    sink.ctx = &o; sink.begin = begin; sink.row = row; sink.progress = NULL;
    rawdev_want_preview(256);
    rc = rawdev_develop(&src, argv[a], &opts, &sink);
    fclose(o.out);
    fclose(in);
    p = rawdev_take_preview();
    if (rc != RAWDEV_OK || p == NULL) { fprintf(stderr, "rc=%d preview=%p\n", rc, (void *)p); return 3; }
    rawdev_preview_size(p, &w, &h);
    rgb = (unsigned char *)malloc((size_t)w * h * 3);
    if (rawdev_render_preview(p, &opts, rgb) != RAWDEV_OK) return 4;
    pf = fopen(argv[a + 2], "wb");
    fprintf(pf, "P6\n%d %d\n255\n", w, h);
    fwrite(rgb, 3, (size_t)w * h, pf);
    fclose(pf);
    printf("preview %dx%d\n", w, h);
    free(rgb);
    rawdev_free_preview(p);
    return 0;
}
