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
 * ns_types.h - Ono-Sendai portable core
 *
 * Fixed-width integer types and the byte-source abstraction.
 * Plain C89: no <stdint.h> on classic Mac compilers (CodeWarrior,
 * MPW MrC, THINK C), so the types are defined by hand there.
 */
#ifndef NS_TYPES_H
#define NS_TYPES_H

#if defined(__MWERKS__) || defined(__MRC__) || defined(__SC__) || defined(THINK_C)
/* Classic Mac OS compilers: long is 32 bit on 68k and PowerPC. */
typedef unsigned char  ns_u8;
typedef unsigned short ns_u16;
typedef unsigned long  ns_u32;
typedef long           ns_s32;
#else
#include <stdint.h>
typedef uint8_t  ns_u8;
typedef uint16_t ns_u16;
typedef uint32_t ns_u32;
typedef int32_t  ns_s32;
#endif

/* Result codes shared by all core modules. */
enum {
    NS_OK = 0,
    NS_ERR_IO,          /* read failed or out of range         */
    NS_ERR_NOT_TIFF,    /* no II/MM header with magic 42       */
    NS_ERR_CORRUPT,     /* structure points outside the file   */
    NS_ERR_NO_PREVIEW,  /* no embedded JPEG found              */
    NS_ERR_WRITE        /* output callback reported an error   */
};

/*
 * Byte source: the core never touches files directly.
 * The command-line tool implements this with stdio,
 * the Mac OS 9 app with FSRead/SetFPos.
 */
typedef struct ns_source {
    void   *ctx;
    ns_u32  size;   /* total size in bytes */
    /* Read exactly len bytes at offset. Return 0 on success. */
    int   (*read)(void *ctx, ns_u32 offset, void *buf, ns_u32 len);
} ns_source;

/* Bounds-checked read through a source. Returns NS_OK or NS_ERR_IO. */
int ns_src_read(const ns_source *src, ns_u32 offset, void *buf, ns_u32 len);

const char *ns_strerror(int code);

#endif /* NS_TYPES_H */
