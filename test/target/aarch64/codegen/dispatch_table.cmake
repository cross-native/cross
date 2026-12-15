# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(directory "${OUTPUT}")
file(MAKE_DIRECTORY "${directory}")
set(CALLEE_SOURCE "${directory}/take.x")
file(WRITE "${CALLEE_SOURCE}" "global u32 take(u32 x) { return x + 10u32; }\n")
foreach(mode enabled expensive disabled large Os Oz)
    set(OPT_LEVEL -O2)
    set(OUTPUT "${directory}/${mode}")
    file(MAKE_DIRECTORY "${OUTPUT}")
    set(options -fcheck-machine-writes)
    if(mode STREQUAL expensive)
        set(model "${OUTPUT}/split.xm")
        file(WRITE "${model}" "cpu \"priced\" {
            architecture = \"aarch64\";
            inherits = \"generic\";
            instruction \"ldr\" { latency = 32; }
        }\n")
        list(APPEND options "--model=${model}" -mtune=priced)
    elseif(mode STREQUAL disabled)
        list(APPEND options -fno-move-loop-invariants)
    elseif(mode STREQUAL large)
        list(APPEND options -mcmodel=large)
    elseif(mode MATCHES "^O")
        set(OPT_LEVEL -${mode})
    endif()
    execute_process(COMMAND "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${options}
        -S "${SOURCE}" -o "${OUTPUT}/loop.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/loop.s" assembly)
    string(REGEX MATCH "\nloop:[^;]*[.]size[ \t]+loop" body "${assembly}")
    if(OPT_LEVEL STREQUAL "-O2")
        string(FIND "${body}" ".jump.table.0" table)
        string(FIND "${body}" "ldr w" fetch)
        if(table LESS 0 OR fetch LESS 0 OR
           (mode MATCHES "^(enabled|large)$" AND table GREATER fetch) OR
           (mode MATCHES "^(disabled|expensive)$" AND table LESS fetch))
            message(FATAL_ERROR "Unexpected placement in ${mode}\n${body}")
        endif()
    endif()
    list(JOIN options " " FLAGS)
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
endforeach()
