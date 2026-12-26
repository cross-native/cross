# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

# Exercise both the grouped and the remaining scalar loops when the
# whole-function unrolling trials run out of work.
set(SOURCE "${OUTPUT}.x")
string(REPEAT "    for (u32 i = 0; i < n; ++i) x = (x ^ i) * 33u32;\n" 192 loops)
file(WRITE "${SOURCE}"
    "[[noinline, runtime_only]] global u32 chain(u32 x, u32 n) {\n"
    "${loops}    return x;\n}\nglobal i32 test_entry() {\n")
foreach(n 0 1 3 4 5 17)
    set(x 31)
    foreach(loop RANGE 1 192)
        set(i 0)
        while(i LESS n)
            math(EXPR x "((${x} ^ ${i}) * 33) & 0xffffffff")
            math(EXPR i "${i} + 1")
        endwhile()
    endforeach()
    file(APPEND "${SOURCE}" "    if (chain(31, ${n}) != ${x}u32) return 1;\n")
endforeach()
file(APPEND "${SOURCE}" "    return 0;\n}\n")

set(CC_FLAGS -O2)
if(TEST_ARCH STREQUAL "mips")
    set(STARTUP "${CMAKE_CURRENT_LIST_DIR}/../support/mips_entry_start.s")
    set(MIPS_CPUS vr4300)
    set(MIPS_ENDIANS b)
    set(MIPS_SINGLE_CASE ON)
    set(EXPECTED P)
    include("${CMAKE_CURRENT_LIST_DIR}/../language/semantics/mips.cmake")
elseif(TEST_ARCH STREQUAL "aarch64")
    set(FLAGS "-O2 -Dtest_entry=test_main")
    include("${CMAKE_CURRENT_LIST_DIR}/../target/aarch64/codegen/runtime.cmake")
else()
    set(RUNNER "${CMAKE_CURRENT_LIST_DIR}/../support/native_entry.cpp")
    set(ENTRY test_entry)
    set(EXPECTED 0)
    include("${CMAKE_CURRENT_LIST_DIR}/../support/run_native.cmake")
endif()
