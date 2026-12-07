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
/* Ono-Sendai: stand-in for <netinet/in.h>, which dcraw includes for the
   byte-order helpers. Classic Mac OS (68k, PowerPC) is big-endian. */
#ifndef ONO_COMPAT_NETINET_IN_H
#define ONO_COMPAT_NETINET_IN_H
#ifndef htons
#define htons(x) ((unsigned short)(x))
#define ntohs(x) ((unsigned short)(x))
#define htonl(x) ((unsigned long)(x))
#define ntohl(x) ((unsigned long)(x))
#endif
#endif
