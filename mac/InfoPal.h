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
 * InfoPal.h - Ono-Sendai: floating info palette (shooting data + histogram)
 *
 * Uses the Mac OS 8.5 Window Manager (CreateNewWindow, floating window
 * class), so the palette stays above the picture windows by itself.
 */
#ifndef INFOPAL_H
#define INFOPAL_H

#include <Windows.h>

Boolean InfoPal_IsWindow(WindowPtr w);
Boolean InfoPal_IsShown(void);

/* View > Show Info / Hide Info */
void    InfoPal_Toggle(void);

/* call in every round of the event loop with the front picture or folder
   window; recomputes only when what that window shows has changed */
void    InfoPal_Sync(WindowPtr front);

void    InfoPal_Draw(WindowPtr w);

#endif /* INFOPAL_H */
