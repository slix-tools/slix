# SPDX-FileCopyrightText: 2025 Simon Gene Gottlieb
# SPDX-License-Identifier: CC0-1.0
cmake_minimum_required (VERSION 3.31)

project (slix LANGUAGES CXX)

include(cmake/CPM.cmake)
CPMAddPackage("gh:SGSSGene/cpmpack@1.0.3")
loadCPMPack("${CMAKE_CURRENT_SOURCE_DIR}/cpmpack.json")
