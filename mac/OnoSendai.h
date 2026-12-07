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
 * OnoSendai.h - Ono-Sendai NEF viewer for classic Mac OS
 * Shared declarations of the application shell.
 *
 * Source files must stay pure ASCII: classic Mac OS uses MacRoman, so
 * special characters in strings are written as octal MacRoman escapes:
 *   \200 A-umlaut  \205 O-umlaut  \206 U-umlaut
 *   \212 a-umlaut  \232 o-umlaut  \237 u-umlaut  \247 sharp s
 *   \311 ellipsis  \241 degree    \251 copyright
 */
#ifndef ONOSENDAI_H
#define ONOSENDAI_H

#include <MacTypes.h>

#define kAppVersionString "1.0b1 (G2)"
#ifdef ONO_G4
#define kAppEdition " for G4"           /* built with -mcpu=7400, see CMakeLists.txt */
#else
#define kAppEdition ""
#endif

/* C string -> Pascal string (truncated to 255 chars) */
void CToPStr(const char *src, Str255 dst);

/* Note alert with two lines of text (C strings, MacRoman) */
void ShowMessage(const char *message, const char *explanation);

/* true if Navigation Services can be used (Mac OS 8.5+, PPC) */
Boolean AppHasNavServices(void);

/* true if the Window Manager keeps floating windows (the palettes) in front:
   Mac OS 8.6 and later */
Boolean AppHasFloatingWindows(void);

#endif /* ONOSENDAI_H */
