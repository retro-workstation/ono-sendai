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
 * DevPal.h - Ono-Sendai: floating develop palette with instant preview
 */
#ifndef DEVPAL_H
#define DEVPAL_H

#include <Windows.h>
#include <Events.h>

Boolean DevPal_IsWindow(WindowPtr w);
Boolean DevPal_IsShown(void);

/* View > Show Develop Palette / Hide Develop Palette */
void    DevPal_Toggle(void);

/* every round of the event loop, with the front picture or folder window */
void    DevPal_Sync(WindowPtr front);

void    DevPal_Draw(WindowPtr w);

/* a click in the palette; front: the picture it works on */
void    DevPal_Click(WindowPtr w, const EventRecord *ev, WindowPtr front);

#endif /* DEVPAL_H */
