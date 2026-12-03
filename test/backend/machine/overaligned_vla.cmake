# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

execute_process(
    COMMAND "${CC}" -S -O2 "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE compile_stdout
    ERROR_VARIABLE compile_stderr
)
if(NOT status EQUAL 0)
    message(FATAL_ERROR
        "over-aligned VLA compilation failed\n"
        "${compile_stdout}\n${compile_stderr}")
endif()

file(READ "${OUTPUT}.s" assembly)
if(NOT assembly MATCHES "pushq[\t ]+%r1[2-5]" OR
   NOT assembly MATCHES "andq[\t ]+\\$-64,[\t ]+%rsp" OR
   NOT assembly MATCHES "movq[\t ]+%rsp,[\t ]+%rbp" OR
   NOT assembly MATCHES "call[\t ]+[^\r\n]*aligned_vla_callee" OR
   NOT assembly MATCHES "movq[\t ]+%r1[2-5],[\t ]+%rsp" OR
   NOT assembly MATCHES "popq[\t ]+%r1[2-5]")
    message(FATAL_ERROR
        "x86-64 did not retain an aligned fixed-frame base and VLA anchor\n"
        "${assembly}")
endif()

execute_process(
    COMMAND "${CC}" -c -O2 -target x86_64-unknown-linux-gnu
            "${SOURCE}" -o "${OUTPUT}.elf.o"
    RESULT_VARIABLE elf_status
    OUTPUT_VARIABLE elf_stdout
    ERROR_VARIABLE elf_stderr
)
if(NOT elf_status EQUAL 0)
    message(FATAL_ERROR
        "ELF over-aligned VLA object emission failed\n"
        "${elf_stdout}\n${elf_stderr}")
endif()

# A manual call uses the anchor as an argument. DWARF follows the existing
# saved anchor in the fixed frame across the call.
execute_process(
    COMMAND "${CC}" -c -O2 -g -target x86_64-unknown-linux-gnu
            "${SOURCE}" -o "${OUTPUT}.debug.o"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "debug over-aligned VLA compilation failed\n${error}")
endif()
find_program(LLVM_DWARFDUMP NAMES llvm-dwarfdump)
if(LLVM_DWARFDUMP)
    execute_process(COMMAND "${LLVM_DWARFDUMP}" --debug-frame "${OUTPUT}.debug.o"
                    RESULT_VARIABLE status OUTPUT_VARIABLE frames)
    if(NOT status EQUAL 0 OR NOT frames MATCHES
       "DW_CFA_def_cfa_expression: DW_OP_bregx RBP[+][0-9]+, DW_OP_deref, DW_OP_consts [+][0-9]+, DW_OP_plus")
        message(FATAL_ERROR "missing the CFA rule for the saved VLA anchor\n${frames}")
    endif()
endif()
find_program(LLVM_OBJCOPY NAMES llvm-objcopy)
if(LLVM_OBJCOPY)
    foreach(mode elf debug)
        execute_process(COMMAND "${LLVM_OBJCOPY}" --dump-section ".text=${OUTPUT}.${mode}.text"
                        "${OUTPUT}.${mode}.o" RESULT_VARIABLE status)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "cannot read the .text of ${OUTPUT}.${mode}.o")
        endif()
    endforeach()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
                    "${OUTPUT}.elf.text" "${OUTPUT}.debug.text" RESULT_VARIABLE different)
    if(different)
        message(FATAL_ERROR "-g changed the over-aligned VLA instructions")
    endif()
endif()
