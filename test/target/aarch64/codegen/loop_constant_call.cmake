# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(directory "${OUTPUT}")
foreach(level Os Oz)
    set(OPT_LEVEL -${level})
    foreach(mode enabled disabled)
        set(options -fcheck-machine-writes)
        if(mode STREQUAL "disabled")
            list(APPEND options -fno-move-loop-invariants)
        endif()
        set(OUTPUT "${directory}/${level}-${mode}")
        file(MAKE_DIRECTORY "${OUTPUT}")
        execute_process(COMMAND "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${options}
            -S "${SOURCE}" -o "${OUTPUT}/loop.s" COMMAND_ERROR_IS_FATAL ANY)
        file(READ "${OUTPUT}/loop.s" assembly)
        string(REGEX MATCH "\nfold:[^;]*[.]size[ \t]+fold" body "${assembly}")
        string(FIND "${body}" "\tbl " call)
        string(REGEX MATCH "mov[zk][ \t]+w[0-9]+, #0x12, lsl #16" formation "${body}")
        string(FIND "${body}" "${formation}" multiplier)
        if(call LESS 0 OR NOT formation OR
           (mode STREQUAL "enabled" AND multiplier GREATER call) OR
           (mode STREQUAL "disabled" AND multiplier LESS call))
            message(FATAL_ERROR "${level} ${mode}: unexpected loop constant placement\n${body}")
        endif()
        list(JOIN options " " FLAGS)
        include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
    endforeach()
endforeach()
