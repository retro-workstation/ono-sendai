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
 * RawMem.c - Ono-Sendai: memory for the RAW developer (see raw/rawmem.h)
 *
 * dcraw needs blocks of 40 MB and more. They come from temporary memory
 * (the free RAM outside the application partition); small blocks come
 * from the application heap. Every block is tracked so that a cancelled
 * or failed development can be cleaned up with ono_free_all().
 */
#include <string.h>
#include <MacTypes.h>
#include <Memory.h>

#include "rawmem.h"

#define kTempThreshold 65536UL

typedef struct Blk {
    struct Blk   *prev, *next;
    Handle        h;            /* temporary-memory handle, NULL = NewPtr */
    unsigned long size;
} Blk;                          /* 16 bytes: keeps the payload aligned */

static Blk *gHead = NULL;

void *ono_malloc(size_t size)
{
    Blk   *b = NULL;
    Handle h = NULL;
    OSErr  err;

    if (size >= kTempThreshold) {
        h = TempNewHandle((Size)(size + sizeof(Blk)), &err);
        if (h != NULL) {
            HLock(h);
            b = (Blk *)*h;
        }
    }
    if (b == NULL) {
        b = (Blk *)NewPtr((Size)(size + sizeof(Blk)));
        if (b == NULL) return NULL;
        h = NULL;
    }
    b->h = h;
    b->size = (unsigned long)size;
    b->prev = NULL;
    b->next = gHead;
    if (gHead != NULL) gHead->prev = b;
    gHead = b;
    return b + 1;
}

void *ono_calloc(size_t count, size_t size)
{
    void *p;

    if (size != 0 && count > (size_t)-1 / size) return NULL;
    p = ono_malloc(count * size);
    if (p != NULL) memset(p, 0, count * size);
    return p;
}

void ono_free(void *p)
{
    Blk *b;

    if (p == NULL) return;
    b = (Blk *)p - 1;
    if (b->prev != NULL) b->prev->next = b->next; else gHead = b->next;
    if (b->next != NULL) b->next->prev = b->prev;
    if (b->h != NULL) {
        Handle h = b->h;
        HUnlock(h);
        DisposeHandle(h);
    } else {
        DisposePtr((Ptr)b);
    }
}

void *ono_realloc(void *p, size_t size)
{
    void         *q;
    unsigned long old;

    if (p == NULL) return ono_malloc(size);
    old = ((Blk *)p - 1)->size;
    q = ono_malloc(size);
    if (q == NULL) return NULL;
    memcpy(q, p, old < size ? old : size);
    ono_free(p);
    return q;
}

void ono_free_all(void)
{
    while (gHead != NULL) ono_free(gHead + 1);
}

/* ---- C library functions dcraw references but never calls here -------- */
/* (Retro68's newlib has no getcwd/utime; they are only used by dcraw's
   command-line options for timestamps and bad-pixel files.)              */

#include <unistd.h>
#include <utime.h>

char *getcwd(char *buf, size_t size)
{
    (void)buf; (void)size;
    return NULL;
}

int utime(const char *path, const struct utimbuf *times)
{
    (void)path; (void)times;
    return -1;
}
