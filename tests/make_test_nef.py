#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Frank Meiners
#
# This file is part of Ono-Sendai, a Nikon NEF viewer for classic Mac OS.
# Ono-Sendai is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. It comes WITHOUT ANY WARRANTY; see the file COPYING for details.
"""
Build synthetic NEF files that mimic the structure of a Nikon D500/Z50 NEF:

  IFD0 (Make, Model, Orientation, SubIFDs, ExifIFD)
   +- SubIFD 0: full-size JPEG preview (0x0201/0x0202)
   +- SubIFD 1: raw data, compression 34713, 14 bit
   +- Exif IFD: exposure, aperture, ISO, date, focal length, MakerNote
        +- Nikon MakerNote ("Nikon\\0" + 02 10 00 00 + own TIFF header)
             +- 0x0084 lens, 0x0002 ISO, 0x0011 PreviewIFD -> small JPEG

Usage: make_test_nef.py OUTDIR
Writes test_mm.nef, test_ii.nef, preview_big.jpg, preview_small.jpg.
"""
import io
import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw

BYTE, ASCII, SHORT, LONG, RATIONAL, UNDEF = 1, 2, 3, 4, 5, 7


class TiffBuilder:
    def __init__(self, endian):
        self.e = endian  # '>' or '<'
        self.b = bytearray(b"MM\x00\x2a" if endian == ">" else b"II\x2a\x00")
        self.b += b"\0\0\0\0"

    def add(self, data):
        if len(self.b) % 2:
            self.b += b"\0"
        off = len(self.b)
        self.b += data
        return off

    def short(self, *v):
        return (SHORT, len(v), struct.pack(self.e + "H" * len(v), *v))

    def long(self, *v):
        return (LONG, len(v), struct.pack(self.e + "I" * len(v), *v))

    def rat(self, *pairs):
        data = b"".join(struct.pack(self.e + "II", n, d) for n, d in pairs)
        return (RATIONAL, len(pairs), data)

    def ascii(self, s):
        data = s.encode("ascii") + b"\0"
        return (ASCII, len(data), data)

    def undef(self, data):
        return (UNDEF, len(data), data)

    def ifd(self, entries, next_off=0):
        tags = sorted(entries)
        size = 2 + 12 * len(tags) + 4
        off = self.add(b"\0" * size)
        pos = off
        struct.pack_into(self.e + "H", self.b, pos, len(tags))
        pos += 2
        for tag in tags:
            typ, count, data = entries[tag]
            if len(data) <= 4:
                raw = data.ljust(4, b"\0")
            else:
                raw = struct.pack(self.e + "I", self.add(data))
            struct.pack_into(self.e + "HHI", self.b, pos, tag, typ, count)
            self.b[pos + 8:pos + 12] = raw
            pos += 12
        struct.pack_into(self.e + "I", self.b, pos, next_off)
        return off

    def set_first(self, off):
        struct.pack_into(self.e + "I", self.b, 4, off)


def make_jpeg(w, h, label):
    img = Image.new("RGB", (w, h), (30, 60, 90))
    d = ImageDraw.Draw(img)
    for x in range(0, w, 40):
        d.line([(x, 0), (x, h)], fill=(0, 255, 160))
    d.text((20, 20), label, fill=(255, 255, 255))
    buf = io.BytesIO()
    img.save(buf, "JPEG", quality=85)
    return buf.getvalue()


def build(endian, big_jpeg, small_jpeg):
    # --- Nikon MakerNote: its own TIFF, offsets relative to its header
    mn = TiffBuilder(endian)
    jpg_off = mn.add(small_jpeg)
    prev = mn.ifd({
        0x0103: mn.short(6),
        0x0201: mn.long(jpg_off),
        0x0202: mn.long(len(small_jpeg)),
    })
    mn_ifd = mn.ifd({
        0x0001: mn.undef(b"0210"),
        0x0002: mn.short(0, 400),
        0x0011: mn.long(prev),
        0x0084: mn.rat((700, 10), (2000, 10), (28, 10), (28, 10)),
    })
    mn.set_first(mn_ifd)
    makernote = b"Nikon\0\x02\x10\0\0" + bytes(mn.b)

    # --- main file
    t = TiffBuilder(endian)
    big_off = t.add(big_jpeg)
    raw_off = t.add(b"\x55" * 4096)  # stand-in for raw data
    sub0 = t.ifd({
        0x00FE: t.long(1),
        0x0103: t.short(6),
        0x0201: t.long(big_off),
        0x0202: t.long(len(big_jpeg)),
    })
    sub1 = t.ifd({
        0x00FE: t.long(0),
        0x0100: t.long(5600),
        0x0101: t.long(3728),
        0x0102: t.short(14),
        0x0103: t.short(34713),
        0x0111: t.long(raw_off),
        0x0117: t.long(4096),
    })
    exif = t.ifd({
        0x829A: t.rat((1, 250)),
        0x829D: t.rat((28, 10)),
        0x8827: t.short(400),
        0x9003: t.ascii("2026:01:14 10:23:45"),
        0x920A: t.rat((2000, 10)),
        0x927C: t.undef(makernote),
    })
    ifd0 = t.ifd({
        0x00FE: t.long(1),
        0x010F: t.ascii("NIKON CORPORATION"),
        0x0110: t.ascii("NIKON D500"),
        0x0112: t.short(1),
        0x014A: t.long(sub0, sub1),
        0x8769: t.long(exif),
    })
    t.set_first(ifd0)
    return bytes(t.b), ifd0, sub0


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    big = make_jpeg(1600, 1067, "SubIFD 0 - full size preview")
    small = make_jpeg(640, 424, "MakerNote preview")
    (out / "preview_big.jpg").write_bytes(big)
    (out / "preview_small.jpg").write_bytes(small)
    for name, e in (("test_mm.nef", ">"), ("test_ii.nef", "<")):
        data, ifd0, sub0 = build(e, big, small)
        (out / name).write_bytes(data)
        # damaged variant: SubIFD list points back at IFD0 (loop)
        if e == ">":
            loop = bytearray(data)
            idx = loop.find(struct.pack(">I", sub0))
            struct.pack_into(">I", loop, idx, ifd0)
            (out / "loop_mm.nef").write_bytes(bytes(loop))
    print("ok")


if __name__ == "__main__":
    main()
