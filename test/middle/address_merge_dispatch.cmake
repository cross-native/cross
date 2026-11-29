# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(profile vr4300-o32 n64)
    execute_process(COMMAND "${CC}" -S -O2 -mprofile=${profile} "${SOURCE}"
        -o "${OUTPUT}-${profile}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${profile}: ${out}${err}")
    endif()
    file(READ "${OUTPUT}-${profile}.s" assembly)
    string(REGEX MATCHALL "\\.jump\\.table\\.[0-9]+:" tables "${assembly}")
    list(LENGTH tables count)
    if(NOT count EQUAL 1 OR NOT assembly MATCHES "\tsltiu\t[^\n]*,9\n")
        message(FATAL_ERROR "${profile}: scan_tokens must keep one dense jump table\n${assembly}")
    endif()
endforeach()
