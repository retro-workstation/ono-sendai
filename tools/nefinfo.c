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
 * nefinfo.c - Ono-Sendai milestone 1 test tool
 *
 * Usage:
 *   nefinfo FILE.NEF                 show shooting data and all previews
 *   nefinfo -x OUT.jpg FILE.NEF      extract the largest preview
 *   nefinfo -s OUT.jpg FILE.NEF      extract the smallest preview (>= 320 px wide)
 *   nefinfo -a PREFIX FILE.NEF       extract every preview as PREFIX_N.jpg
 *
 * Exit codes: 0 ok, 1 usage, 2 cannot open, 3 parse error, 4 no preview, 5 write error
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nef.h"

/* ---- stdio implementation of the byte source ---------------------- */

static int file_read(void *ctx, ns_u32 offset, void *buf, ns_u32 len)
{
    FILE *fp = (FILE *)ctx;
    if (fseek(fp, (long)offset, SEEK_SET) != 0) return -1;
    return fread(buf, 1, len, fp) == len ? 0 : -1;
}

static int file_write(void *ctx, const void *buf, ns_u32 len)
{
    return fwrite(buf, 1, len, (FILE *)ctx) == len ? 0 : -1;
}

static int open_source(const char *path, ns_source *src, FILE **fp_out)
{
    FILE *fp = fopen(path, "rb");
    long  size;

    if (fp == NULL) return -1;
    if (fseek(fp, 0, SEEK_END) != 0 || (size = ftell(fp)) < 0) { fclose(fp); return -1; }
    src->ctx = fp;
    src->size = (ns_u32)size;
    src->read = file_read;
    *fp_out = fp;
    return 0;
}

/* ---- output -------------------------------------------------------- */

static void print_rat(const char *label, ns_u32 n, ns_u32 d, const char *unit)
{
    if (d == 0) return;
    if (n % d == 0) printf("  %-12s %lu%s\n", label, (unsigned long)(n / d), unit);
    else            printf("  %-12s %.1f%s\n", label, (double)n / (double)d, unit);
}

static void print_info(const char *path, const nef_info *info)
{
    int i;
    const nef_preview *big = nef_pick_largest(info);
    const nef_preview *small = nef_pick_smallest(info, 320);

    printf("%s\n", path);
    if (info->make[0])     printf("  %-12s %s\n", "Make", info->make);
    if (info->model[0])    printf("  %-12s %s\n", "Model", info->model);
    if (info->lens[0])     printf("  %-12s %s\n", "Lens", info->lens);
    if (info->datetime[0]) printf("  %-12s %s\n", "Date", info->datetime);
    print_rat("Focal", info->focal_num, info->focal_den, " mm");
    if (info->fnumber_den) {
        printf("  %-12s f/%.1f\n", "Aperture",
               (double)info->fnumber_num / (double)info->fnumber_den);
    }
    if (info->exposure_den && info->exposure_num) {
        if (info->exposure_num < info->exposure_den)
            printf("  %-12s 1/%.0f s\n", "Exposure",
                   (double)info->exposure_den / (double)info->exposure_num);
        else
            printf("  %-12s %.1f s\n", "Exposure",
                   (double)info->exposure_num / (double)info->exposure_den);
    }
    if (info->iso)         printf("  %-12s %lu\n", "ISO", (unsigned long)info->iso);
    if (info->orientation) printf("  %-12s %u\n", "Orientation", (unsigned)info->orientation);
    if (info->focal35)     printf("  %-12s %u mm\n", "Focal 35mm", (unsigned)info->focal35);
    if (info->has_exposure_program)
        printf("  %-12s %u\n", "Program", (unsigned)info->exposure_program);
    if (info->has_bias)
        printf("  %-12s %ld/%lu\n", "Exp. bias", (long)(ns_s32)info->bias_num,
               (unsigned long)info->bias_den);
    if (info->has_metering) printf("  %-12s %u\n", "Metering", (unsigned)info->metering);
    if (info->has_flash)    printf("  %-12s %u\n", "Flash", (unsigned)info->flash);
    if (info->has_white_balance)
        printf("  %-12s %u\n", "WB mode", (unsigned)info->white_balance);
    if (info->nikon_wb[0])      printf("  %-12s %s\n", "Nikon WB", info->nikon_wb);
    if (info->nikon_focus[0])   printf("  %-12s %s\n", "Focus mode", info->nikon_focus);
    if (info->nikon_quality[0]) printf("  %-12s %s\n", "Quality", info->nikon_quality);
    if (info->raw_width)
        printf("  %-12s %lux%lu, %u bit, compression %u\n", "Raw data",
               (unsigned long)info->raw_width, (unsigned long)info->raw_height,
               (unsigned)info->raw_bits, (unsigned)info->raw_compression);

    printf("  Previews (%d):\n", info->npreviews);
    for (i = 0; i < info->npreviews; i++) {
        const nef_preview *pv = &info->previews[i];
        printf("    [%d] %-18s %5ux%-5u %9lu bytes @ %lu%s%s\n", i, pv->where,
               (unsigned)pv->width, (unsigned)pv->height,
               (unsigned long)pv->length, (unsigned long)pv->offset,
               pv == big ? "  <largest>" : "",
               (pv == small && small != big) ? "  <smallest>" : "");
    }
}

