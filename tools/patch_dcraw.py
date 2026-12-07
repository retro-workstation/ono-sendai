#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Frank Meiners
#
# This file is part of Ono-Sendai, a Nikon NEF viewer for classic Mac OS.
# Ono-Sendai is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. It comes WITHOUT ANY WARRANTY; see the file COPYING for details.
"""Create third_party/dcraw/dcraw_onosendai.c from the pristine dcraw.c (9.28).

Patches (all marked "Ono-Sendai" in the output):
  1. colour matrix for the Nikon Z 50 (values from LibRaw's colordata.cpp)
  2. hooks so dcraw can run as a library inside Ono-Sendai:
       ono_fopen     - open the input through a callback instead of fopen()
       ono_write     - receive the finished picture instead of writing a file
       ono_progress  - called every 64 rows while the raw data is decoded
       ono_progress2 - called during interpolation (AHD tile rows, PPG passes)
       ono_progress3 - called every 64 rows of the colour conversion
       ono_strips    - full-size development in strips (see raw/rawdev.c)
       ono_capture   - copy of the sensor data for the develop palette preview
Usage: patch_dcraw.py [dcraw.c] [dcraw_onosendai.c]
"""
import os, sys

here = os.path.dirname(os.path.abspath(__file__))
src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, "../third_party/dcraw/dcraw.c")
dst = sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, "../third_party/dcraw/dcraw_onosendai.c")
s = open(src, encoding="latin-1").read()

def patch(old, new, count=1):
    global s
    if s.count(old) != count:
        sys.exit("patch_dcraw: expected %d x %r, found %d" % (count, old[:60], s.count(old)))
    s = s.replace(old, new)

# 1. Nikon Z 50 colour matrix, right after the D500 entry
d500 = '    { "Nikon D500", 0, 0,\n\t{ 8813,-3210,-1036,-4703,12868,2021,-1054,1940,6129 } },\n'
patch(d500, d500 +
      '    { "Nikon Z 50", 0, 0,\t/* Ono-Sendai: from LibRaw colordata.cpp */\n'
      '\t{ 11640,-4829,-1079,-5107,13006,2325,-972,1711,7380 } },\n')

# 2a. hook declarations
patch('void (*write_thumb)(), (*write_fun)();\n',
      'void (*write_thumb)(), (*write_fun)();\n'
      '/* Ono-Sendai hooks (NULL = stock dcraw behaviour) */\n'
      'FILE *(*ono_fopen)(const char *name);\n'
      'void (*ono_write)(void);\n'
      'void (*ono_progress)(int row, int rows);\n'
      'void (*ono_progress2)(int row, int rows);\n'
      'void (*ono_progress3)(int row, int rows);\n')

# 2b. progress while decoding Nikon raw data
patch('  for (min=row=0; row < height; row++) {\n',
      '  for (min=row=0; row < height; row++) {\n'
      '    if (ono_progress && !(row & 63)) (*ono_progress)(row, height);  /* Ono-Sendai */\n')

# 2b'. progress during AHD interpolation (full-size development), once per tile
patch('  for (top=2; top < height-5; top += TS-6)\n    for (left=2; left < width-5; left += TS-6) {\n',
      '  for (top=2; top < height-5; top += TS-6)\n    for (left=2; left < width-5; left += TS-6) {\n'
      '      if (ono_progress2)  /* Ono-Sendai */\n'
      '        (*ono_progress2)(top + (TS-6)*left/width, height);\n')

# 2c. input through the hook; close it on failure although it has no file number
patch('    if (!(ifp = fopen (ifname, "rb"))) {\n',
      '    if (!(ifp = ono_fopen ? (*ono_fopen)(ifname) : fopen (ifname, "rb"))) {  /* Ono-Sendai */\n')
patch('      if (fileno(ifp) > 2) fclose(ifp);\n',
      '      if (ono_fopen || fileno(ifp) > 2) fclose(ifp);  /* Ono-Sendai */\n')

# 2d. no output file, hand the picture to the hook
patch('      ofp = fopen (ofname, "wb");\n',
      '      ofp = ono_write ? stdout : fopen (ofname, "wb");  /* Ono-Sendai */\n')
patch('    (*write_fun)();\n    fclose(ifp);\n',
      '    if (ono_write) (*ono_write)(); else  /* Ono-Sendai */\n'
      '    (*write_fun)();\n    fclose(ifp);\n')

# 3. full-size development in strips (R4): rawdev.c takes over after the raw
#    data are loaded, so the 8-bytes-per-pixel picture never exists in one piece
patch('void (*ono_progress3)(int row, int rows);\n',
      'void (*ono_progress3)(int row, int rows);\n'
      'int (*ono_strips)(void);\t/* returns 1 when it delivered the picture */\n'
      'int ono_nocrop;\t\t/* crop_masked_pixels(): black level only */\n'
      'int ono_keep_cielab;\t/* cielab(0,0): tables are still valid */\n')
patch('  } else {\n    for (row=0; row < height; row++)\n      for (col=0; col < width; col++)\n'
      '\tBAYER2(row,col) = RAW(row+top_margin,col+left_margin);\n',
      '  } else if (!ono_nocrop) {  /* Ono-Sendai */\n    for (row=0; row < height; row++)\n      for (col=0; col < width; col++)\n'
      '\tBAYER2(row,col) = RAW(row+top_margin,col+left_margin);\n')
patch('  if (!rgb) {\n    for (i=0; i < 0x10000; i++) {\n      r = i / 65535.0;\n',
      '  if (!rgb) {\n    if (ono_keep_cielab) return;  /* Ono-Sendai */\n'
      '    for (i=0; i < 0x10000; i++) {\n      r = i / 65535.0;\n')
patch('    if (raw_image) {\n      image = (ushort (*)[4]) calloc (iheight, iwidth*sizeof *image);\n',
      '    if (raw_image && ono_strips && (*ono_strips)()) {  /* Ono-Sendai */\n'
      '      free (raw_image);\n      raw_image = 0;\n      fclose (ifp);\n      goto cleanup;\n    }\n'
      '    if (raw_image) {\n      image = (ushort (*)[4]) calloc (iheight, iwidth*sizeof *image);\n')

# 4. GPL: say that and when this file was changed
patch('#define DCRAW_VERSION "9.28"\n',
      '/* Ono-Sendai: this copy of dcraw.c was modified in November 2026 by\n'
      '   tools/patch_dcraw.py (every change is marked "Ono-Sendai") and is\n'
      '   distributed under the GNU GPL, version 2 or later: option (b) above. */\n\n'
      '#define DCRAW_VERSION "9.28"\n')

# 5. small preview for the develop palette (G2): rawdev.c copies the
#    sensor data here, after the black level and before white balance
patch('int ono_keep_cielab;\t/* cielab(0,0): tables are still valid */\n',
      'int ono_keep_cielab;\t/* cielab(0,0): tables are still valid */\n'
      'void (*ono_capture)(void);\t/* half size: sensor data before scale_colors() */\n')
patch('    if (user_sat > 0) maximum = user_sat;\n#ifdef COLORCHECK\n',
      '    if (user_sat > 0) maximum = user_sat;\n'
      '    if (ono_capture) (*ono_capture)();  /* Ono-Sendai */\n#ifdef COLORCHECK\n')

open(dst, "w", encoding="latin-1").write(s)
print("wrote", os.path.normpath(dst))
