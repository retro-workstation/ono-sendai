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
/* rawmem for the host test (tests/rawdev_test.c): plain malloc with the
   same bookkeeping as mac/RawMem.c. */
#include <stdlib.h>
#include <string.h>
#include "rawmem.h"

typedef struct Blk { struct Blk *prev, *next; size_t size; size_t pad; } Blk;
static Blk *gHead;
size_t ono_peak, ono_live;

void *ono_malloc(size_t size)
{
    Blk *b = (Blk *)malloc(size + sizeof(Blk));
    if (!b) return NULL;
    b->size = size; b->prev = NULL; b->next = gHead;
    if (gHead) gHead->prev = b;
    gHead = b;
    ono_live += size;
    if (ono_live > ono_peak) ono_peak = ono_live;
    return b + 1;
}
void *ono_calloc(size_t count, size_t size)
{
    void *p;
    if (size && count > (size_t)-1 / size) return NULL;
    p = ono_malloc(count * size);
    if (p) memset(p, 0, count * size);
    return p;
}
void ono_free(void *p)
{
    Blk *b;
    if (!p) return;
    b = (Blk *)p - 1;
    if (b->prev) b->prev->next = b->next; else gHead = b->next;
    if (b->next) b->next->prev = b->prev;
    ono_live -= b->size;
    free(b);
}
void *ono_realloc(void *p, size_t size)
{
    void *q;
    size_t old;
    if (!p) return ono_malloc(size);
    old = ((Blk *)p - 1)->size;
    q = ono_malloc(size);
    if (!q) return NULL;
    memcpy(q, p, old < size ? old : size);
    ono_free(p);
    return q;
}
void ono_free_all(void)
{
    while (gHead) ono_free(gHead + 1);
}
