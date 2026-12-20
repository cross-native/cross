# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# On x86-64 and AArch64, whose addressing scales an index by 1, 2, 4, or 8
# or by the access size, a loop over 36-byte records steps a pointer by the
# record with the members at displacements from it, and the second element
# of an unrolled pass of 12-byte records reads its third member 20 bytes on;
# -fno-ivopts keeps the scaled index.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name target)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls -target ${target} ${ARGN}
                "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body output symbol result)
    file(READ "${output}" assembly)
    string(FIND "${assembly}" "\n${symbol}:\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${output} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" "\n.size ${symbol}," length)
    if(length EQUAL -1)
        message(FATAL_ERROR "${output} does not terminate ${symbol}")
    endif()
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

if(TEST_ARCH STREQUAL "x86_64")
    compile(x86 x86_64-unknown-linux-gnu)
    compile(x86_no_iv x86_64-unknown-linux-gnu -fno-ivopts)
    function_body("${OUTPUT}.x86.s" integrate36 x86_records)
    function_body("${OUTPUT}.x86_no_iv.s" integrate36 x86_indexed)
    function_body("${OUTPUT}.x86.s" sum12 x86_lanes)
    set(x86_step "\taddq\t[$]36, %r")
    if(NOT x86_records MATCHES "${x86_step}" OR
       NOT x86_records MATCHES "\t[a-z]+\t24[(]%r[a-z0-9]+[)]" OR
       NOT x86_lanes MATCHES "\t[a-z]+\t20[(]%r[a-z0-9]+[)]" OR
       x86_indexed MATCHES "${x86_step}")
        message(FATAL_ERROR
            "an x86-64 record loop did not step a pointer with its members at "
            "displacements, or -fno-ivopts was ignored\n"
            "O2:\n${x86_records}\n${x86_lanes}\nno IVOPTs:\n${x86_indexed}")
    endif()
elseif(TEST_ARCH STREQUAL "aarch64")
    compile(a64 aarch64-none-elf)
    compile(a64_no_iv aarch64-none-elf -fno-ivopts)
    function_body("${OUTPUT}.a64.s" integrate36 a64_records)
    function_body("${OUTPUT}.a64_no_iv.s" integrate36 a64_indexed)
    function_body("${OUTPUT}.a64.s" sum12 a64_lanes)
    set(a64_step "\tadd x[0-9]+, x[0-9]+, #36\n")
    if(NOT a64_records MATCHES "${a64_step}" OR
       NOT a64_records MATCHES "\\[x[0-9]+, #24\\]" OR
       NOT (a64_lanes MATCHES "\\[x[0-9]+, #20\\]" OR
            (a64_lanes MATCHES "\\[x[0-9]+\\], #24" AND
             a64_lanes MATCHES "\\[x[0-9]+, #-4\\]") OR
            (a64_lanes MATCHES "\\[x[0-9]+\\], #48" AND
             a64_lanes MATCHES "\\[x[0-9]+, #-28\\]")) OR
       a64_indexed MATCHES "${a64_step}")
        message(FATAL_ERROR
            "an AArch64 record loop did not step a pointer with its members at "
            "displacements, or -fno-ivopts was ignored\n"
            "O2:\n${a64_records}\n${a64_lanes}\nno IVOPTs:\n${a64_indexed}")
    endif()
endif()
