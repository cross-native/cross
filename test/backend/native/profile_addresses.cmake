# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
find_program(READELF llvm-readelf REQUIRED)
set(x86_64 -target x86_64-unknown-linux-gnu)
set(aarch64 -target aarch64-none-elf)
set(mips -mprofile=vr4300-o32)
set(arm -target arm-linux-gnueabihf)
set(powerpc -target powerpc-none-eabi)
execute_process(COMMAND "${CC}" ${${TEST_ARCH}} -O2 -g -ffunction-sections
    -fno-eval-calls "-fprofile-sample-use=${PROFILE}" -c "${SOURCE}" -o profile.o
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "sample profile object failed: ${error}")
endif()
execute_process(COMMAND "${READELF}" -Wr profile.o OUTPUT_VARIABLE relocations
                COMMAND_ERROR_IS_FATAL ANY)
if(NOT relocations MATCHES "Relocation section '[.]rela?[.]debug_cross_block_profile'")
    message(FATAL_ERROR "missing profile addresses: ${relocations}")
endif()
string(REPLACE "Symbol's" "Symbol" relocations "${relocations}")
string(REGEX MATCH "Relocation section '[.]rela?[.]debug_line'[^']*" lines "${relocations}")
if(NOT lines MATCHES "[.]text" OR lines MATCHES "debug_cross_block_profile")
    message(FATAL_ERROR "line rows must describe instructions: ${lines}")
endif()
