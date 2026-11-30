# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

execute_process(
    COMMAND "${CC}" -S -O2 --print-machine-after=final "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE compile_stdout
    ERROR_VARIABLE compile_stderr
)
if(NOT status EQUAL 0)
    message(FATAL_ERROR
        "native f128 compilation failed\n${compile_stdout}\n${compile_stderr}")
endif()
file(READ "${OUTPUT}.s" assembly)
if(assembly MATCHES "__[a-z]+tf[a-z0-9]*" OR
   compile_stderr MATCHES "x86\\.f(add|sub|mul|div|cmp)" OR
   NOT assembly MATCHES "retq")
    message(FATAL_ERROR
        "f128 operations were not lowered to inline integer instructions")
endif()
