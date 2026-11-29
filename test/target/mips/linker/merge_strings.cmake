# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
if(LINKER_TEST_SKIP)
    return()
endif()

file(WRITE "${OUTPUT}/first.s" [=[
.section .rodata.first.str1.4,"aMS",@progbits,1
.balign 4
.globl whole
whole: .asciz "abcdtail"
.section .rodata.first.str2.4,"aMS",@progbits,2
.balign 4
.globl wide
wide: .short 65,66,67,256,0
]=])
file(WRITE "${OUTPUT}/second.s" [=[
.section .rodata.second.str1.4,"aMS",@progbits,1
.balign 4
.globl duplicate
duplicate: .asciz "abcdtail"
.balign 4
.globl tail
tail: .asciz "tail"
.balign 4
.globl separate
separate: .asciz "ail"
.section .rodata.second.str2.4,"aMS",@progbits,2
.balign 4
.globl wide_tail
wide_tail: .short 67,256,0
]=])
foreach(part first second)
    run_checked(assemble "${AS}" -target mips-unknown-elf "${OUTPUT}/${part}.s" -o "${OUTPUT}/${part}.o")
    run_checked(headers "${LLVM_READELF}" -SW "${OUTPUT}/${part}.o")
    foreach(width 1 2)
        expect(headers "${run_stdout}" "[.]str${width}[.]4 +PROGBITS +[0-9a-f]+ +[0-9a-f]+ +[0-9a-f]+ +0${width} +AMS +0 +0 +4")
    endforeach()
endforeach()
file(WRITE "${OUTPUT}/pool.ld" [=[
SECTIONS {
 . = 0x10000;
 .strings : { INPUT_SECTION_FLAGS (SHF_MERGE & SHF_STRINGS) *(.rodata.*.str1.4) }
 .wide : { *(.rodata.*.str2.4) }
}
]=])
foreach(tool LD GNU_LD)
    if(NOT ${tool})
        continue()
    endif()
    set(image "${OUTPUT}/${tool}.elf")
    run_checked(link "${${tool}}" -T "${OUTPUT}/pool.ld" "${OUTPUT}/first.o" "${OUTPUT}/second.o" -o "${image}")
    foreach(symbol whole duplicate tail separate wide wide_tail)
        symbol_value("${image}" "${symbol}" ${symbol})
    endforeach()
    math(EXPR mismatch "(0x${whole} - 0x${duplicate}) | (0x${tail} - 0x${whole} - 4) | (0x${wide_tail} - 0x${wide} - 4) | (0x${separate} & 3)")
    if(mismatch)
        message(FATAL_ERROR "${tool} did not preserve aligned string addresses")
    endif()
    section_hex("${image}" .strings bytes)
    section_hex("${image}" .wide wide_bytes)
    if(NOT bytes STREQUAL "616263647461696c0000000061696c00" OR
       NOT wide_bytes STREQUAL "00410042004301000000")
        message(FATAL_ERROR "unexpected pool contents: ${bytes} / ${wide_bytes}")
    endif()
    if(tool STREQUAL "LD")
        set(reference "${bytes}")
    elseif(NOT bytes STREQUAL reference)
        message(FATAL_ERROR "GNU and Cross string pools differ: ${bytes} / ${reference}")
    endif()
endforeach()
