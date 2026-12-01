# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

set(target -target x86_64-unknown-linux-gnu -march=x86-64-v3)
function(compile mode)
    execute_process(COMMAND "${CC}" -S -O2 ${target} ${ARGN} -mabi=sysv_abi
        "${SOURCE}" -o "${OUTPUT}-${mode}.s"
        RESULT_VARIABLE status ERROR_VARIABLE error)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${mode} compilation failed\n${error}")
    endif()
    file(READ "${OUTPUT}-${mode}.s" assembly)
    string(REGEX MATCHALL "\n\t[a-z][^\n]*" instructions "${assembly}")
    set(${mode} "${instructions}" PARENT_SCOPE)
endfunction()

compile(plain)
compile(debug -g)
if(NOT plain MATCHES "movbel[ \t]+[^,\n]*[(][^,\n]*[)], %[a-z0-9]+" OR
   NOT plain MATCHES "movbeq[ \t]+%[a-z0-9]+, [^\n]*[(][^\n]*[)]" OR
   plain MATCHES "bswap[lq]")
    message(FATAL_ERROR "expected a MOVBE load and store\n${plain}")
endif()
if(NOT plain STREQUAL debug)
    message(FATAL_ERROR "-g changed instructions\n${plain}\n${debug}")
endif()
compile(no_combine -fno-machine-combine)
compile(no_movbe -mno-movbe)
foreach(mode no_combine no_movbe)
    if(${mode} MATCHES "movbe[lq]" OR NOT ${mode} MATCHES "bswapl" OR NOT ${mode} MATCHES "bswapq")
        message(FATAL_ERROR "expected separate moves and swaps with ${mode}\n${${mode}}")
    endif()
endforeach()

file(STRINGS "/proc/cpuinfo" movbe LIMIT_COUNT 1 REGEX "^flags.*[ \t]movbe([ \t]|$)")
if(NOT movbe)
    message(STATUS "skipping: host CPU does not support MOVBE")
    return()
endif()
set(ENTRY movbe_entry)
set(EXPECTED 0)
set(CC_FLAGS -O2 ${target})
set(output_prefix "${OUTPUT}")
set(OUTPUT "${output_prefix}-plain")
include("${CMAKE_CURRENT_LIST_DIR}/../../support/run_native.cmake")
list(APPEND CC_FLAGS -g)
set(OUTPUT "${output_prefix}-debug")
include("${CMAKE_CURRENT_LIST_DIR}/../../support/run_native.cmake")

find_program(GDB NAMES gdb)
if(GDB)
    # At the return the load register contains the reversed image. GDB
    # must either recover the original value or report it as unavailable.
    get_filename_component(source_name "${SOURCE}" NAME)
    execute_process(COMMAND "${GDB}" -q -batch -nx
        -iex "set debuginfod enabled off"
        -ex "break ${source_name}:9" -ex run -ex "print/x raw" -ex "print addend" "${OUTPUT}.exe"
        RESULT_VARIABLE status OUTPUT_VARIABLE session ERROR_VARIABLE error TIMEOUT 30)
    if(NOT status EQUAL 0 OR NOT session MATCHES
        "\n[$]1 = (0x1020304|<optimized out>)\n[$]2 = 1\n")
        message(FATAL_ERROR "incorrect variable locations\n${session}\n${error}")
    endif()
endif()
