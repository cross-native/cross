# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

file(WRITE "${OUTPUT}.exports" "test_entry\nsnapshot\nincrement\n")
set(CC_FLAGS -O2 -fno-eval-calls -fwhole-program -fwhole-program-exports=${OUTPUT}.exports)
if(WORD_VIEWS)
    list(APPEND CC_FLAGS -DWORD_VIEWS)
endif()
foreach(arch mips mipsel)
    execute_process(COMMAND "${CC}" -target ${arch}-unknown-elf -march=vr4300 -mabi=o32
        ${CC_FLAGS} --print-call-interfaces -S "${SOURCE}" -o -
        OUTPUT_VARIABLE asm ERROR_VARIABLE interfaces COMMAND_ERROR_IS_FATAL ANY)
    foreach(fn relay transit)
        if(NOT interfaces MATCHES "_${fn}\tprivate\t[^\n]*kept=-\n")
            message(FATAL_ERROR "Unexpected preservation in ${fn}\n${interfaces}")
        endif()
    endforeach()
    if(asm MATCHES "\t(sd|ld)\t[$](s[0-7]|fp),")
        message(FATAL_ERROR "Unexpected doubleword saves\n${asm}")
    endif()
endforeach()
set(MIPS_CPUS vr4300)
set(EXPECTED P)
include("${CMAKE_CURRENT_LIST_DIR}/../../language/semantics/mips.cmake")
