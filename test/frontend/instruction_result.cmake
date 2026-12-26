# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
set(x86_64 -target x86_64-unknown-linux-gnu)
set(aarch64 -target aarch64-none-elf)
set(mips -mprofile=vr4300-o32)
set(powerpc -target powerpc-none-eabi)
file(WRITE compare.x "global void f() { $::_nop() < $::_nop(); }\n")
foreach(level O0 O2)
    execute_process(COMMAND "${CC}" ${${TEST_ARCH}} -${level} -S compare.x -o compare.s
                    RESULT_VARIABLE status ERROR_VARIABLE error)
    if(NOT status EQUAL 1 OR NOT error MATCHES "compare[.]x:1:29: error: comparison requires numeric or pointer operands"
       OR error MATCHES "could not lower")
        message(FATAL_ERROR "${level}: expected a diagnostic at the comparison\n${error}")
    endif()
endforeach()
