#!/bin/zsh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Frank Meiners
#
# This file is part of Ono-Sendai, a Nikon NEF viewer for classic Mac OS.
# Ono-Sendai is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. It comes WITHOUT ANY WARRANTY; see the file COPYING for details.
# Ono-Sendai: Retro68 (GCC fuer klassische Macs, 68k + PowerPC) auf dem M4 einrichten.
# Einmalig per Doppelklick starten. Dauer: grob 45-90 Minuten. Protokoll: setup_retro68.log
#   1. Homebrew-Pakete   2. Retro68 holen   3. Toolchain bauen (Multiversal Interfaces)
#   4. Apple Universal Interfaces aus MPW-GM.img.bin entpacken (braucht ConvertDiskImage aus 3.)
#   5. Retro68-Teile mit --universal neu bauen (ohne GCC neu zu bauen)
cd "$(dirname "$0")"
LOG="$PWD/setup_retro68.log"
exec > >(tee "$LOG") 2>&1
set -e

BASE="$HOME/Documents/retro"
SRC="$BASE/Retro68"
BUILD="$BASE/Retro68-build"
MPW="$BASE/MPW-GM.img.bin"
echo "== Retro68-Setup $(date '+%d.%m.%Y %H:%M')"

# 1. Homebrew-Pakete (coreutils liefert nproc, hfsutils hmount/hcopy)
command -v brew >/dev/null || { echo "FEHLER: Homebrew fehlt (https://brew.sh)"; exit 1; }
brew install cmake ninja gmp mpfr libmpc boost bison texinfo hfsutils coreutils
export PATH="$(brew --prefix coreutils)/libexec/gnubin:$(brew --prefix bison)/bin:$(brew --prefix texinfo)/bin:$PATH"

# 2. Quellen
if [ -d "$SRC/.git" ]; then
  git -C "$SRC" pull --ff-only
  git -C "$SRC" submodule update --init --recursive
else
  git clone --recursive https://github.com/autc04/Retro68.git "$SRC"
fi

mkdir -p "$BUILD"
cd "$BUILD"

# 3. Toolchain bauen (das lange Stueck), falls noch nicht vorhanden
if [ ! -x "$BUILD/toolchain/bin/ConvertDiskImage" ]; then
  echo "== Schritt 3: Toolchain bauen $(date '+%H:%M')"
  "$SRC/build-toolchain.bash" --no-carbon
fi
export PATH="$BUILD/toolchain/bin:$PATH"

# 4. Universal Interfaces aus MPW-GM entpacken
if [ -f "$MPW" ]; then
  echo "== Schritt 4: Universal Interfaces entpacken $(date '+%H:%M')"
  TMP="$BASE/mpw-extract"
  mkdir -p "$TMP"
  cp -p "$MPW" "$TMP/MPW-GM.img.bin"
  # hfsutils legt ~/.hcwd an; auf diesem Mac nicht erlaubt -> eigenes HOME nur fuer diesen Schritt
  # Kopie des Retro68-Skripts, die Dateien mit Sonderzeichen im Namen (z. B. "QuickDraw(TM) GX Enabler")
  # ueberspringt statt abzubrechen; diese Dateien braucht der Compiler nicht.
  sed -e 's/^\( *\)hcopy \(.*\)$/\1hcopy \2 || echo "uebersprungen: $HFSFULLPATH"/' \
      "$SRC/install-universal-interfaces.sh" > "$TMP/install-ui.sh"
  ( cd "$TMP" && HOME="$TMP" bash "$TMP/install-ui.sh" "$TMP" "MPW-GM.img.bin" ) > "$TMP/extract.log" 2>&1 \
    || { tail -20 "$TMP/extract.log"; echo "FEHLER beim Entpacken"; exit 1; }
  tail -3 "$TMP/extract.log"
  HOME="$TMP" humount 2>/dev/null || true
  mkdir -p "$SRC/InterfacesAndLibraries/MPW-GM"
  ditto "$TMP/InterfacesAndLibraries" "$SRC/InterfacesAndLibraries/MPW-GM"

  # 5. Retro68 mit Universal Interfaces neu konfigurieren (GCC bleibt)
  echo "== Schritt 5: Neu bauen mit --universal $(date '+%H:%M')"
  # macOS-Dateisystem unterscheidet Gross/Klein nicht: Retro68 loescht beim Einrichten
  # "Strings.h" und trifft damit auch newlibs "strings.h". Vor jedem Lauf wiederherstellen.
  for d in "$BUILD/toolchain/m68k-apple-macos/include" "$BUILD/toolchain/powerpc-apple-macos/include"; do
    if [ -f "$d/bsdstrings.h" ] && [ ! -f "$d/strings.h" ]; then cp "$d/bsdstrings.h" "$d/strings.h"; fi
  done
  "$SRC/build-toolchain.bash" --no-carbon --universal --skip-thirdparty
else
  echo "Hinweis: $MPW fehlt, Toolchain nutzt die Multiversal Interfaces."
fi

echo
echo "== Fertig: $(date '+%H:%M'). Toolchain: $BUILD/toolchain"
ls "$BUILD/toolchain/bin" | grep -E 'powerpc|m68k' | head
