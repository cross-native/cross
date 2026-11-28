# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
if(LINKER_TEST_SKIP)
    return()
endif()
set(assemblers cross mc)
if(GNU_AS)
    list(APPEND assemblers gnu)
endif()
foreach(assembler IN LISTS assemblers)
    set(object "${OUTPUT}/${assembler}.o")
    assemble(${assembler} "${CMAKE_CURRENT_LIST_DIR}/prel16.s" "${object}")
    run_checked("read ${assembler} relocations" "${LLVM_READELF}" -rW "${object}")
    expect("${assembler} relocations" "${run_stdout}"
        "0000000000000000[^\n]*R_AARCH64_PREL16[^\n]*far [+] 0"
        "0000000000000004[^\n]*R_AARCH64_PREL16[^\n]*far [+] 4")
endforeach()

foreach(displacement 32767 -32768 32768 -32769)
    math(EXPR far "0x20000 + ${displacement}" OUTPUT_FORMAT HEXADECIMAL)
    set(script "${OUTPUT}/${displacement}.ld")
    file(WRITE "${script}" "ENTRY(refs)\nSECTIONS {
        .refs 0x20000 : { *(.refs) }
        .far ${far} : { *(.far) }
    }\n")
    if(displacement LESS -32768 OR displacement GREATER 32767)
        run_failing("PREL16 at ${displacement}" "${LD}" -T "${script}"
            "${OUTPUT}/cross.o" -o "${OUTPUT}/overflow.elf")
        expect("PREL16 overflow" "${run_stderr}"
            "R_AARCH64_PREL16 against 'far' out of range: ${displacement}")
        if(GNU_LD)
            run_failing("GNU PREL16 at ${displacement}" "${GNU_LD}" -T "${script}"
                "${OUTPUT}/cross.o" -o "${OUTPUT}/overflow-gnu.elf")
            expect("GNU PREL16 overflow" "${run_stderr}" "R_AARCH64_PREL16")
        endif()
        continue()
    endif()
    foreach(assembler IN LISTS assemblers)
        run_checked("link ${assembler} PREL16" "${LD}" -T "${script}"
            "${OUTPUT}/${assembler}.o" -o "${OUTPUT}/${assembler}.elf")
        if(NOT assembler STREQUAL cross)
            same_images("${assembler} PREL16" "${OUTPUT}/cross.elf" "${OUTPUT}/${assembler}.elf")
        endif()
    endforeach()
    run_checked("read PREL16 bytes" "${LLVM_READELF}" -x .refs "${OUTPUT}/cross.elf")
    if(displacement EQUAL 32767)
        expect("positive PREL16" "${run_stdout}" "ff7f5713 ff7f6824")
    else()
        expect("negative PREL16" "${run_stdout}" "00805713 00806824")
    endif()
    if(GNU_LD)
        run_checked("GNU ld PREL16" "${GNU_LD}" -T "${script}" "${OUTPUT}/cross.o"
            -o "${OUTPUT}/gnu-ld.elf")
        same_images("GNU ld PREL16" "${OUTPUT}/cross.elf" "${OUTPUT}/gnu-ld.elf" .refs .far)
    endif()
endforeach()
