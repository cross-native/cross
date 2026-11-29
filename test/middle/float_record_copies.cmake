# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

execute_process(
    COMMAND "${CC}" -O2 -mprofile=vr4300-o32 -S "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "floating record compilation failed: ${error}")
endif()
file(READ "${OUTPUT}.s" assembly)
foreach(function join_channels call_channels)
    string(REGEX MATCH "\n${function}:\n[^@]*\\.end ${function}" body "${assembly}")
    if(NOT body MATCHES "\n[ \t]+lwc1[ \t]" OR
       NOT body MATCHES "\n[ \t]+(add|sub|mul)\\.s[ \t]" OR
       NOT body MATCHES "\n[ \t]+swc1[ \t]" OR
       body MATCHES "\n[ \t]+(ldl|ldr|sdl|sdr|dsra32|mtc1|mfc1)[ \t]")
        message(FATAL_ERROR "${function} did not keep the copied fields in FPRs\n${body}")
    endif()
endforeach()
