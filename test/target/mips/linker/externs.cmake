# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
if(LINKER_TEST_SKIP)
    return()
endif()
file(WRITE "${OUTPUT}/main.s" ".text\n.globl _start\n_start: nop\n")
file(WRITE "${OUTPUT}/main.ld" "EXTERN(ghost _start)\nENTRY(_start)\nSECTIONS { .text : { *(.text) } }\n")
run_checked("assemble" "${AS}" -target mips-unknown-elf "${OUTPUT}/main.s" -o "${OUTPUT}/main.o")
foreach(linker IN ITEMS LD GNU_LD)
    if(NOT ${linker})
        continue()
    endif()
    run_checked("link" "${${linker}}" --gc-sections -u other -T "${OUTPUT}/main.ld"
                "${OUTPUT}/main.o" -o "${OUTPUT}/${linker}.elf")
    run_checked("symbols" "${LLVM_READELF}" -sW "${OUTPUT}/${linker}.elf")
    foreach(name ghost other)
        expect("${name}" "${run_stdout}" "00000000 +0 NOTYPE +GLOBAL +DEFAULT +UND ${name}([\n]|$)")
    endforeach()
    expect("_start" "${run_stdout}" "GLOBAL +DEFAULT +[1-9][0-9]* _start")
endforeach()
