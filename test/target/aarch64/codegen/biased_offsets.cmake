# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(directory "${OUTPUT}")
foreach(mode enabled no_motion no_cse no_combine strict Os Oz)
    set(OPT_LEVEL -O2)
    set(options -fcheck-machine-writes)
    if(mode STREQUAL no_motion)
        list(APPEND options -fno-move-loop-invariants)
    elseif(mode STREQUAL no_cse)
        list(APPEND options -fno-machine-cse)
    elseif(mode STREQUAL no_combine)
        list(APPEND options -fno-combine-addresses)
    elseif(mode STREQUAL strict)
        list(APPEND options -mstrict-align)
    elseif(mode MATCHES "^O")
        set(OPT_LEVEL -${mode})
    endif()
    set(OUTPUT "${directory}/${mode}")
    file(MAKE_DIRECTORY "${OUTPUT}")
    execute_process(COMMAND "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${options}
        -S "${SOURCE}" -o "${OUTPUT}/offsets.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/offsets.s" assembly)
    foreach(name write_fields read_fields update publish negative)
        string(REGEX MATCH "\n${name}:[^;]*[.]size[ \t]+${name}" ${name} "${assembly}")
    endforeach()
    if(mode STREQUAL enabled OR mode STREQUAL no_cse OR mode STREQUAL no_combine)
        string(REGEX MATCHALL "add x[0-9]+, x[0-9]+, #73728" bases "${write_fields}")
        list(LENGTH bases count)
        if((mode STREQUAL enabled AND NOT count EQUAL 1) OR
           (mode STREQUAL no_cse AND count LESS 2) OR
           (mode STREQUAL no_combine AND NOT write_fields MATCHES "movk "))
            message(FATAL_ERROR "${mode} unexpected base sharing\n${write_fields}")
        endif()
    endif()
    if(mode STREQUAL enabled)
        if(NOT write_fields MATCHES "sturb .*#-256" OR NOT write_fields MATCHES "#3839" OR
           NOT write_fields MATCHES "stp q" OR NOT write_fields MATCHES "stp w" OR
           NOT read_fields MATCHES "ldp q" OR NOT read_fields MATCHES "ldp w" OR
           NOT negative MATCHES "sub x[0-9]+, x[0-9]+, #65536" OR NOT negative MATCHES "stp w")
            message(FATAL_ERROR "Missing displacements or pairs\n${write_fields}${read_fields}${negative}")
        endif()
        if(update MATCHES "ldp |stp " OR NOT publish MATCHES "stlr .*ldar ")
            message(FATAL_ERROR "Unexpected volatile or atomic transfers\n${update}${publish}")
        endif()
    endif()
    if(mode STREQUAL enabled OR mode STREQUAL no_motion)
        string(FIND "${update}" "#73728" base)
        string(FIND "${update}" "cbz " guard)
        if(base LESS 0 OR guard LESS 0 OR
           (mode STREQUAL enabled AND base GREATER guard) OR
           (mode STREQUAL no_motion AND base LESS guard))
            message(FATAL_ERROR "${mode} unexpected loop base placement\n${update}")
        endif()
    endif()
    list(JOIN options " " FLAGS)
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
endforeach()
