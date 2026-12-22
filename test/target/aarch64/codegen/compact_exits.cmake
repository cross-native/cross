# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Compiles SOURCE for AArch64 at the size and speed goals, checks shared
# frame exits, register branches, and constants formed where they are read,
# and runs each image.
cmake_minimum_required(VERSION 3.20)

set(directory "${OUTPUT}")
foreach(mode Os Oz O2 separate kept)
    set(FLAGS "-fcheck-machine-writes")
    set(OPT_LEVEL -${mode})
    if(mode STREQUAL "separate")
        set(OPT_LEVEL -Os)
        string(APPEND FLAGS " -fno-crossjumping -fno-compare-branch-fusion")
    elseif(mode STREQUAL "kept")
        set(OPT_LEVEL -O2)
        string(APPEND FLAGS " -fno-rematerialize")
    endif()
    separate_arguments(args NATIVE_COMMAND "${FLAGS}")
    set(OUTPUT "${directory}/${mode}")
    file(MAKE_DIRECTORY "${OUTPUT}")
    execute_process(COMMAND "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${args}
        -S "${SOURCE}" -o "${OUTPUT}/exits.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/exits.s" assembly)
    foreach(name exits early constants unless checked)
        string(REGEX MATCH "\n${name}:[^;]*[.]size ${name}," body "${assembly}")
        string(REGEX MATCHALL "\tret\n" ${name}_returns "${body}")
        list(LENGTH ${name}_returns ${name}_returns)
        set(${name} "${body}")
    endforeach()
    if(mode MATCHES "^O[sz]$")
        # The early return leaves without a frame and keeps its own word.
        if(NOT exits_returns EQUAL 1 OR NOT early_returns EQUAL 2 OR NOT unless MATCHES "\tcbn?z w0, ")
            message(FATAL_ERROR "${mode}: expected shared exits and a register branch\n${exits}\n${early}\n${unless}")
        endif()
    elseif(mode STREQUAL "O2")
        # Likely exits keep their own return; the two failures share one.
        if(exits_returns LESS 3 OR NOT checked_returns EQUAL 2)
            message(FATAL_ERROR "expected the rare exits to share a return\n${exits}\n${checked}")
        endif()
    elseif(mode STREQUAL "separate")
        if(exits_returns LESS 3 OR unless MATCHES "\tcbn?z ")
            message(FATAL_ERROR "expected separate exits and a comparison\n${exits}\n${unless}")
        endif()
    endif()
    if(NOT mode STREQUAL "kept" AND NOT constants MATCHES "\tmovz w0, #0x1\n")
        message(FATAL_ERROR "${mode}: expected the result to be formed at the return\n${constants}")
    endif()
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
endforeach()
