# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The constant-trip loop of address_offsets.x steps a pointer to the end of
# its array, and no test before the loop compares the start with the end:
# fill has one conditional branch on AArch64, VR4300 o32, and n64.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(check name pattern)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls ${ARGN} "${SOURCE}"
                -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}.${name}.s" assembly)
    string(REGEX MATCH "\n[_a-z0-9]*_fill:\n" label "${assembly}")
    if(label STREQUAL "")
        message(FATAL_ERROR "${name}: no function fill")
    endif()
    string(FIND "${assembly}" "${label}" begin)
    string(SUBSTRING "${assembly}" ${begin} -1 rest)
    string(REGEX MATCH "\n\\.(size|end) " finish "${rest}")
    string(FIND "${rest}" "${finish}" end)
    string(SUBSTRING "${rest}" 0 ${end} body)
    string(REGEX MATCHALL "\t${pattern}" branches "${body}")
    list(LENGTH branches count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "${name}: fill has ${count} conditional branches\n${body}")
    endif()
endfunction()

if(TEST_ARCH STREQUAL "aarch64")
    check(a64 "(b\\.[a-z]+|cbn?z|tbn?z) " -target aarch64-none-elf)
elseif(TEST_ARCH STREQUAL "mips")
    set(mips_branch "(beq|bne|blez|bgtz|bltz|bgez)l?\t")
    check(o32 "${mips_branch}" -target mips-unknown-elf -march=vr4300 -mabi=32)
    check(n64 "${mips_branch}" -target mips64-unknown-elf -march=vr4300 -mabi=n64)
endif()
