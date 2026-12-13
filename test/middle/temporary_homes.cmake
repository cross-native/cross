# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(CC_FLAGS -O0 -g -fno-eval-calls -fstack-usage)
set(ENTRY test_entry)
set(EXPECTED 0)
include("${CMAKE_CURRENT_LIST_DIR}/../support/run_native.cmake")
file(READ "${OUTPUT}.su" usage)
if(NOT usage MATCHES ":accumulate\t([0-9]+)\tstatic" OR CMAKE_MATCH_1 GREATER 256)
    message(FATAL_ERROR "unexpected stack usage for disjoint temporaries\n${usage}")
endif()
