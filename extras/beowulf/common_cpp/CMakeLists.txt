# Copyright (C) 2005 - 2026 Settlers Freaks <sf-team at siedler25.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Economy metrics tracked for AWR training / benchmarks (see README.md). Only consumed by the
# beowulf-battle and replay-data-extraction tools, not by the game client or the in-game Beowulf
# AI itself, so this lives here instead of libs/s25main.
add_library(beowulf-metrics STATIC EconomyMetrics.cpp EconomyMetrics.h)
target_include_directories(beowulf-metrics PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(beowulf-metrics PUBLIC s25Main)
