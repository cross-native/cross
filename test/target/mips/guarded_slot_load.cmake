# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(mode variable fixed)
    set(flags)
    if(mode STREQUAL "fixed")
        set(flags -DFIXED_INDEX)
    endif()
    # Keep the fixed read in the loop, where the slot filler sees it too.
    execute_process(COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 -mno-branch-likely
        -fno-tree-pre ${flags} "${SOURCE}" -o - OUTPUT_VARIABLE assembly COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCH "\ngather_float:\n[^;]*[.]end gather_float" fp "${assembly}")
    if(NOT fp MATCHES "\tlwc1\t[^\n]*%lo[(]float_cells" OR
       fp MATCHES "\tb(eq|ne)\t[^\n]+\n\tlwc1\t[^\n]*%lo[(]float_cells")
        message(FATAL_ERROR "floating indexed load must execute inside its guarded arm\n${fp}")
    endif()
    string(REGEX MATCH "\ngather:\n[^;]*[.]end gather" body "${assembly}")
    set(load "\tlw\t[^\n]*%lo[(]cells")
    if(NOT body MATCHES "${load}")
        message(FATAL_ERROR "${mode} lost the low-relocation test load")
    endif()
    if(body MATCHES "\tb(eq|ne)\t[^\n]+\n${load}")
        if(mode STREQUAL "variable")
            message(FATAL_ERROR "ordinary branch speculates an indexed load\n${body}")
        endif()
    elseif(mode STREQUAL "fixed")
        message(FATAL_ERROR "fixed in-bounds load should fill the ordinary slot\n${body}")
    endif()
endforeach()
