# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(profile vr4300-o32 r3000-o32)
    execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls "-mprofile=${profile}"
        "${SOURCE}" -o - RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${profile}: ${errors}")
    endif()
    string(REGEX MATCH "\ndispatch_words:\n[^;]*[.]end dispatch_words" body "${assembly}")
    if(NOT body MATCHES "\tlw\t[^\n]+\n\tmove\t[^\n]+\n\tlw\t")
        message(FATAL_ERROR "${profile}: no register copy between the dispatch loads\n${body}")
    endif()
    # A branch to a bare computed jump can issue JR itself. Every
    # handler still has to read the right target after the load.
    string(REGEX MATCH "\nroute_words:\n[^;]*[.]end route_words" route "${assembly}")
    string(REGEX MATCHALL "\tjr\t[$](v[01]|a[0-3]|t[0-9]|s[0-7]|fp|at)\n" jumps "${route}")
    list(LENGTH jumps count)
    if(count LESS 2)
        message(FATAL_ERROR "${profile}: route_words retained a shared jump\n${route}")
    endif()
    # The already selected call donors must still execute in their slots.
    string(REGEX MATCH "\nrotate_words:\n[^;]*[.]end rotate_words" rotation "${assembly}")
    if(NOT body MATCHES "\tjalr\t[^\n]+\n\tmove\t[$]a2," OR
       NOT rotation MATCHES "\tjal\tfive_words\n\tmove\t[$]a3,")
        message(FATAL_ERROR "${profile}: call lost its planned argument move\n${body}\n${rotation}")
    endif()
    # The delay-slot instruction cannot separate the target load from JALR.
    if(body MATCHES "\tlw\t([^,]+),[^\n]+\n\tjalr\t([^\n]+)" AND
        CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_2)
        message(FATAL_ERROR "${profile}: indirect call immediately reads the target load\n${body}")
    endif()
endforeach()
