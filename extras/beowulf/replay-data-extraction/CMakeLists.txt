# Copyright (C) 2005 - 2026 Settlers Freaks <sf-team at siedler25.org>
#
# SPDX-License-Identifier: GPL-2.0-or-later

# cnpy (https://github.com/rogersce/cnpy) is used to dump observations to the numpy .npy/.npz format.
# It is header + single source file and depends on zlib. We fetch the sources and build our own
# minimal target instead of using the upstream CMakeLists, which would also build a shared library,
# an example executable and install rules that we don't need.
find_package(ZLIB REQUIRED)

include(FetchContent)
FetchContent_Declare(
    cnpy
    GIT_REPOSITORY https://github.com/rogersce/cnpy.git
    GIT_TAG        4e8810b1a8637695171ed346ce68f6984e585ef4 # master as of 2018-08-13
)
FetchContent_GetProperties(cnpy)
if(NOT cnpy_POPULATED)
    FetchContent_Populate(cnpy)
endif()

add_library(cnpy STATIC ${cnpy_SOURCE_DIR}/cnpy.cpp)
target_include_directories(cnpy SYSTEM PUBLIC ${cnpy_SOURCE_DIR})
target_link_libraries(cnpy PUBLIC ZLIB::ZLIB)

# nlohmann/json (https://github.com/nlohmann/json) is used to serialize the dataset metadata.
# It is header-only and ships a well-behaved CMake package, so we can use it directly.
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        v3.12.0
)
set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(nlohmann_json)

add_executable(replay-data-extraction
    main.cpp
    ReplaySimulator.cpp
    DatasetWriter.cpp
)

target_link_libraries(replay-data-extraction PRIVATE s25Main beowulf-metrics Boost::program_options Boost::nowide cnpy nlohmann_json::nlohmann_json)

if(WIN32)
    include(GatherDll)
    gather_dll_copy(replay-data-extraction)
endif()
