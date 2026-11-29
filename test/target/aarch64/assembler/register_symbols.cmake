# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")
execute_process(COMMAND "${CC}" -S -target aarch64-none-elf -O2 "${SOURCE}"
    -o "${OUTPUT}/symbols.s" COMMAND_ERROR_IS_FATAL ANY)
file(READ "${OUTPUT}/symbols.s" assembly)
foreach(symbol S0 x31 V0 d8 eq)
    if(NOT assembly MATCHES "adrp[\t ]+x[0-9]+,[\t ]+\"${symbol}\"" OR
       NOT assembly MATCHES ":lo12:\"${symbol}\"")
        message(FATAL_ERROR "the address of ${symbol} needs a quoted symbol operand")
    endif()
endforeach()
if(NOT assembly MATCHES "bl[\t ]+\"LR\"")
    message(FATAL_ERROR "the call needs a quoted symbol operand")
endif()
execute_process(COMMAND "${AS}" -target aarch64-none-elf "${OUTPUT}/symbols.s"
    -o "${OUTPUT}/cross.o" COMMAND_ERROR_IS_FATAL ANY)
find_program(GNU_AS NAMES aarch64-linux-gnu-as aarch64-none-elf-as)
if(GNU_AS)
    execute_process(COMMAND "${GNU_AS}" "${OUTPUT}/symbols.s"
        -o "${OUTPUT}/gnu.o" COMMAND_ERROR_IS_FATAL ANY)
endif()
find_program(LLVM_MC NAMES llvm-mc)
if(LLVM_MC)
    execute_process(COMMAND "${LLVM_MC}" --triple=aarch64 --filetype=obj
        "${OUTPUT}/symbols.s" -o "${OUTPUT}/llvm.o" COMMAND_ERROR_IS_FATAL ANY)
endif()
include("${CMAKE_CURRENT_LIST_DIR}/../codegen/runtime.cmake")
