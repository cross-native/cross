# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")

function(compile label source)
    execute_process(
        COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 -fno-eval-calls
                ${ARGN} "${source}" -o "${OUTPUT}/${label}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${errors}")
    endif()
endfunction()

function(body label function output)
    file(READ "${OUTPUT}/${label}.s" assembly)
    string(REGEX MATCH "\n${function}:.*\n\\.end ${function}" text "${assembly}")
    if(NOT text)
        message(FATAL_ERROR "${label} has no ${function}")
    endif()
    set("${output}" "${text}" PARENT_SCOPE)
endfunction()

compile(masked "${SOURCE}")
body(masked label_packet packet)
if(NOT packet MATCHES "\tandi\t[^\n]+,704\n" OR
   NOT packet MATCHES "\tb(eq|ne)l?\t[^\n]+,[$]zero," OR
   packet MATCHES "\tsltiu?\t")
    message(FATAL_ERROR "the masked threshold must branch on the high bits\n${packet}")
endif()
foreach(test irregular_boundary runtime_mask shared_mask)
    body(masked "${test}" unchanged)
    if(NOT unchanged MATCHES "\tsltiu\t")
        message(FATAL_ERROR "${test} must retain its magnitude comparison\n${unchanged}")
    endif()
endforeach()
body(masked signed_sign_bit signed)
if(NOT signed MATCHES "\tslti\t")
    message(FATAL_ERROR "a possibly negative field must retain signed order\n${signed}")
endif()
