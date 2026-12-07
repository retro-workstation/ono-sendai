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
 * rawmem.h - Ono-Sendai: memory for the RAW developer
 *
 * dcraw needs blocks of 40 MB and more; on the Mac they come from
 * temporary memory (mac/RawMem.c), on other systems from malloc
 * (tests/rawmem_host.c). ono_free_all() releases whatever a cancelled or
 * failed run left behind.
 */
#ifndef RAWMEM_H
#define RAWMEM_H

#include <stddef.h>

void *ono_malloc(size_t size);
void *ono_calloc(size_t count, size_t size);
void *ono_realloc(void *p, size_t size);
void  ono_free(void *p);
void  ono_free_all(void);

#endif /* RAWMEM_H */
