#!/bin/zsh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Frank Meiners
#
# This file is part of Ono-Sendai, a Nikon NEF viewer for classic Mac OS.
# Ono-Sendai is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. It comes WITHOUT ANY WARRANTY; see the file COPYING for details.
# Ono-Sendai: PowerPC-Programm fuer Mac OS 9 mit Retro68 bauen. Protokoll: build_ppc.log
cd "$(dirname "$0")"
exec > >(tee build_ppc.log) 2>&1
TC="$HOME/Documents/retro/Retro68-build/toolchain"
export PATH="$TC/bin:/opt/homebrew/bin:$PATH"
echo "== Ono-Sendai PPC-Build $(date '+%d.%m.%Y %H:%M')"
# Gebaut wird nur die Standard-Fassung. "./build_ppc.command g4" baut zusaetzlich die
# experimentelle G4-Fassung (AltiVec): Sie entwickelt auf dem echten G4 fehlerhaft
# (Streifen, Farbstich) und ist langsamer - Stand 07.12.2026, nicht weitergeben.
VARIANTS=(std); [[ "$1" == g4 ]] && VARIANTS+=(g4)
for v in $VARIANTS; do
    if [[ $v == g4 ]]; then B=build-ppc-g4; A=Ono-Sendai-G4; G4=ON; else B=build-ppc; A=Ono-Sendai; G4=OFF; fi
    echo "== $A"
    cmake -S . -B $B -DCMAKE_TOOLCHAIN_FILE="$TC/powerpc-apple-macos/cmake/retroppc.toolchain.cmake" \
          -DCMAKE_BUILD_TYPE=Release -DONO_G4=$G4 -DONO_G4_NOVEC_RAW=${NOVEC_RAW:-OFF} >/dev/null || { echo "FEHLER: cmake-Konfiguration"; exit 1; }
    cmake --build $B || { echo "== FEHLER: Build fehlgeschlagen ($A)"; exit 1; }
    mkdir -p os9
    cp $B/$A.bin os9/ 2>/dev/null
    cp $B/$A.dsk os9/ 2>/dev/null
    cp -p $B/$A.APPL os9/$A 2>/dev/null   # mit Resource Fork, fuer den SheepShaver-Ordner
    python3 tools/set_bundle_bit.py $B/$A.APPL os9/$A
done
echo
ls -l build-ppc/Ono-Sendai.* os9/
echo "== OK"
