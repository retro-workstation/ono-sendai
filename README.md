# Ono-Sendai

A Nikon NEF (RAW) viewer for classic Mac OS. It shows the JPEG previews
embedded in NEF files, develops the raw sensor data with dcraw, and saves
the result as JPEG or TIFF. Written for a Power Macintosh 7600 running
Mac OS 9.1 and tested with files from the Nikon D500, D600 and Z50.

Version 0.7, November 2026.

## What it does

- Opens NEF files through the Open dialog or by drag and drop on the icon
- Shows the preview fitted to the window or at 1:4, 1:2 and 1:1
- Steps through a folder with the arrow keys
- Saves the embedded JPEG, at full size or at 1620 pixels
  (programs on Mac OS 9 cannot display images wider than about 4,096 pixels)
- Develops the raw data: white balance, brightness, contrast
- Saves the developed picture as TIFF at half or full resolution

## Requirements

- A PowerPC Macintosh with Mac OS 9 (developed on 9.0.4 and 9.1)
- QuickTime, Appearance Manager; Navigation Services if present
- RAW development: about 100 MB of free real memory for a 21-megapixel file

## Layout

```
core/         portable C89: TIFF/IFD reader, NEF parser (no Mac code)
raw/          RAW development: wraps dcraw as a library (no Mac headers)
mac/          the Mac OS application (classic Toolbox, not Carbon)
tools/        nefinfo (command-line tool), build helpers
tests/        host tests for the core and the RAW developer
third_party/  dcraw 9.28: pristine dcraw.c, the patched copy, the patch
```

## Building

The application is cross-compiled on a modern Mac with
[Retro68](https://github.com/autc04/Retro68) and Apple's Universal
Interfaces 3.4. Apple's headers and libraries are not part of this
package and may not be redistributed; `setup_retro68.command` describes
how to install them from the MPW distribution.

```sh
./setup_retro68.command   # once: build the Retro68 toolchain
./build_ppc.command       # builds build-ppc/Ono-Sendai.bin (MacBinary) and .dsk
```

The portable parts build with any C compiler:

```sh
make                      # ./nefinfo: list and extract the previews of a NEF
make rawdev_test          # host test of the RAW developer
```

## dcraw

RAW development uses dcraw 9.28 by Dave Coffin
(Copyright 1997-2018, https://www.dechifro.org/dcraw/).
`third_party/dcraw/dcraw.c` is the unmodified original.
`dcraw_onosendai.c` is generated from it by `tools/patch_dcraw.py`
(November 2026); every change is marked "Ono-Sendai" and listed in
`third_party/dcraw/onosendai.patch`:

- a colour matrix for the Nikon Z 50 (values from LibRaw's colordata.cpp)
- hooks for input, output and progress, so that dcraw runs as a library
- a hook that develops full-size pictures in strips to save memory

## License

Copyright (C) 2026 Frank Meiners.

Ono-Sendai is free software: you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation, either version 2 of the License, or (at your
option) any later version. It is distributed WITHOUT ANY WARRANTY. See
the file `COPYING` for the full text.

dcraw is distributed here under the GNU GPL, version 2 or later, as its
own license notice permits.
