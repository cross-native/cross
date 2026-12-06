# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The assembly of selection_forms.x under -fmachine-combine, including long
# products, integer views, conditional operations, extended indices, and the
# zero register. The O3 case checks loop PHI copies. Cross as and llvm-mc
# encode the selection forms alike.

cmake_minimum_required(VERSION 3.20)

foreach(required CC AS SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

# The loops keep scalar indexed addressing to exercise selection forms.
function(compile name)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 -fno-tree-loop-vectorize -fno-ivopts ${ARGN}
                            -S "${SOURCE}"
                            -o "${OUTPUT}/${name}.s"
                    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: cc ${ARGN} failed\n${out}${err}")
    endif()
    file(READ "${OUTPUT}/${name}.s" text)
    set(${name} "${text}" PARENT_SCOPE)
endfunction()

# The text of `function`, a static function, from its label to its .size.
function(body text function out)
    string(REGEX MATCH "\n[_a-z0-9]*_${function}:\n" label "${text}")
    if(label STREQUAL "")
        message(FATAL_ERROR "no function ${function}")
    endif()
    string(FIND "${text}" "${label}" begin)
    string(SUBSTRING "${text}" ${begin} -1 rest)
    string(FIND "${rest}" "\n.size " end)
    string(SUBSTRING "${rest}" 0 ${end} result)
    set(${out} "${result}" PARENT_SCOPE)
endfunction()

function(expect name function pattern)
    body("${${name}}" ${function} text)
    if(NOT text MATCHES "\t${pattern}")
        message(FATAL_ERROR "${name}: ${function} lacks /${pattern}/\n${text}")
    endif()
endfunction()

function(reject name function pattern)
    body("${${name}}" ${function} text)
    if(text MATCHES "\t${pattern}")
        message(FATAL_ERROR "${name}: ${function} has /${pattern}/\n${text}")
    endif()
endfunction()

compile(combined)
compile(plain -fno-machine-combine)
compile(loop_phi -O3 -march=cortex-a57 -fivopts)

expect(combined product_unsigned "umull x0, w0, w1\n")
expect(combined product_signed "smull x0, w0, w1\n")
expect(combined product_added "umaddl x0, w0, w1, x2\n")
expect(combined product_subtracted "smsubl x0, w0, w1, x2\n")
expect(combined product_loaded "umaddl x[0-9]+, w[0-9]+, w[0-9]+, x[0-9]+\n")
expect(combined product_loaded_signed "smsubl x[0-9]+, w[0-9]+, w[0-9]+, x[0-9]+\n")
expect(combined add_top_word "add x[0-9]+, x[0-9]+, x[0-9]+, lsr #32\n")
reject(combined add_top_word "(ubfx|lsr) ")
expect(combined sub_middle_word "ubfx x[0-9]+, x[0-9]+, #16, #32\n")
reject(combined sub_middle_word "sub [^\n]*lsr")
expect(combined store_low_word "str w[0-9]+, \\[x[0-9]+\\]\n")
reject(combined store_low_word "mov w[0-9]+, w[0-9]+\n")
expect(combined low_bit_mask "sbfx w[0-9]+, w[0-9]+, #0, #1\n")
expect(combined shifted_bit_mask "sbfx x[0-9]+, x[0-9]+, #19, #1\n")
reject(combined two_bit_negation "sbfx ")
reject(plain low_bit_mask "sbfx ")
expect(combined add_columns "orr w[0-9]+, w[0-9]+, w[0-9]+\n")
reject(combined add_columns "uxtb ")
body("${loop_phi}" carried_length carried)
string(REGEX MATCHALL "\tmov w[0-9]+, w[0-9]+\n" word_copies "${carried}")
list(LENGTH word_copies copy_count)
if(copy_count GREATER 3)
    message(FATAL_ERROR "carried_length has ${copy_count} register copies\n${carried}")
endif()
expect(combined product_constant "umull x0, w0, w[0-9]+\n")
expect(combined negate "neg w0, w0\n")
expect(combined absolute "subs w[0-9]+, w0, w1\n")
expect(combined absolute "csneg w0, w[0-9]+, w[0-9]+, pl\n")
expect(combined invert_if "csinv w0, w0, w0, eq\n")
expect(combined element_pair "add x[0-9]+, x0, w1, uxtw #3\n")
reject(plain element_pair "uxtw")
reject(plain absolute "csneg ")
reject(plain invert_if "csinv ")
expect(plain negate "neg w0, w0\n")
expect(combined load_unsigned "ldr w0, \\[x0, w1, uxtw #2\\]\n")
expect(combined load_signed "ldr w0, \\[x0, w1, sxtw #2\\]\n")
expect(combined store_index "strh w2, \\[x0, w1, uxtw #1\\]\n")
expect(combined clear_words "str wzr, \\[x0, #4\\]\n")
expect(combined clear_words "str xzr, \\[x1\\]\n")
expect(combined clear_byte "strb wzr, \\[x0, #2\\]\n")
expect(combined select_zero "csel w0, w0, wzr, lo\n")
expect(combined index_sum "ldr x[0-9]+, \\[x0, w[0-9]+, uxtw #3\\]\n")
foreach(function widened_load index_sum)
    reject(combined ${function} "(uxt|sxt)[bhw] ")
endforeach()
# index_sum's remainder loop may copy the unrolled loop's index (a PHI copy,
# not an extension) since its main loop steps a pointer.
reject(combined widened_load "mov w[0-9]+, w[0-9]+\n")
foreach(function product_unsigned product_signed product_added product_subtracted product_constant
                 product_loaded product_loaded_signed)
    reject(plain ${function} "(s|u)(mull|maddl|msubl) ")
endforeach()
foreach(function load_unsigned load_signed store_index index_sum)
    reject(plain ${function} "(uxtw|sxtw) #")
endforeach()
reject(plain clear_words "[wx]zr")
reject(plain clear_byte "[wx]zr")
reject(plain select_zero "[wx]zr")
expect(plain widened_load "uxth ")
expect(plain widened_load "sxtb ")

find_program(PYTHON NAMES python3 python)
find_program(LLVM_MC NAMES llvm-mc)
foreach(name combined plain)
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
