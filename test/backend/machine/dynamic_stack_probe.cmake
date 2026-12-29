# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

execute_process(
    COMMAND "${CC}" -S -O2 "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE compile_stdout
    ERROR_VARIABLE compile_stderr
)
if(NOT status EQUAL 0)
    message(FATAL_ERROR
        "dynamic outgoing stack-probe compilation failed\n"
        "${compile_stdout}\n${compile_stderr}")
endif()

file(READ "${OUTPUT}.s" assembly)
# The outgoing area is part of the fixed frame, whose prologue probes it.
if(NOT assembly MATCHES "frame\\.probe" OR
   NOT assembly MATCHES "leaq[\t ]+-4096\\(%rsp\\),[\t ]+%r10" OR
   NOT assembly MATCHES "testb[\t ]+\\$0,[\t ]+\\(%rsp\\)" OR
   NOT assembly MATCHES "leaq[\t ]+8208\\(%rsp\\)" OR
   NOT assembly MATCHES "movl[\t ]+%[a-z0-9]+,[\t ]+8192\\(%rsp\\)" OR
   assembly MATCHES "__chkstk")
    message(FATAL_ERROR
        "x86-64 did not probe the outgoing area of a dynamic frame\n"
        "${assembly}")
endif()
