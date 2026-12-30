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
# The prologue and the allocation keep RSP aligned, so nothing moves it at
# the call.
string(REGEX MATCH "testb[\t ]+\\$0,[\t ]+\\(%rsp\\).*call[\t ]+[^\r\n]*dynamic_wide_callee" body "${assembly}")
if(NOT assembly MATCHES "andq[\t ]+\\$-64,[\t ]+%rsp.*subq[\t ]+%r[a-z0-9]+,[\t ]+%rsp[^a-z]+andq[\t ]+\\$-64,[\t ]+%rsp" OR
   NOT body OR body MATCHES ",[\t ]*%rsp")
    message(FATAL_ERROR
        "x86-64 did not keep the outgoing area of a dynamic frame aligned\n"
        "${assembly}")
endif()
