# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(dir "${CMAKE_CURRENT_LIST_DIR}")
file(WRITE "${OUTPUT}.exports" "test_entry\nmeasure\n")
set(flags -O2 -fno-eval-calls -fwhole-program -fwhole-program-exports=${OUTPUT}.exports)
if(MARK_DEFINITION)
    list(APPEND flags -DMARK_DEFINITION)
endif()
foreach(arch mips mipsel)
    execute_process(COMMAND "${CC}" -target ${arch}-unknown-elf -march=vr4300 -mabi=o32
        ${flags} -S "${dir}/twice.x" "${dir}/reenter.x" -o -
        OUTPUT_VARIABLE asm COMMAND_ERROR_IS_FATAL ANY)
    if(NOT asm MATCHES "\tjal\tcapture\n" OR
       NOT asm MATCHES "\taddu\t[$]v0,[$]s[0-7],[$]s[0-7]")
        message(FATAL_ERROR "Expected two preserved operands on resumption\n${asm}")
    endif()
endforeach()

set(SOURCE "${dir}/reenter.x")
set(CC_FLAGS ${flags} "${dir}/twice.x")
set(MIPS_CPUS vr4300)
set(EXPECTED P)
include("${dir}/../../language/semantics/mips.cmake")
