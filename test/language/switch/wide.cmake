# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
foreach(mode table ladder)
    set(flags)
    if(mode STREQUAL "ladder")
        list(APPEND flags -fno-jump-tables)
    endif()
    execute_process(COMMAND "${CC}" -S -O2 -mprofile=r3000-o32 ${flags}
                    "${SOURCE}" -o "${OUTPUT}/${mode}.s"
                    RESULT_VARIABLE status ERROR_VARIABLE diagnostic)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${mode}: ${diagnostic}")
    endif()
    file(READ "${OUTPUT}/${mode}.s" assembly)
    string(FIND "${assembly}" "\nwide_groups:\n" start)
    string(SUBSTRING "${assembly}" ${start} -1 body)
    string(FIND "${body}" "\n.size wide_groups," end)
    string(SUBSTRING "${body}" 0 ${end} body)
    # Big-endian o32 passes the selector's high word in $a0.
    string(REGEX MATCHALL "\n\tb(eq|ne)l?\t\\$a0," guards "${body}")
    list(LENGTH guards count)
    if(NOT count EQUAL 3)
        message(FATAL_ERROR "${mode}: expected one guard per high word\n${body}")
    endif()
    if((mode STREQUAL "table" AND NOT body MATCHES "[.]jump[.]table[.]0") OR
       (mode STREQUAL "ladder" AND body MATCHES "[.]jump[.]table"))
        message(FATAL_ERROR "${mode}: wrong dispatch for the low word\n${body}")
    endif()
endforeach()
