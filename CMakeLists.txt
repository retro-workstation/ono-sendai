# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Frank Meiners
#
# This file is part of Ono-Sendai, a Nikon NEF viewer for classic Mac OS.
# Ono-Sendai is free software: you can redistribute it and/or modify it under
# the terms of the GNU General Public License as published by the Free Software
# Foundation, either version 2 of the License, or (at your option) any later
# version. It comes WITHOUT ANY WARRANTY; see the file COPYING for details.
# Ono-Sendai - classic Mac OS build with Retro68 (see build_ppc.command)
cmake_minimum_required(VERSION 3.10)
project(OnoSendai C)

# ONO_G4=ON builds "Ono-Sendai-G4": the same program, with the parts that
# do the number crunching (dcraw, scaling, histogram) compiled for the
# PowerPC G4 (7400 scheduling, AltiVec auto-vectorisation, VRSAVE kept up to
# date for Mac OS 9). Everything else stays generic PowerPC, so the start-up
# check in mac/OnoSendai.c runs on any Mac and can refuse politely.
option(ONO_G4 "build the G4 (AltiVec) version" OFF)
option(ONO_G4_NOVEC_RAW "G4 version: no auto-vectorisation in dcraw (test)" OFF)
if(ONO_G4)
    set(APP Ono-Sendai-G4)
else()
    set(APP Ono-Sendai)
endif()

add_application(${APP}
    mac/OnoSendai.c
    mac/NefDoc.c
    mac/Browser.c
    mac/InfoPal.c
    mac/DevPal.c
    core/nef.c
    core/tiff_ifd.c
    mac/RawMem.c
    raw/rawdev.c
    mac/OnoSendai.r
    CREATOR "OnoS")

target_include_directories(${APP} PRIVATE core mac raw mac/compat)
set(G4_FLAGS "")
if(ONO_G4)
    set(G4_FLAGS "-mcpu=7400 -mtune=7400 -mvrsave -Wa,-maltivec")
    target_compile_definitions(${APP} PRIVATE ONO_G4=1)
    set_source_files_properties(mac/NefDoc.c mac/InfoPal.c PROPERTIES COMPILE_FLAGS "${G4_FLAGS}")
endif()
# dcraw (included by raw/rawdev.c) is old-style C: no warnings, no hard errors for them
set(RAW_G4_FLAGS "${G4_FLAGS}")
if(ONO_G4 AND ONO_G4_NOVEC_RAW)
    set(RAW_G4_FLAGS "${G4_FLAGS} -fno-tree-vectorize -fno-tree-slp-vectorize")
endif()
set_source_files_properties(raw/rawdev.c PROPERTIES COMPILE_FLAGS
    "-w -DNODEPS -fpermissive ${RAW_G4_FLAGS}")
target_compile_options(${APP} PRIVATE -Wall -Wno-multichar -ffunction-sections)

if(CMAKE_SYSTEM_NAME MATCHES RetroPPC)
    target_link_libraries(${APP} NavigationLib AppearanceLib QuickTimeLib WindowsLib m)
    set_target_properties(${APP} PROPERTIES LINK_FLAGS "-Wl,-gc-sections")
else()
    set_target_properties(${APP} PROPERTIES LINK_FLAGS "-Wl,-gc-sections -Wl,--mac-single")
endif()
