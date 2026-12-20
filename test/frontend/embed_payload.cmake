# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required HOST_CXX GENERATOR OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

execute_process(COMMAND "${HOST_CXX}" "${GENERATOR}" -o "${OUTPUT}-generator.exe"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "embedded asset generator build failed\n${out}\n${err}")
endif()
execute_process(COMMAND "${OUTPUT}-generator.exe" "${OUTPUT}.bin"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "embedded asset generator failed\n${out}\n${err}")
endif()
