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
 * Browser.h - Ono-Sendai: folder window with thumbnails of all NEF files
 */
#ifndef BROWSER_H
#define BROWSER_H

#include <Files.h>
#include <Windows.h>
#include <Events.h>
#include <QDOffscreen.h>

/* call once at startup */
void    Browser_Init(void);

/* Open a browser window for a folder (or bring the existing one to the
   front). Shows an alert itself when the folder holds no NEF files. */
void    Browser_OpenFolder(short vRefNum, long dirID);

Boolean Browser_IsWindow(WindowPtr w);

/* the selected picture of a folder window: its file and, once loaded, its
   thumbnail (gw NULL until then). false if w is no folder window. */
Boolean Browser_GetSelection(WindowPtr w, FSSpec *spec, GWorldPtr *gw,
                             short *thumbW, short *thumbH);
void    Browser_Draw(WindowPtr w);
void    Browser_Close(WindowPtr w);
void    Browser_CloseAll(void);

void    Browser_Activate(WindowPtr w, Boolean active);
void    Browser_Click(WindowPtr w, const EventRecord *ev);
void    Browser_Grow(WindowPtr w, Point where);
void    Browser_ZoomBox(WindowPtr w, Point where, short part);
Boolean Browser_Key(WindowPtr w, unsigned char key);    /* true if handled */

/* Thumbnails are loaded one at a time between events. HasWork: some are
   still missing (the event loop should not sleep). Idle: load the next one. */
Boolean Browser_HasWork(void);
void    Browser_Idle(void);

#endif /* BROWSER_H */
