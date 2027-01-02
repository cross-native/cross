# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The assembly of flag_reuse.x: selects that read the flags that set their
# bool under -fmachine-combine, and a test of the bool without the option.
# Cross as and llvm-mc encode both alike.

cmake_minimum_required(VERSION 3.20)

foreach(required CC AS SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile name)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 ${ARGN} -S "${SOURCE}"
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
    string(REGEX MATCH "\n([_a-z0-9]*_)?${function}:\n" label "${text}")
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
compile(small -Os)
compile(separate -Os -fno-machine-combine)

# At -Os the conditional increment stays behind a branch.
expect(small pick_bool "tst w0, #0x1\n\tcsneg w0, w1, w2, ne\n\tb\\.eq ")
reject(small pick_bool "(mov|tbn?z) ")
expect(separate pick_bool "tst w[0-9]+, #0xff\n")
expect(separate pick_bool "tbz w[0-9]+, #0, ")
expect(small pick_word "cmp w[0-9]+, #0\n")
expect(small pick_mask "tst w[0-9]+, #0x3\n")
foreach(function pick_word pick_mask pick_clobber)
    expect(small ${function} "tbz w[0-9]+, #0, ")
endforeach()
expect(small pick_zero "cbz w[0-9]+, ")
expect(small pick_high "tbz w[0-9]+, #1, ")

expect(combined both_selects "cmp w[0-9]+, #[0-9]+\n\tcsel w[0-9]+, w1, w2, gt\n\tcsneg w[0-9]+, w1, w2, le\n")
reject(combined both_selects "(cset|tst) ")
expect(combined stored "cset (w[0-9]+), gt\n\tstrb w[0-9]+, \\[x3\\]\n\tcsneg w0, w1, w2, gt\n")
reject(combined stored "tst ")
expect(plain both_selects "tst w[0-9]+, #0xff\n")
expect(plain stored "tst w[0-9]+, #0xff\n")

foreach(name combined plain)
    body("${${name}}" compare_ranges text)
    string(REGEX MATCHALL "\tcmp w[0-9]+, #17\n" compares "${text}")
    list(LENGTH compares count)
    if((name STREQUAL "combined" AND NOT count EQUAL 1) OR
       (name STREQUAL "plain" AND NOT count EQUAL 2))
        message(FATAL_ERROR "${name}: unexpected comparison count ${count}\n${text}")
    endif()
endforeach()

expect(combined compare_half "cmp w[0-9]+, w[0-9]+, sxth")
expect(combined times_three "add x[0-9]+, x[0-9]+, x[0-9]+, lsl #1")
expect(combined scale_shared "lsl x[0-9]+, x0, #2\n\tsub x0, x[0-9]+, x0")
reject(combined scale_shared "add ")
expect(combined times_nine "add w[0-9]+, w[0-9]+, w[0-9]+, lsl #3")
reject(combined times_three "(lsl|sub) ")
expect(combined shifted_difference "add w[0-9]+, w[0-9]+, w[0-9]+, lsl #5")
expect(combined tagged "adds w")
expect(combined tagged "csel w[^\n]+, (mi|pl)")
expect(combined select_borrow "csneg x[0-9]+, xzr, x[0-9]+, eq")
expect(combined masked "tst w[0-9]+, w[0-9]+\n\tcsel w[^\n]+, eq")
expect(combined masked_byte "tst w0, #0xff\n\tcsel w[^\n]+, eq")
expect(combined masked_bits "tst w0, #0x6\n\tcset w0, eq")
expect(combined masked_order "tst w[0-9]+, w[0-9]+\n\tcsel w[^\n]+, gt")
expect(combined masked_twice "ands w[0-9]+, w[0-9]+, w[0-9]+\n")
expect(combined cleared_twice "bics w[0-9]+, w[0-9]+, w[0-9]+\n")
foreach(function masked masked_byte masked_bits masked_order masked_twice cleared_twice)
    reject(combined ${function} "cmp ")
endforeach()
expect(combined select_zero "csneg x[0-9]+, xzr, x[0-9]+, ne")

find_program(PYTHON NAMES python3 python)
find_program(LLVM_MC NAMES llvm-mc)
foreach(name combined plain small separate)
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
