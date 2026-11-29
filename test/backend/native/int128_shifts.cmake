# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

execute_process(
    COMMAND "${CC}" -S -O2 -target x86_64-unknown-linux-gnu -mabi=sysv_abi
            -fno-eval-calls "${SOURCE}" -o "${OUTPUT}"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "128-bit shift compilation failed\n${error}")
endif()
file(READ "${OUTPUT}" assembly)
foreach(function constant_left constant_right constant_left_word constant_signed_word
                 constant_signed_large constant_right_large constant_rotate)
    string(FIND "${assembly}" "\n${function}:\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "missing function ${function}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 body)
    string(FIND "${body}" "\n.size ${function}," end)
    string(SUBSTRING "${body}" 0 ${end} body)
    if(body STREQUAL "" OR body MATCHES "%cl|\n\tj[a-z]+[\t ]")
        message(FATAL_ERROR "expected a branch-free immediate shift in ${function}\n${body}")
    endif()
    if(function STREQUAL "constant_left" AND NOT body MATCHES "shldq[\t ]+[$]31")
        message(FATAL_ERROR "missing SHLD in ${function}\n${body}")
    endif()
    if(function STREQUAL "constant_right" AND NOT body MATCHES "shrdq[\t ]+[$]63")
        message(FATAL_ERROR "missing SHRD in ${function}\n${body}")
    endif()
    if(function STREQUAL "constant_left_word" AND body MATCHES "sh[lr]")
        message(FATAL_ERROR "a shift by a whole word needs only moves and zero\n${body}")
    endif()
    if(function STREQUAL "constant_rotate" AND body MATCHES "[(]%r(sp|bp)[)]")
        message(FATAL_ERROR "constant_rotate used a frame home
${body}")
    endif()
    if(function STREQUAL "constant_rotate" AND NOT body MATCHES "shrdq[\t ]+[$]49")
        message(FATAL_ERROR "missing SHRD in ${function}\n${body}")
    endif()
endforeach()
