# Copyright (C) 2005 - 2026 Settlers Freaks <sf-team at siedler25.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

# Beowulf training tooling: common_cpp (economy metrics) shared by the two C++ tools below, a
# self-play-oriented fork of ../ai-battle, and the dataset generator consumed by the Python
# training scripts (see extras/beowulf/README.md and extras/beowulf/AGENTS.md for the full
# training pipeline).
add_subdirectory(common_cpp)
add_subdirectory(battle)
add_subdirectory(replay-data-extraction)
