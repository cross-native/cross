# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(flags "-mprofile=r3000-o32" "-target mipsel-unknown-elf -march=r3000 -mabi=o32"
              "-target mips-unknown-elf -march=mips32r2 -mabi=o32" "-mprofile=psp-allegrex")
    separate_arguments(options NATIVE_COMMAND "${flags}")
    execute_process(COMMAND "${CC}" -S -O2 ${options} "${SOURCE}" -o "${OUTPUT}.s"
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${flags} failed: ${stderr}")
    endif()
    file(READ "${OUTPUT}.s" text)
    string(REGEX MATCH "\nmips_pair_add:\n.*\n[.]end[\t ]+mips_pair_add\n" code "${text}")
    if(NOT code MATCHES "[\t ]addu[\t ]" OR NOT code MATCHES "[\t ]sltu[\t ]" OR
       code MATCHES "[\t ](lw|sw|ld|sd|addiu)[\t ]|[(][$](sp|29)[)]")
        message(FATAL_ERROR "${flags}: doubleword add must use word registers without a frame\n${code}")
    endif()
    execute_process(COMMAND "${CC}" -S -O2 ${options} "${ATOMIC_SOURCE}" -o "${OUTPUT}.atomic.s"
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(status EQUAL 0 OR NOT stderr MATCHES "has no runtime-free atomic operation for u64")
        message(FATAL_ERROR "${flags}: wide atomic must be diagnosed: ${stderr}")
    endif()
endforeach()
