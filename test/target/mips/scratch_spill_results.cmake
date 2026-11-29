# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

execute_process(
    COMMAND "${CC}" -S -O2 -fno-eval-calls -mabi=o32
            -target mips-unknown-elf -march=mips32r2
            --print-machine-after=schedule-allocated-instructions "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE dump)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "scratch spill compilation failed\n${stdout}\n${dump}")
endif()
file(WRITE "${OUTPUT}.dump" "${dump}")
string(REGEX MATCH "function pressure_checksum\n[^#]*" body "${dump}")
if(NOT body MATCHES " = mips[.]select ")
    message(FATAL_ERROR "pressure_checksum has no select to check")
endif()
if(body MATCHES "integer -> [$]t[23]\n")
    string(REGEX MATCHALL "%[0-9]+:i32 = mips[.]select [^\n]*" staged "${body}")
    foreach(select IN LISTS staged)
        if(NOT select MATCHES "clobbers[(][^)]*[$]t2:" OR
           NOT select MATCHES "clobbers[(][^)]*[$]t3:")
            message(FATAL_ERROR "pressure_checksum has an unprotected staged select")
        endif()
    endforeach()
endif()
