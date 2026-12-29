# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The assembly of floating_forms.x: floating instruction forms, constants,
# comparisons, conversions, and intrinsics; fused multiply-adds under
# -ffp-contract=fast; fminnm and fmaxnm under -ffast-math; operations kept
# and compared quietly under a profile that traps invalid operations
# (MODEL's trapping-fp, with -ffp-exception-behavior=strict); and d8 saves in
# the call-frame information. Each
# output assembles to identical objects with the Cross as and llvm-mc.

cmake_minimum_required(VERSION 3.20)

foreach(required CC AS SOURCE MODEL OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile name)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf ${ARGN} -S "${SOURCE}"
                            -o "${OUTPUT}/${name}.s"
                    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: cc ${ARGN} failed\n${out}${err}")
    endif()
    file(READ "${OUTPUT}/${name}.s" text)
    set(${name} "${text}" PARENT_SCOPE)
endfunction()

# The text of `function` from its label to its .size directive.
function(body text function out)
    string(FIND "${text}" "\n${function}:\n" begin)
    if(begin EQUAL -1)
        message(FATAL_ERROR "no function ${function}")
    endif()
    string(SUBSTRING "${text}" ${begin} -1 rest)
    string(FIND "${rest}" ".size ${function}," end)
    string(SUBSTRING "${rest}" 0 ${end} result)
    set(${out} "${result}" PARENT_SCOPE)
endfunction()

