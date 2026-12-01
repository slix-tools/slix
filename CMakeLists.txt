# SPDX-FileCopyrightText: 2025 Simon Gene Gottlieb
# SPDX-License-Identifier: CC0-1.0
cmake_minimum_required (VERSION 3.31)

project (slix LANGUAGES CXX)

# lets ctest find the test executables that cpmpack registers with add_test
enable_testing()

include(cmake/CPM.cmake)
CPMAddPackage("gh:SGSSGene/cpmpack@1.1.4")
loadCPMPack("${CMAKE_CURRENT_SOURCE_DIR}/cpmpack.json")

target_link_options(slix-ld
    PUBLIC "-static"
)
