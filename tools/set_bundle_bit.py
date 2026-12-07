#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Frank Meiners
#
# This file is part of Ono-Sendai, a Nikon NEF viewer for classic Mac OS.
# Ono-Sendai is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. It comes WITHOUT ANY WARRANTY; see the file COPYING for details.
"""Set the Finder 'hasBundle' flag (0x2000) and clear 'hasBeenInited' (0x0100)
so the Mac OS Finder reads BNDL/FREF (needed for drag & drop onto the app).
Patches both the macOS FinderInfo and SheepShaver/Basilisk II's own copy.
Works on macOS (via the xattr tool) and Linux (via os.getxattr)."""
import os, subprocess, sys

def get(path, name):
    if hasattr(os, "getxattr"):
        return os.getxattr(path, name)
    out = subprocess.run(["xattr", "-px", name, path], capture_output=True, text=True)
    if out.returncode != 0:
        raise OSError(out.stderr.strip())
    return bytes.fromhex(out.stdout.replace(" ", "").replace("\n", ""))

def put(path, name, value):
    if hasattr(os, "setxattr"):
        os.setxattr(path, name, value)
    else:
        subprocess.run(["xattr", "-wx", name, value.hex(), path], check=True)

def patch(path):
    for name in ("com.apple.FinderInfo", "org.BasiliskII.FinderInfo"):
        try:
            fi = bytearray(get(path, name))
        except OSError:
            if name != "com.apple.FinderInfo":
                continue                      # SheepShaver has not seen the file yet
            fi = bytearray(32)
        flags = (int.from_bytes(fi[8:10], "big") | 0x2000) & ~0x0100
        fi[8:10] = flags.to_bytes(2, "big")
        put(path, name, bytes(fi))
        print(f"{path}: {name} type={bytes(fi[0:4])} creator={bytes(fi[4:8])} flags={flags:04x}")

for p in sys.argv[1:]:
    if os.path.exists(p):
        patch(p)