static int extract(const ns_source *src, const nef_preview *pv, const char *out)
{
    FILE *fp;
    int err;

    if (pv == NULL) { fprintf(stderr, "nefinfo: no preview to extract\n"); return 4; }
    fp = fopen(out, "wb");
    if (fp == NULL) { fprintf(stderr, "nefinfo: cannot create %s\n", out); return 5; }
    err = nef_copy_preview(src, pv, file_write, fp);
    if (fclose(fp) != 0 && err == NS_OK) err = NS_ERR_WRITE;
    if (err != NS_OK) {
        fprintf(stderr, "nefinfo: %s: %s\n", out, ns_strerror(err));
        return err == NS_ERR_WRITE ? 5 : 3;
    }
    printf("  wrote %s (%ux%u, %lu bytes)\n", out, (unsigned)pv->width,
           (unsigned)pv->height, (unsigned long)pv->length);
    return 0;
}

static void usage(void)
{
    fprintf(stderr,
        "usage: nefinfo [-x OUT.jpg | -s OUT.jpg | -a PREFIX] FILE.NEF\n"
        "  -x  extract the largest JPEG preview\n"
        "  -s  extract the smallest preview at least 320 px wide\n"
        "  -a  extract all previews as PREFIX_N.jpg\n");
}

int main(int argc, char **argv)
{
    const char *mode = NULL, *out = NULL, *path;
    ns_source src;
    nef_info  info;
    FILE *fp;
    int err, rc = 0, i;

    if (argc == 4 && (strcmp(argv[1], "-x") == 0 || strcmp(argv[1], "-s") == 0 ||
                      strcmp(argv[1], "-a") == 0)) {
        mode = argv[1]; out = argv[2]; path = argv[3];
    } else if (argc == 2 && argv[1][0] != '-') {
        path = argv[1];
    } else {
        usage();
        return 1;
    }

    if (open_source(path, &src, &fp) != 0) {
        fprintf(stderr, "nefinfo: cannot open %s\n", path);
        return 2;
    }
    err = nef_parse(&src, &info);
    if (err != NS_OK) {
        fprintf(stderr, "nefinfo: %s: %s\n", path, ns_strerror(err));
        fclose(fp);
        return 3;
    }
    print_info(path, &info);

    if (mode && strcmp(mode, "-x") == 0) {
        rc = extract(&src, nef_pick_largest(&info), out);
    } else if (mode && strcmp(mode, "-s") == 0) {
        rc = extract(&src, nef_pick_smallest(&info, 320), out);
    } else if (mode && strcmp(mode, "-a") == 0) {
        char name[1024];
        if (info.npreviews == 0) rc = extract(&src, NULL, out);
        for (i = 0; i < info.npreviews && rc == 0; i++) {
            if (strlen(out) > sizeof name - 16) { fprintf(stderr, "nefinfo: prefix too long\n"); rc = 1; break; }
            sprintf(name, "%s_%d.jpg", out, i);
            rc = extract(&src, &info.previews[i], name);
        }
    }
    fclose(fp);
    return rc;
}
