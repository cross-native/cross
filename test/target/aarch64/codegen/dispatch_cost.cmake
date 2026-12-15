# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

# A table with holes needs 17 entries and seven instructions. At a
# ten-cycle tie keep the smaller ladder of nine pairs of instructions.
set(directory "${OUTPUT}")
foreach(mode faster tied disabled Os Oz)
    set(OPT_LEVEL -O2)
    set(OUTPUT "${directory}/${mode}")
    file(MAKE_DIRECTORY "${OUTPUT}")
    set(latency 3)
    set(options -fcheck-machine-writes)
    if(mode STREQUAL tied)
        set(latency 4)
    elseif(mode STREQUAL disabled)
        list(APPEND options -fno-jump-tables)
    elseif(mode MATCHES "^O")
        set(OPT_LEVEL -${mode})
    endif()
    set(model "${OUTPUT}/table.xm")
    file(WRITE "${model}" "cpu \"priced\" {
        architecture = \"aarch64\";
        inherits = \"generic\";
        instruction \"ldrsw\" { latency = ${latency}; }
    }\n")
    list(APPEND options "--model=${model}" -mtune=priced)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${options}
        -S "${SOURCE}" -o "${OUTPUT}/cost.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/cost.s" assembly)
    string(REGEX MATCH "\nsparse:[^;]*[.]size[ \t]+sparse" body "${assembly}")
    if(NOT body OR (mode STREQUAL faster AND NOT body MATCHES "ldrsw [^\n]+uxtw #2") OR
       (mode MATCHES "^(tied|disabled)$" AND body MATCHES "jump[.]table"))
        message(FATAL_ERROR "Unexpected dispatch in ${mode}\n${body}")
    endif()
    list(JOIN options " " FLAGS)
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
endforeach()
