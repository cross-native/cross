# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Which guarded loads of test/middle/speculated_alignment.x leave their loops
# or their branches. Counts loads on cyclic paths.

cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../support/assembly_loop.cmake")

foreach(required CC SOURCE OUTPUT PYTHON)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -fno-eval-calls ${ARGN} "${SOURCE}" -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body name symbol variable)
    file(READ "${OUTPUT}-${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${variable} "${body}" PARENT_SCOPE)
endfunction()

# Each SYMBOL of output NAME, compiled for ARCH, reads memory in its loop
# EXPECTED times.
function(expect_loop_loads name arch expected)
    if(arch STREQUAL "x86")
        set(load "\t[a-z]+\t[^,\n(]*\\(%[^)\n]*\\),")
    elseif(arch STREQUAL "aarch64")
        set(load "\tldu?r[ \t]")
    else()
        set(load "\tlw\t")
    endif()
    foreach(symbol IN LISTS ARGN)
        assembly_loop("${OUTPUT}-${name}.s" ${symbol} ${arch} loop)
        string(REGEX MATCHALL "${load}" matches "${loop}")
        list(LENGTH matches count)
        if(NOT count EQUAL expected)
            function_body(${name} ${symbol} body)
            message(FATAL_ERROR "${name} ${symbol}: ${count} loads in the loop, "
                                "expected ${expected}\n${loop}\nfunction:\n${body}")
        endif()
    endforeach()
endfunction()

# select_words of output NAME reads its word on both paths and selects with
# an instruction that matches SELECT; select_bytes branches around its read.
function(expect_selects name select)
    function_body(${name} select_words words)
    if(NOT words MATCHES "${select}")
        message(FATAL_ERROR "${name}: the aligned read was not if-converted\n${words}")
    endif()
    function_body(${name} select_bytes bytes)
    if(bytes MATCHES "${select}")
        message(FATAL_ERROR "${name}: a misaligned read runs on both paths\n${bytes}")
    endif()
endfunction()

if(TEST_ARCH STREQUAL "x86_64")
    compile(x86 -O2 -target x86_64-unknown-linux-gnu)
elseif(TEST_ARCH STREQUAL "aarch64")
    compile(aarch64 -O2 -target aarch64-none-elf -mstrict-align)
    compile(aarch64_O3 -O3 -target aarch64-none-elf -mstrict-align)
elseif(TEST_ARCH STREQUAL "mips")
    compile(mips -O2 -mprofile=vr4300-o32)
    compile(mips_no_pre -O2 -mprofile=vr4300-o32 -fno-tree-pre)
    compile(mips32r2_O3 -O3 -target mips-unknown-elf -march=mips32r2)
endif()

# The aligned words leave their loops; the other reads stay behind their
# guards.
set(architectures_x86_64 x86)
set(architectures_aarch64 aarch64)
set(architectures_mips mips)
foreach(arch IN LISTS architectures_${TEST_ARCH})
    expect_loop_loads(${arch} ${arch} 0 pre_aligned licm_aligned)
    expect_loop_loads(${arch} ${arch} 1 pre_misaligned pre_bytes licm_misaligned licm_bytes)
endforeach()
if(TEST_ARCH STREQUAL "mips")
    # Without -ftree-pre the store keeps pre_aligned's read in its loop, and
    # loop-invariant motion alone moves licm_aligned's.
    expect_loop_loads(mips_no_pre mips 0 licm_aligned)
    expect_loop_loads(mips_no_pre mips 1 pre_aligned licm_misaligned licm_bytes)
    expect_selects(mips32r2_O3 "movn")
elseif(TEST_ARCH STREQUAL "x86_64")
    expect_selects(x86 "\tcmov")
elseif(TEST_ARCH STREQUAL "aarch64")
    expect_selects(aarch64_O3 "\tcsel")
endif()
