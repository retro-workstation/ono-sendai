#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Frank Meiners
#
# This file is part of Ono-Sendai, a Nikon NEF viewer for classic Mac OS.
# Ono-Sendai is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. It comes WITHOUT ANY WARRANTY; see the file COPYING for details.
"""Pack the two download files for a release into release/:

  Ono-Sendai-<version>.bin       the application as MacBinary, with the
                                 Finder's hasBundle flag set (drag and drop)
  Ono-Sendai-<version>-src.zip   the complete source code (GPL)

Only the files listed below go into the source archive: no test pictures,
no build output, no logs, nothing from Apple.
Usage: make_release.py   (after build_ppc.command)
"""
import os, re, sys, zipfile

root = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
os.chdir(root)

FILES = ["COPYING", "README.md", "CMakeLists.txt", "Makefile",
         "build.command", "build_ppc.command", "setup_retro68.command",
         "fetch_dcraw.command", "make_release.command",
         "third_party/dcraw/dcraw.c", "third_party/dcraw/dcraw_onosendai.c",
         "third_party/dcraw/onosendai.patch"]
DIRS = ["core", "mac", "raw", "tools", "tests"]
SKIP = (".DS_Store", ".pyc", ".o", ".orig")

# the first definition counts; "1.0b1 (G2)" gives 1.0b1 (letters kept, so a beta is named as one)
m = re.search(r'kAppVersionString\s+"([0-9][0-9A-Za-z.]*)', open("mac/OnoSendai.h", encoding="latin-1").read())
if not m:
    sys.exit("make_release: version not found in mac/OnoSendai.h")
ver = m.group(1)
name = "Ono-Sendai-" + ver
os.makedirs("release", exist_ok=True)

def crc16(data):
    c = 0
    for x in data:
        c ^= x << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c

# 1. the applications: MacBinary header byte 73 holds the high Finder flags
def bundle_bin(src, dst):
    b = bytearray(open(src, "rb").read())
    if b[65:69] != b"APPL" or crc16(b[:124]) != (b[124] << 8 | b[125]):
        sys.exit("make_release: %s is not the MacBinary file expected" % src)
    b[73] |= 0x20                               # hasBundle
    c = crc16(b[:124])
    b[124], b[125] = c >> 8, c & 0xFF
    open(dst, "wb").write(b)
    print("%s   %d bytes" % (dst, len(b)))

# the experimental G4 (AltiVec) build is not released: it develops wrongly on a real G4
for src, dst in (("build-ppc/Ono-Sendai.bin", "release/%s.bin" % name),):
    if not os.path.exists(src):
        sys.exit("make_release: %s is missing, run build_ppc.command first" % src)
    bundle_bin(src, dst)

# 2. the source code
paths = list(FILES)
for d in DIRS:
    for base, dirs, files in os.walk(d):
        dirs[:] = sorted(x for x in dirs if x != "__pycache__")
        for f in sorted(files):
            if not f.endswith(SKIP) and not f.startswith("."):
                paths.append(os.path.join(base, f))
missing = [p for p in paths if not os.path.exists(p)]
if missing:
    sys.exit("make_release: missing " + ", ".join(missing))
zname = "release/%s-src.zip" % name
with zipfile.ZipFile(zname, "w", zipfile.ZIP_DEFLATED) as z:
    for p in paths:
        zi = zipfile.ZipInfo.from_file(p, name + "-src/" + p)
        zi.compress_type = zipfile.ZIP_DEFLATED
        zi.external_attr = (0o100755 if p.endswith(".command") else 0o100644) << 16
        z.writestr(zi, open(p, "rb").read())
print("%s   %d files, %d bytes" % (zname, len(paths), os.path.getsize(zname)))
