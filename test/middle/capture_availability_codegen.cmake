# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")
execute_process(COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 -fno-eval-calls
                        "${SOURCE}" -o "${OUTPUT}/reuse.s"
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "capture availability compilation failed: ${stderr}")
endif()
file(READ "${OUTPUT}/reuse.s" assembly)
string(FIND "${assembly}" "\nreuse_lanes:\n" start)
string(FIND "${assembly}" "\n.end reuse_lanes" end)
if(start EQUAL -1 OR end EQUAL -1)
    message(FATAL_ERROR "missing reuse_lanes")
endif()
math(EXPR length "${end} - ${start}")
string(SUBSTRING "${assembly}" ${start} ${length} body)
string(REGEX MATCHALL "\tadd[.]s\t" adds "${body}")
list(LENGTH adds count)
if(count GREATER 3)
    message(FATAL_ERROR "reuse_lanes recomputes sums (${count} add.s):\n${body}")
endif()

