# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

execute_process(COMMAND "${CC}" -emit-llvm -O2 -fno-eval-calls "${SOURCE}" -o "${OUTPUT}.ll"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "compile failed\n${stdout}\n${stderr}")
endif()
file(READ "${OUTPUT}.ll" ir)
string(REGEX MATCH "define [^@]*@\"grown\"\\([^}]*}" body "${ir}")
if(body STREQUAL "" OR body MATCHES "call [^\n]*finished")
    message(FATAL_ERROR "grown does not inline the function it calls once\n${body}")
endif()
if(ir MATCHES "define [^@]*@\"[^\"]*finished\"")
    message(FATAL_ERROR "finished keeps a body after its only call was inlined")
endif()
