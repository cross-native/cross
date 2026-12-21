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

function(function_body symbol result)
    string(FIND "${assembly}" "${symbol}:\n" start)
    string(FIND "${assembly}" ".size ${symbol}," end)
    if(start LESS 0 OR end LESS start)
        message(FATAL_ERROR "missing function ${symbol}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" "${start}" "${length}" body)
    set("${result}" "${body}" PARENT_SCOPE)
endfunction()

function(expect symbol pattern)
    function_body("${symbol}" body)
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

# Scheduling can put common in x22 or x24. The other pair must be
# saved only on the cold path, with both CFI offsets at the same PC.
set(first 23)
set(offset -16)
if(MODE STREQUAL separate)
    function_body(sw_select select)
    if(select MATCHES "\tret\n[^;]*\tstp x21, x22,")
        set(first 21)
        set(offset -32)
    endif()
endif()
math(EXPR second "${first} + 1")
math(EXPR next_offset "${offset} + 8")
if(MODE STREQUAL separate)
    string(FIND "${select}" "\tret\n" fast_return)
    string(FIND "${select}" "\tstp x${first}, x${second}," save)
    if(fast_return LESS 0 OR save LESS fast_return)
        message(FATAL_ERROR "sw_select fast path did not skip the save")
    endif()
    expect(sw_select "\tstp x${first}, x${second}[^\n]*\n\\.cfi_offset ${first}, ${offset}\n\\.cfi_offset ${second}, ${next_offset}\n[^;]*\tldp x${first}, x${second}")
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
       "DW_CFA_offset: W${first} ${offset}\n  DW_CFA_offset: W${second} ${next_offset}" OR NOT frame MATCHES
       "DW_CFA_restore: W${first}\n  DW_CFA_restore: W${second}")
        message(FATAL_ERROR "missing paired CFI in ${OUTPUT}/frame.txt: ${err}")
    endif()
endif()
