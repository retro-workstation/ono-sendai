# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Frank Meiners
#
# This file is part of Ono-Sendai, a Nikon NEF viewer for classic Mac OS.
# Ono-Sendai is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. It comes WITHOUT ANY WARRANTY; see the file COPYING for details.
# Ono-Sendai - milestone 1 (nefinfo) for macOS / Linux
# Strict C89 so the core compiles unchanged in CodeWarrior later.

CC      ?= cc
CFLAGS  ?= -std=c89 -pedantic -Wall -Wextra -O2
CORE     = core/tiff_ifd.c core/nef.c

nefinfo: tools/nefinfo.c $(CORE) core/*.h
	$(CC) $(CFLAGS) -Icore -o $@ tools/nefinfo.c $(CORE)

# Debug build with AddressSanitizer for testing damaged files
nefinfo-asan: tools/nefinfo.c $(CORE) core/*.h
	$(CC) -std=c89 -Wall -g -fsanitize=address,undefined -Icore -o $@ tools/nefinfo.c $(CORE)

clean:
	rm -f nefinfo nefinfo-asan

.PHONY: clean

# Syntax/type check of the Mac OS 9 sources against tests/macstubs (no linking)
mac-check:
	$(CC) -std=c89 -pedantic -Wall -Wextra -Wno-multichar -fsyntax-only \
	  -Itests/macstubs -Icore mac/OnoSendai.c mac/NefDoc.c

.PHONY: mac-check

# RAW developer: build the host test and compare with the stock dcraw output
# usage: make raw-check NEF=testdaten/9AF_0820-04.NEF
rawdev_test: tests/rawdev_test.c tests/rawmem_host.c raw/rawdev.c core/tiff_ifd.c third_party/dcraw/dcraw_onosendai.c
	$(CC) -O2 -w -Icore -Iraw -o $@ tests/rawdev_test.c tests/rawmem_host.c raw/rawdev.c core/tiff_ifd.c -lm

raw-check: rawdev_test
	$(CC) -O2 -w -DNODEPS -o dcraw_ref third_party/dcraw/dcraw_onosendai.c -lm
	./rawdev_test $(NEF) /tmp/ono_a.ppm
	./dcraw_ref -c -w -h $(NEF) | cmp - /tmp/ono_a.ppm && echo "identisch"

.PHONY: raw-check
