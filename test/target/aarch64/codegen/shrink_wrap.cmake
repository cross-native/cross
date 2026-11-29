# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(FLAGS "-fno-ipa-ra -fno-omit-frame-pointer")
if(MODE STREQUAL unwind)
    string(APPEND FLAGS " -funwind-tables")
else()
    string(APPEND FLAGS " -g")
endif()
if(MODE STREQUAL disabled)
    string(APPEND FLAGS " -fno-shrink-wrap")
elseif(MODE STREQUAL whole)
    string(APPEND FLAGS " -fno-shrink-wrap-separate")
endif()
set(EXTRA_ASSEMBLY "${CMAKE_CURRENT_LIST_DIR}/shrink_wrap.s")
include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
separate_arguments(flags NATIVE_COMMAND "${FLAGS}")
run_checked(assembly "${CC}" -target aarch64-none-elf -O2 ${flags} -S "${SOURCE}"
            -o "${OUTPUT}/program.s")
file(READ "${OUTPUT}/program.s" assembly)

function(expect symbol pattern)
    string(FIND "${assembly}" "${symbol}:\n" start)
    string(FIND "${assembly}" ".size ${symbol}," end)
    if(start LESS 0 OR end LESS start)
        message(FATAL_ERROR "missing function ${symbol}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" "${start}" "${length}" body)
    if(NOT body MATCHES "${pattern}")
        message(FATAL_ERROR "${symbol} ${MODE} lacks expected placement. See ${OUTPUT}/program.s")
    endif()
endfunction()

if(MODE MATCHES "^(separate|whole)$")
    # The fast branch returns before the frame record is saved.
    expect(sw_early "cbnz[^\n]*\n[^;]*\tret\n[^;]*\tstp x29, x30")
else()
    expect(sw_early "sw_early:\n[^;]*\tstp x29, x30[^;]*\tcbnz")
endif()

if(MODE STREQUAL separate)
    # The fast return skips the pair. The cold block saves both halves at
    # one PC and restores both before it leaves.
    expect(sw_select "\tret\n[^;]*\tstp x23, x24[^\n]*\n\\.cfi_offset 23, -16\n\\.cfi_offset 24, -8\n[^;]*\tldp x23, x24")
    # The backedge jumps to the body below the save, and only the loop
    # exit runs the restore.
    expect(sw_loop "\tret\n[^;]*\tstr x21, \\[sp, #32\\]\n[^;]*(\\.Lcross[^\n]*\\.bb\\.[0-9]+):\n[^;]*\tcbnz x19, \\.Lcross[^\n]*\.bb\.3\n[^;]*\tldr x21, \\[sp, #32\\]")
else()
    expect(sw_select "sw_select:\n[^;]*\tstp x23, x24[^;]*\tcbnz")
endif()

if(MODE MATCHES "^(separate|unwind)$" AND QEMU)
    find_program(LLVM_DWARFDUMP NAMES llvm-dwarfdump REQUIRED)
    execute_process(COMMAND "${LLVM_DWARFDUMP}" --eh-frame "${OUTPUT}/program.o"
                    RESULT_VARIABLE status OUTPUT_VARIABLE frame
                    ERROR_VARIABLE err)
    file(WRITE "${OUTPUT}/frame.txt" "${frame}")
    if(NOT status EQUAL 0 OR NOT frame MATCHES
       "DW_CFA_offset: W23 -16\n  DW_CFA_offset: W24 -8" OR NOT frame MATCHES
       "DW_CFA_restore: W23\n  DW_CFA_restore: W24")
        message(FATAL_ERROR "missing paired CFI in ${OUTPUT}/frame.txt: ${err}")
    endif()
endif()
