# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

function(check_choice target compare)
    foreach(behavior ignore strict)
        execute_process(COMMAND "${CC}" -S -O2 -target "${target}"
            "--model=${MODEL}" -mprofile=trapping-fp "-ffp-exception-behavior=${behavior}"
            "${SOURCE}" -o - OUTPUT_VARIABLE assembly COMMAND_ERROR_IS_FATAL ANY)
        string(REGEX MATCH "\nrecord:[^;]+[.]size record," body "${assembly}")
        if(NOT body OR (behavior STREQUAL "ignore" AND body MATCHES "${compare}") OR
            (behavior STREQUAL "strict" AND NOT body MATCHES "${compare}"))
            message(FATAL_ERROR "${target} unexpected ${behavior} truth test\n${body}")
        endif()
    endforeach()
endfunction()

if(TEST_ARCH STREQUAL "mips")
    check_choice(mips-unknown-elf "c[.]eq[.]d")
    return()
endif()

if(TEST_ARCH STREQUAL "aarch64")
    check_choice(aarch64-none-elf "fcmp ")
    return()
endif()

check_choice(x86_64-unknown-linux-gnu "ucomisd")

# With no duplication budget, only the two input decisions are needed.
execute_process(COMMAND "${CC}" -S -O2 -target x86_64-unknown-linux-gnu
    -fthread-jumps-limit=0 "${SOURCE}" -o -
    OUTPUT_VARIABLE assembly COMMAND_ERROR_IS_FATAL ANY)
string(REGEX MATCH "\npair:[^;]+[.]size pair," body "${assembly}")
string(REGEX MATCHALL "\tj(e|ne)\t" branches "${body}")
list(LENGTH branches count)
if(NOT count EQUAL 2 OR NOT body MATCHES "mulsd")
    message(FATAL_ERROR "expected direct paths to the product\n${body}")
endif()
