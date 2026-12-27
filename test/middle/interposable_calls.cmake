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
    foreach(name maybe_write read_number same_objects same_functions)
        set(pattern "${call}[A-Za-z0-9_]*${name}")
        if(mode STREQUAL "semantic-interposition")
            if(NOT assembly MATCHES "${pattern}")
                message(FATAL_ERROR "${name} can depend on a replacement definition")
            endif()
        elseif(assembly MATCHES "${pattern}")
            message(FATAL_ERROR "locally bound ${name} should still fold")
        endif()
    endforeach()
endforeach()
