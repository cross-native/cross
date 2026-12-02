# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

execute_process(
    COMMAND "${CC}" -S -O2 -mno-avx "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE compile_stdout
    ERROR_VARIABLE compile_stderr
)
if(NOT status EQUAL 0)
    message(FATAL_ERROR
        "dynamic call-frame compilation failed\n"
        "${compile_stdout}\n${compile_stderr}")
endif()

file(READ "${OUTPUT}.s" assembly)
# RBP-relative offsets are positive when a separate CFA anchor allows the
# fixed part of this VLA frame to be realigned for a wide vector spill.
string(REGEX MATCH "movq[\t ]+%rsp,[\t ]+(-?[0-9]+)\\(%rbp\\)" saved_rsp "${assembly}")
set(rsp_offset "${CMAKE_MATCH_1}")
if(NOT assembly MATCHES "andq[\t ]+\\$-64,[\t ]+%rsp" OR
   NOT assembly MATCHES "call[\t ]+[^\r\n]*dynamic_wide_callee" OR
   NOT saved_rsp OR
   NOT assembly MATCHES "movq[\t ]+${rsp_offset}\\(%rbp\\),[\t ]+%rsp")
    message(FATAL_ERROR
        "x86-64 did not align and restore the dynamic outgoing call frame\n"
        "${assembly}")
endif()
