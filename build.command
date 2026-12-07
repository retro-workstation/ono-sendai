#!/bin/zsh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Frank Meiners
#
# This file is part of Ono-Sendai, a Nikon NEF viewer for classic Mac OS.
# Ono-Sendai is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. It comes WITHOUT ANY WARRANTY; see the file COPYING for details.
# Ono-Sendai: baut nefinfo nativ auf dem Mac und prüft alle Test-NEFs.
# Doppelklick im Finder genügt. Ergebnis zusätzlich in build.log.
cd "$(dirname "$0")"
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"   # Homebrew (exiftool)
exec > >(tee build.log) 2>&1
echo "== Ono-Sendai Build $(date '+%d.%m.%Y %H:%M') auf $(uname -sm)"
if ! xcode-select -p >/dev/null 2>&1; then
  echo "FEHLER: Xcode Command Line Tools fehlen. Installieren mit: xcode-select --install"
  exit 1
fi
make clean >/dev/null && make || { echo "FEHLER: Build fehlgeschlagen"; exit 1; }
file nefinfo
echo
n=0; bad=0
for f in testdaten/*.NEF(N); do
  n=$((n+1))
  ./nefinfo -x /tmp/ono_big.jpg "$f" >/dev/null || { echo "FEHLER: $f"; bad=$((bad+1)); continue; }
  if command -v exiftool >/dev/null; then
    exiftool -b -JpgFromRaw "$f" > /tmp/ono_ref.jpg
    if cmp -s /tmp/ono_ref.jpg /tmp/ono_big.jpg; then echo "bytegleich  $f"
    else echo "ABWEICHUNG  $f"; bad=$((bad+1)); fi
  else
    echo "ok          $f"
  fi
done
echo
command -v exiftool >/dev/null || echo "Hinweis: exiftool fehlt (brew install exiftool), daher kein Byte-Abgleich."
echo "== $n Dateien, $bad Fehler"
