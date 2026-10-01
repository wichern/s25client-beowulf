# Copyright (C) 2005 - 2026 Settlers Freaks <sf-team at siedler25.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Fork of ../../ai-battle, extended for Beowulf self-play training: --stats-interval /
# EconomyMetrics recording and --beowulf-* overrides (see extras/beowulf/README.md and
# extras/beowulf/AGENTS.md). Keep ../../ai-battle generic/Beowulf-agnostic; put anything only
# needed for training here instead.
add_executable(beowulf-battle main.cpp HeadlessGame.cpp)
target_link_libraries(beowulf-battle PRIVATE s25Main beowulf-metrics Boost::program_options Boost::nowide)

if(WIN32)
    include(GatherDll)
    gather_dll_copy(beowulf-battle)
endif()
