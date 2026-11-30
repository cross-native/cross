# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

foreach(variant enabled disabled)
    set(extra)
    if(variant STREQUAL "disabled")
        set(extra -fno-delayed-branch)
    endif()
    execute_process(COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 -fno-eval-calls
        ${extra} "${SOURCE}" -o "${OUTPUT}-${variant}.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}-${variant}.s" assembly)
    string(REGEX MATCH "\nguarded_direct:\n[^;]*[.]end guarded_direct" body "${assembly}")
    if(variant STREQUAL "enabled")
        if(NOT body MATCHES "\tsw\t[^\n]+\n\tjal\tupdate_cell\n\tmove\t")
            message(FATAL_ERROR "expected the independent argument copy in the call slot\n${body}")
        endif()
    elseif(NOT body MATCHES "\tjal\tupdate_cell\n\tnop\n")
        message(FATAL_ERROR "disabled call slot did not stay empty\n${body}")
    endif()
endforeach()
