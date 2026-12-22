# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
foreach(mode normal strict)
    set(flags)
    if(mode STREQUAL strict)
        list(APPEND flags -mstrict-align)
    endif()
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 ${flags}
                            -S "${SOURCE}" -o "${OUTPUT}/${mode}.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/${mode}.s" text)
    foreach(fn copy_bytes copy_words fill_bytes fill_alias copy_until fill_until copy_volatile)
        string(FIND "${text}" "\n${fn}:\n" first)
        string(FIND "${text}" "\n.size ${fn}," end)
        if(first LESS 0 OR end LESS first)
            message(FATAL_ERROR "missing ${fn}")
        endif()
        math(EXPR length "${end} - ${first}")
        string(SUBSTRING "${text}" ${first} ${length} body)
        # Byte streams use half-width cleanup. For words, a full Q
        # register saves another loop branch every four elements.
        if(fn MATCHES "^(copy_words|fill_alias|fill_until)$")
            set(tail q)
        else()
            set(tail d)
        endif()
        if(mode STREQUAL strict OR fn STREQUAL copy_volatile)
            if(body MATCHES "\t(ldp|stp|ldr|str) [qd][0-9]+")
                message(FATAL_ERROR "unexpected wide access in ${mode} ${fn}\n${body}")
            endif()
        elseif(NOT body MATCHES "\tstp q" OR NOT body MATCHES "\tstr ${tail}" OR
               (fn MATCHES "^copy" AND (NOT body MATCHES "\tldp q" OR NOT body MATCHES "\tldr ${tail}")))
            message(FATAL_ERROR "missing paired loop or ${tail} tail in ${fn}\n${body}")
        endif()
    endforeach()
endforeach()
