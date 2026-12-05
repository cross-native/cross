# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(mode default explicit-limit no-inline no-called-once)
    set(control "")
    if(mode STREQUAL explicit-limit)
        set(control -finline-limit=4)
    elseif(mode STREQUAL no-inline)
        set(control -fno-inline-functions)
    elseif(mode STREQUAL no-called-once)
        set(control -fno-inline-functions-called-once)
    endif()
    execute_process(COMMAND "${CC}" -S -mprofile=vr4300-o32 -Oz -fno-eval-calls
        --print-inlining ${control} "${SOURCE}" -o "${OUTPUT}-${mode}.s"
        RESULT_VARIABLE status ERROR_VARIABLE listing)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${mode} failed\n${listing}")
    endif()
    file(READ "${OUTPUT}-${mode}.s" assembly)
    if(mode STREQUAL default)
        if(assembly MATCHES "\n[.]ent [^\n]+_remainder\n" OR
           NOT listing MATCHES "examine\t[^\n]+_remainder\t[^\n]+\tretire-wrapper\t")
            message(FATAL_ERROR "expected all calls of the private wrapper to inline\n${listing}")
        endif()
    elseif(NOT assembly MATCHES "\n[.]ent [^\n]+_remainder\n")
        message(FATAL_ERROR "${mode} unexpectedly removed the wrapper\n${listing}")
    endif()
endforeach()
