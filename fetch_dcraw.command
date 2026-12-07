#!/bin/zsh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Frank Meiners
#
# This file is part of Ono-Sendai, a Nikon NEF viewer for classic Mac OS.
# Ono-Sendai is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. It comes WITHOUT ANY WARRANTY; see the file COPYING for details.
# Ono-Sendai R1: dcraw 9.28 (Dave Coffin) und LibRaws Farbtabelle nach third_party laden.
# Protokoll: fetch_dcraw.log. dechifro.org hat ein ungueltiges TLS-Zertifikat -> Debian-Quellpaket.
cd "$(dirname "$0")"
exec > >(tee fetch_dcraw.log) 2>&1
mkdir -p third_party/dcraw third_party/libraw
echo "== Laden $(date '+%d.%m.%Y %H:%M')"
if [ ! -s third_party/dcraw/dcraw.c ]; then
  cd third_party/dcraw
  URL=https://deb.debian.org/debian/pool/main/d/dcraw/dcraw_9.28.orig.tar.gz
  MD5=7cc879c2a152d0727ff4d440e35a5f96
  curl -fsSL -o dcraw_9.28.orig.tar.gz "$URL" || { echo "== FEHLER: Download"; exit 1; }
  [ "$(md5 -q dcraw_9.28.orig.tar.gz)" = "$MD5" ] || { echo "== FEHLER: Pruefsumme"; exit 1; }
  tar xzf dcraw_9.28.orig.tar.gz
  F=$(find . -name dcraw.c | grep -v '^./dcraw.c$' | head -1); [ -n "$F" ] && cp "$F" ./dcraw.c
  cd ../..
fi
grep -m1 'DCRAW_VERSION "' third_party/dcraw/dcraw.c
# LibRaw-Farbmatrizen (nur als Datenquelle fuer neuere Kameras wie die Z 50)
curl -fsSL -o third_party/libraw/colordata.cpp \
  https://raw.githubusercontent.com/LibRaw/LibRaw/master/src/tables/colordata.cpp \
  && grep -n '"Z 50"' third_party/libraw/colordata.cpp
echo "== OK"
