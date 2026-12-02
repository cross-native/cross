# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
if(LINKER_TEST_SKIP)
    return()
endif()

file(WRITE "${OUTPUT}/r6.ld" "ENTRY(start)\nSECTIONS { .text 0x400000 : { *(.text) } }\n")
file(WRITE "${OUTPUT}/all.s" [=[
.set noreorder
.text
.globl start
start:
    beqzc $4, dest
    ldpc $5, dest-8
    bc start
    lwpc $6, dest+4
    auipc $7, %pcrel_hi(dest+0x7ff8)
    nop
    addiu $7, $7, %pcrel_lo(dest+0x8000)
]=])
foreach(abi 32 64)
    foreach(order big little)
        set(triple mips64)
        set(endian -EB)
        if(order STREQUAL little)
            set(triple mips64el)
            set(endian -EL)
        endif()
        set(base "${OUTPUT}/${abi}-${order}")
        set(gnu_flags ${endian} --oformat=elf${abi}-${order}mips)
        run_checked(assemble "${AS}" -target ${triple}-unknown-elf -march=mips64r6 -mabi=${abi}
                    "${OUTPUT}/all.s" -o "${base}.o")
        set(args -T "${OUTPUT}/r6.ld" --defsym dest=0x400020 "${base}.o")
        run_checked(link "${LD}" ${args} -o "${base}.elf")
        section_words("${base}.elf" .text ${order} words)
        list(SUBLIST words 0 7 fields)
        if(NOT fields STREQUAL "d8800007;ecb80003;cbfffffd;ecc80006;ecfe0001;00000000;24e78008")
            message(FATAL_ERROR "incorrect linked fields: ${fields}")
        endif()
        run_checked(partial "${LD}" -r "${base}.o" -o "${base}-partial.o")
        run_checked(relink "${LD}" -T "${OUTPUT}/r6.ld" --defsym dest=0x400020
                    "${base}-partial.o" -o "${base}-partial.elf")
        section_hex("${base}.elf" .text direct)
        section_hex("${base}-partial.elf" .text relink)
        if(NOT direct STREQUAL relink)
            message(FATAL_ERROR "${abi} ${order}: partial link changed the result")
        endif()
        if(GNU_LD)
            run_checked(reference "${GNU_LD}" ${gnu_flags} ${args} -o "${base}-gnu.elf")
            section_hex("${base}.elf" .text cross)
            section_hex("${base}-gnu.elf" .text gnu)
            if(NOT cross STREQUAL gnu)
                message(FATAL_ERROR "${abi} ${order}: linked .text differs from GNU ld")
            endif()
        endif()
    endforeach()
endforeach()

# Minimum, maximum, both overflows, and target misalignment. The branch
# relocations carry a -4 addend that the PC-relative loads do not.
foreach(case "beqzc $4, dest;23;4;4" "bc dest;28;4;4" "ldpc $5, dest;21;8;0" "lwpc $6, dest;21;4;0")
    list(GET case 0 instruction)
    list(GET case 1 width)
    list(GET case 2 align)
    list(GET case 3 bias)
    file(WRITE "${OUTPUT}/one.s" ".set noreorder\n.text\n.globl start\nstart:\n ${instruction}\n")
    run_checked(assemble "${AS}" -target mips64-unknown-elf -march=mips64r6 -mabi=64
                "${OUTPUT}/one.s" -o "${OUTPUT}/one.o")
    math(EXPR limit "1 << (${width} - 1)")
    foreach(delta "-${limit}" "${limit}-${align}" "-${limit}-${align}" "${limit}" "1")
        math(EXPR dest "0x400000 + ${bias} + (${delta})" OUTPUT_FORMAT HEXADECIMAL)
        set(args -T "${OUTPUT}/r6.ld" --defsym dest=${dest} "${OUTPUT}/one.o" -o "${OUTPUT}/one.elf")
        if(delta STREQUAL "-${limit}" OR delta STREQUAL "${limit}-${align}")
            run_checked(boundary "${LD}" ${args})
            if(GNU_LD)
                run_checked(reference "${GNU_LD}" -EB --oformat=elf64-bigmips ${args})
            endif()
        else()
            run_failing(invalid "${LD}" ${args})
            expect(invalid "${run_stderr}" "R_MIPS_PC.*(out of range|aligned)")
            if(GNU_LD)
                run_failing(reference "${GNU_LD}" -EB --oformat=elf64-bigmips ${args})
            endif()
        endif()
    endforeach()
endforeach()

# The signed high and low halves of AUIPC plus ADDIU cover an
# ELF64 interval centered around the rounded high half.
file(WRITE "${OUTPUT}/pair.s" [=[
.text
.globl start
start:
    auipc $7, %pcrel_hi(dest)
    addiu $7, $7, %pcrel_lo(dest+4)
]=])
file(WRITE "${OUTPUT}/pair.ld" "ENTRY(start)\nSECTIONS { .text 0x100400000 : { *(.text) } }\n")
run_checked(pair "${AS}" -target mips64-unknown-elf -march=mips64r6 -mabi=64
            "${OUTPUT}/pair.s" -o "${OUTPUT}/pair.o")
foreach(delta -0x80008000 0x7fff7fff -0x80008001 0x7fff8000)
    math(EXPR dest "0x100400000 + (${delta})" OUTPUT_FORMAT HEXADECIMAL)
    set(args -T "${OUTPUT}/pair.ld" --defsym dest=${dest} "${OUTPUT}/pair.o" -o "${OUTPUT}/pair.elf")
    if(delta STREQUAL "-0x80008000" OR delta STREQUAL "0x7fff7fff")
        run_checked(pair-boundary "${LD}" ${args})
    else()
        run_failing(pair-overflow "${LD}" ${args})
        expect(pair-overflow "${run_stderr}" "R_MIPS_PCHI16.*out of range")
    endif()
endforeach()

# Both members of the R6 ISA family can contribute to one o32 link.
file(WRITE "${OUTPUT}/first.s" ".text\n.globl start\nstart: lwpc $2, dest\n")
file(WRITE "${OUTPUT}/second.s" ".text\n.globl dest\ndest: nop\n")
run_checked(mips32r6 "${AS}" -target mips-unknown-elf -march=mips32r6
            "${OUTPUT}/first.s" -o "${OUTPUT}/first.o")
run_checked(mips64r6 "${AS}" -target mips-unknown-elf -march=mips64r6
            "${OUTPUT}/second.s" -o "${OUTPUT}/second.o")
foreach(first first second)
    if(first STREQUAL "first")
        set(second second)
    else()
        set(second first)
    endif()
    set(args -T "${OUTPUT}/r6.ld" "${OUTPUT}/${first}.o" "${OUTPUT}/${second}.o")
    run_checked(mixed "${LD}" ${args} -o "${OUTPUT}/mixed.elf")
    run_checked(flags "${LLVM_READELF}" -h "${OUTPUT}/mixed.elf")
    expect(flags "${run_stdout}" "mips64r6")
    if(GNU_LD)
        run_checked(reference "${GNU_LD}" -EB ${args} -o "${OUTPUT}/mixed-gnu.elf")
        section_hex("${OUTPUT}/mixed.elf" .text cross)
        section_hex("${OUTPUT}/mixed-gnu.elf" .text gnu)
        if(NOT cross STREQUAL gnu)
            message(FATAL_ERROR "mixed R6 objects: linked .text differs from GNU ld")
        endif()
    endif()
endforeach()
