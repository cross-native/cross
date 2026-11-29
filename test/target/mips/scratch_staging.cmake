# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(read_machine_body function output)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls ${ARGN}
                --print-machine-after=bundle-fixed-delay-slots "${SOURCE}" -o "${OUTPUT}.${function}.s"
        RESULT_VARIABLE status ERROR_VARIABLE dump)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "scratch staging compilation failed\n${dump}")
    endif()
    file(WRITE "${OUTPUT}.${function}.dump" "${dump}")
    string(REGEX MATCH "function ${function}\n[^#]*" body "${dump}")
    set(${output} "${body}" PARENT_SCOPE)
endfunction()

read_machine_body(staged_loads loads -mprofile=n64)
# The high-pressure load has an allocated result with an explicit spill.
# The independent group can still use both high scratch registers.
string(REGEX MATCHALL "%[0-9]+:i32[(][$][a-z0-9]+[)] = mips[.]pointer[.]load[.][^\n]*\n  mips[.]store slot[0-9]+:i32, %[0-9]+:i32[(][$][a-z0-9]+[)]" candidates "${loads}")
set(spilled_load FALSE)
foreach(candidate IN LISTS candidates)
    string(REGEX MATCH "^%[0-9]+:i32[(][$][a-z0-9]+[)]" result "${candidate}")
    string(REGEX MATCH "%[0-9]+:i32[(][$][a-z0-9]+[)]$" stored "${candidate}")
    if(result STREQUAL stored)
        set(spilled_load TRUE)
    endif()
endforeach()
if(NOT spilled_load OR
   NOT loads MATCHES "integer -> [$]t2\n" OR NOT loads MATCHES "integer -> [$]t3\n")
    message(FATAL_ERROR "staged_loads lost its spilled load result or its high scratch colors")
endif()

read_machine_body(staged_select select -target mips-unknown-elf -march=mips32r2 -mabi=o32)
# An allocated select either feeds a selected spill store or stays live in
# its register until the checksum consumes it. Both paths preserve t2.
string(REGEX MATCH "(%[0-9]+:i32[(][$][a-z0-9]+[)]) = mips[.]mov[nz] [^\n]*\n" selected "${select}")
set(result "${CMAKE_MATCH_1}")
string(FIND "${select}" "${selected}" point)
if(point LESS 0 OR NOT selected)
    message(FATAL_ERROR "staged_select has no allocated result")
endif()
string(LENGTH "${selected}" length)
math(EXPR point "${point} + ${length}")
string(SUBSTRING "${select}" ${point} -1 tail)
string(FIND "${tail}" "${result}" use)
if(use LESS 0 OR NOT select MATCHES "integer -> [$]t2\n")
    message(FATAL_ERROR "staged_select lost its transported result or unrelated t2 allocation")
endif()
