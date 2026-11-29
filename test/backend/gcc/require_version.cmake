# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(gimple_gcc_supported minimum supported)
    execute_process(COMMAND "${GCC}" -dumpfullversion -dumpversion
        RESULT_VARIABLE status OUTPUT_VARIABLE version ERROR_VARIABLE err
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT status STREQUAL "0" OR NOT version MATCHES "^[0-9]+(\\.[0-9]+)*$")
        message(FATAL_ERROR "cannot determine the version of ${GCC}\n${version}\n${err}")
    endif()
    if(version VERSION_LESS minimum)
        message(STATUS "skipping GIMPLE test: GCC ${minimum} or later is required (found ${version})")
        set(${supported} FALSE PARENT_SCOPE)
    else()
        set(${supported} TRUE PARENT_SCOPE)
    endif()
endfunction()
