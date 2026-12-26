# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
foreach(mode semantic-interposition no-semantic-interposition)
    set(out "${OUTPUT}-${mode}.s")
    execute_process(
        COMMAND "${CC}" -target "${TEST_ARCH}-unknown-linux-gnu" -O2 -fPIC "-f${mode}"
                -S "${CMAKE_CURRENT_LIST_DIR}/interposable_calls.x" -o "${out}"
        COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${out}" assembly)
    set(call "[ \t](callq?|bl)[ \t]+")
    if(assembly MATCHES "${call}local_value")
        message(FATAL_ERROR "a hidden definition should still fold with -f${mode}")
    endif()
    if(mode STREQUAL "semantic-interposition")
        if(NOT assembly MATCHES "${call}maybe_write")
            message(FATAL_ERROR "the replacement can change observed")
        endif()
    elseif(assembly MATCHES "${call}maybe_write")
        message(FATAL_ERROR "a locally bound definition should still fold")
    endif()
endforeach()
