# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
set(SOURCE "${CMAKE_CURRENT_LIST_DIR}/patch_cells.x")
include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
execute_process(COMMAND "${CC}" -target aarch64-none-elf "${OPT_LEVEL}" ${flags} -S "${SOURCE}"
                        -o "${OUTPUT}/cells.s" COMMAND_ERROR_IS_FATAL ANY)
file(READ "${OUTPUT}/cells.s" assembly)
string(REGEX MATCHALL "\n[.]Lcross[.]patch[.]value[.][0-9]+:\n" cells "${assembly}")
list(LENGTH cells count)
if(NOT count EQUAL 6)
    message(FATAL_ERROR "expected six independent cells including one for both inlined uses, got ${count}")
endif()
