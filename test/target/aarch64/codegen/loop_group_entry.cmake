# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(directory "${OUTPUT}")
foreach(level O2 O3 Os Oz)
    set(OPT_LEVEL -${level})
    set(options -mtune=cortex-a57 -fcheck-machine-writes)
    set(OUTPUT "${directory}/${level}")
    file(MAKE_DIRECTORY "${OUTPUT}")
    execute_process(COMMAND "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${options}
        -S "${SOURCE}" -o "${OUTPUT}/walk.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/walk.s" assembly)
    string(REGEX MATCH "\ngroup_walk:[^;]*[.]size[ \t]+group_walk" body "${assembly}")
    if(NOT body)
        message(FATAL_ERROR "missing group_walk")
    endif()
    set(entry_guard "movz[ \t]+x[0-9]+, #0\n\tcbz[ \t]+x[0-9]+, ")
    set(flags_entry_guard "movz[ \t]+x[0-9]+, #0\n\tcmp[ \t]+x[0-9]+, x[0-9]+\n\tb[.]eq[ \t]")
    # The scheduler can fill a load delay with the increment. Allow the
    # remaining straight-line work before the latch, but no transfer.
    set(group_tail "(\t(ldr|and|eor|add)[ \t]+[^\n]+\n)*")
    set(cleanup_guard "add[ \t]+x[0-9]+, x[0-9]+, #4\n${group_tail}[^\n]*:\n\tcmp[^\n]+\n\tb[.]ne[^\n]+\n[^\n]*:\n\tcmp[^\n]+\n\tb[.]cs[ \t]")
    if(level MATCHES "^O[23]$")
        if(NOT body MATCHES "${entry_guard}" OR NOT body MATCHES "${cleanup_guard}")
            message(FATAL_ERROR "${level}: group entry and cleanup should fall through\n${body}")
        endif()
    elseif(body MATCHES "${entry_guard}" OR body MATCHES "${flags_entry_guard}" OR
           body MATCHES "${cleanup_guard}")
        message(FATAL_ERROR "${level}: size goal duplicated a group test\n${body}")
    endif()
    list(JOIN options " " FLAGS)
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
endforeach()
