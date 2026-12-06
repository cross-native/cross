# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

# Leave room for two constants in the loop alongside its live values.
set(pressure)
foreach(range "8;15" "19;28")
    list(GET range 0 first)
    list(GET range 1 last)
    foreach(reg RANGE ${first} ${last})
        list(APPEND pressure -ffixed-x${reg})
    endforeach()
endforeach()

file(MAKE_DIRECTORY "${OUTPUT}")
set(directory "${OUTPUT}")
foreach(mode enabled disabled)
    set(options ${pressure} -fcheck-machine-writes)
    if(mode STREQUAL "disabled")
        list(APPEND options -fno-move-loop-invariants)
    endif()
    set(OUTPUT "${directory}/${mode}")
    file(MAKE_DIRECTORY "${OUTPUT}")
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 ${options}
        -S "${SOURCE}" -o "${OUTPUT}/loop.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/loop.s" assembly)
    string(REGEX MATCH "\nloop_priority:[^;]*[.]size[ \t]+loop_priority" body "${assembly}")
    string(FIND "${body}" "\tldr w" first_load)
    string(FIND "${body}" "#0x7\n" hot)
    string(FIND "${body}" "#0x83\n" cold)
    if(first_load LESS 0 OR hot LESS 0 OR cold LESS first_load OR
       (mode STREQUAL "enabled" AND hot GREATER first_load) OR
       (mode STREQUAL "disabled" AND hot LESS first_load))
        message(FATAL_ERROR "${mode}: unexpected loop constant placement\n${body}")
    endif()
    list(JOIN options " " FLAGS)
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
endforeach()
