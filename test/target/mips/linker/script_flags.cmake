# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
if(LINKER_TEST_SKIP)
    return()
endif()
file(WRITE "${OUTPUT}/input.s" [=[
.section .text.entry,"ax",@progbits
.globl _start
_start: nop
.section .sample.z,"a",@progbits
.byte 3
.section .sample.a,"a",@progbits
.byte 1
.section .sample.write,"aw",@progbits
.byte 4
.section .sample.string,"aMS",@progbits,1
.asciz "hi"
.section .sample.exec,"ax",@progbits
.byte 5
]=])
run_checked(assemble "${AS}" -target mips-unknown-elf "${OUTPUT}/input.s" -o "${OUTPUT}/input.o")
file(WRITE "${OUTPUT}/script.ld" [=[
ENTRY(_start)
SECTIONS {
 .text 0x10000 : { *(.text*) }
 .readonly : { KEEP(INPUT_SECTION_FLAGS (SHF_ALLOC & !SHF_WRITE & !SHF_STRINGS & !SHF_EXECINSTR) *(SORT_BY_NAME(.sample.*))) }
 .strings : { KEEP(INPUT_SECTION_FLAGS (SHF_MERGE & SHF_STRINGS) *(.sample.*)) }
 .writable : { KEEP(INPUT_SECTION_FLAGS (SHF_WRITE) *(.sample.*)) }
 .code : { KEEP(INPUT_SECTION_FLAGS (SHF_EXECINSTR) *(.sample.*)) }
 /DISCARD/ : { *(.reginfo .MIPS.abiflags) }
}
]=])
foreach(gc "" --gc-sections)
    run_checked(link "${LD}" ${gc} -T "${OUTPUT}/script.ld" "${OUTPUT}/input.o" -o "${OUTPUT}/cross.elf")
    section_hex("${OUTPUT}/cross.elf" .readonly bytes)
    if(NOT bytes STREQUAL "0103")
        message(FATAL_ERROR "flag filter or sorting failed: ${bytes}")
    endif()
    section_hex("${OUTPUT}/cross.elf" .strings bytes)
    if(NOT bytes STREQUAL "686900")
        message(FATAL_ERROR "mergeable string selection failed: ${bytes}")
    endif()
    if(GNU_LD)
        run_checked(reference "${GNU_LD}" ${gc} -T "${OUTPUT}/script.ld" "${OUTPUT}/input.o" -o "${OUTPUT}/gnu.elf")
        foreach(section .readonly .strings .writable .code)
            section_hex("${OUTPUT}/cross.elf" ${section} cross)
            section_hex("${OUTPUT}/gnu.elf" ${section} gnu)
            if(NOT cross STREQUAL gnu)
                message(FATAL_ERROR "${section} differs: ${cross} / ${gnu}")
            endif()
        endforeach()
    endif()
endforeach()
# Numeric masks also select all required bits and exclude any forbidden bit.
file(READ "${OUTPUT}/script.ld" script)
string(REPLACE "SHF_ALLOC & !SHF_WRITE & !SHF_STRINGS & !SHF_EXECINSTR" "0x2 & !045" numeric "${script}")
file(WRITE "${OUTPUT}/numeric.ld" "${numeric}")
run_checked(numeric "${LD}" -T "${OUTPUT}/numeric.ld" "${OUTPUT}/input.o" -o "${OUTPUT}/numeric.elf")
section_hex("${OUTPUT}/numeric.elf" .readonly bytes)
if(NOT bytes STREQUAL "0103")
    message(FATAL_ERROR "numeric mask failed: ${bytes}")
endif()
file(WRITE "${OUTPUT}/bad.ld" "SECTIONS { .text : { INPUT_SECTION_FLAGS(SHF_MISSPELLED) *(.text) } }")
run_failing(diagnostic "${LD}" -T "${OUTPUT}/bad.ld" "${OUTPUT}/input.o" -o "${OUTPUT}/bad.elf")
expect(diagnostic "${run_stderr}" "unrecognized INPUT_SECTION_FLAGS flag 'SHF_MISSPELLED'")
# A flag-qualified filename SORT composes with section sorting and KEEP.
foreach(letter z a)
    file(WRITE "${OUTPUT}/${letter}.s" ".section .ordered,\"a\",@progbits\n.ascii \"${letter}\"\n")
    run_checked(file-input "${AS}" -target mips-unknown-elf "${OUTPUT}/${letter}.s" -o "${OUTPUT}/${letter}.o")
endforeach()
file(WRITE "${OUTPUT}/files.ld" "ENTRY(_start) SECTIONS { .text 0x10000 : { *(.text*) } .ordered : { KEEP(INPUT_SECTION_FLAGS(SHF_ALLOC & !SHF_WRITE) SORT_BY_NAME(*)(SORT_BY_NAME(.ordered))) } }")
foreach(linker "${LD}" "${GNU_LD}")
    if(NOT linker)
        continue()
    endif()
    run_checked(file-sort "${linker}" -T "${OUTPUT}/files.ld" "${OUTPUT}/input.o" "${OUTPUT}/z.o" "${OUTPUT}/a.o" -o "${OUTPUT}/files.elf")
    section_hex("${OUTPUT}/files.elf" .ordered bytes)
    if(NOT bytes STREQUAL "617a")
        message(FATAL_ERROR "flag-qualified filename sorting failed: ${bytes}")
    endif()
endforeach()