function(expect name function pattern)
    body("${${name}}" ${function} text)
    if(NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${name}: ${function} lacks /${pattern}/\n${text}")
    endif()
endfunction()

function(reject name function pattern)
    body("${${name}}" ${function} text)
    if(text MATCHES "${pattern}")
        message(FATAL_ERROR "${name}: ${function} has /${pattern}/\n${text}")
    endif()
endfunction()

set(r "[0-9]+")
compile(O2 -O2)
compile(O0 -O0)
compile(contract -O2 -ffp-contract=fast)
compile(fast -O2 -ffast-math)
compile(traps -O2 --model=${MODEL} -mprofile=trapping-fp -ffp-exception-behavior=strict)
compile(inexact -O2 --model=${MODEL} -mprofile=flush-inexact-fp -ffp-contract=fast)
compile(unwind -O2 -funwind-tables)
compile(record_unwind -O2 -fno-omit-frame-pointer -funwind-tables)

# Constants: an 8-bit immediate, the zero register, and bits through a
# general register.
expect(O2 two "\tfmov d0, #2\\.0\n")
expect(O2 zero32 "\tfmov s0, wzr\n")
expect(O2 tenth "\tmovz x${r}, #0x999a\n(\tmovk x${r}, #0x[0-9a-f]+, lsl #(16|32|48)\n)+\tfmov d0, x${r}\n")
# Relational operators signal on quiet NaNs, equality does not; a zero is
# an operand of the comparison.
expect(O2 less "\tfcmpe d0, d1\n\tcset w0, mi\n")
expect(O2 same "\tfcmp s0, s1\n\tcset w0, eq\n")
expect(O2 negative "\tfcmpe d0, #0\\.0\n\tcset w0, mi\n")
expect(O2 larger "\tfcmpe d0, d1\n\tfcsel d0, d0, d1, gt\n")
# Conversions.
expect(O2 truncate "\tfcvtzs x0, d0\n")
expect(O2 truncate_unsigned "\tfcvtzu w0, s0\n")
expect(O2 from_unsigned "\tuxth w${r}, w0\n\tucvtf d0, w${r}\n")
expect(O2 narrow "\tfcvt s0, d0\n")
expect(O2 bits "\tfmov x0, d0\n")
# Intrinsics.
# The independent absolute value can cover the transfer to the integer bank.
expect(O2 sign "\tfmov x${r}, d1\n(\tfabs d${r}, d0\n)?\ttst x${r}, #0x8000000000000000\n")
expect(O2 sign "\tfcsel d0, d${r}, d${r}, ne\n")
expect(O2 root "\tfsqrt d0, d0\n")
expect(O2 minimum "\tfcmp d0, d0\n\tfccmp d1, d0, #8, vc\n\tfcsel d0, d1, d0, mi\n")
expect(O2 maximum "\tfcmp s0, s0\n\tfccmp s1, s0, #0, vc\n\tfcsel s0, s1, s0, gt\n")
expect(fast minimum "\tfminnm d0, d0, d1\n")
expect(fast maximum "\tfmaxnm s0, s0, s1\n")
# Contraction.
expect(O2 fused "\tfmul d${r}, d1, d2\n\tfsub d0, d0, d${r}\n")
expect(contract fused "\tfmsub d0, d1, d2, d0\n")
expect(fast fused "\tfmsub d0, d1, d2, d0\n")
reject(O0 fused "fmsub")
# An unused division is removed unless it may trap, and a trapped invalid
# operation makes minNum compare twice instead of with fccmp.
reject(O2 unused_quotient "fdiv")
expect(traps before_status "\tfcmpe [^\n]+\n.*\tbl status\n")
expect(traps before_store "\tfcmpe [^\n]+\n.*\tstr w")
expect(traps before_branch "\tfcmpe [^\n]+\n.*\tstr w")
expect(inexact scaled_store "\tucvtf [^\n]+\n.*\tstr w")
expect(inexact fused_store "\tfmul [^\n]+\n.*\tstr w")
expect(traps unused_quotient "\tfdiv d${r}, d0, d1\n")
reject(traps minimum "fccmp")
expect(traps minimum "\tfcmp d1, d0\n\tfcsel d${r}, d1, d0, mi\n\tfcmp d0, d0\n\tfcsel d0, d1, d${r}, vs\n")
# A value across a call stays in d8, which the frame saves with CFI.
expect(unwind keep "\tstr d8, \\[sp, #8\\]\n\\.cfi_offset 72, -8\n")
expect(record_unwind keep "\tstr d8, \\[sp, #16\\]\n\\.cfi_offset 72, -16\n")
expect(unwind keep "\tfmov d8, d0\n")

find_program(PYTHON NAMES python3 python)
find_program(LLVM_MC NAMES llvm-mc)
foreach(name O2 O0 contract fast traps inexact unwind record_unwind)
    execute_process(COMMAND "${AS}" -target aarch64-none-elf "${OUTPUT}/${name}.s"
                            -o "${OUTPUT}/${name}.o"
                    RESULT_VARIABLE status ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "as rejected the ${name} assembly\n${err}")
    endif()
    if(PYTHON AND LLVM_MC)
        execute_process(COMMAND "${LLVM_MC}" --triple=aarch64 --filetype=obj "${OUTPUT}/${name}.s"
                                -o "${OUTPUT}/${name}.mc.o"
                        RESULT_VARIABLE status ERROR_VARIABLE err)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "llvm-mc rejected the ${name} assembly\n${err}")
        endif()
        execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/../assembler/compare.py"
                                "${OUTPUT}/${name}.o" "${OUTPUT}/${name}.mc.o"
                        RESULT_VARIABLE status OUTPUT_VARIABLE differences)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "as and llvm-mc objects of ${name} differ:\n${differences}")
        endif()
    endif()
endforeach()

# Legalization must leave constant binary128 expressions available to the
# target-aware constant evaluator. The entire fixture returns one constant.
foreach(level O2 Os)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf "-${level}" -S
                            "${CMAKE_CURRENT_LIST_DIR}/../../../backend/native/f128_random.x" -o -
                    OUTPUT_VARIABLE quad COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCHALL "\n[ \t]+[a-z][^\n]*" instructions "${quad}")
    list(LENGTH instructions count)
    if(count GREATER 3 OR NOT quad MATCHES "[ \t]ret")
        message(FATAL_ERROR "constant binary128 fixture requires ${count} instructions at ${level}")
    endif()
endforeach()
