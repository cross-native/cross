# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The assembly of pairs.x: ldp, ldpsw, and stp of each register class and
# width and of zeros, pairs of spill homes around a call, and writeback
# pairs and q registers (-fpeephole2), with loads moved next to each other
# before allocation (-fschedule-insns); no pair across a store that may
# alias or of volatile accesses; and record copies in units of up to 16
# bytes at any alignment, which -mstrict-align keeps to the alignment.
# Cross as and llvm-mc encode the results alike.

cmake_minimum_required(VERSION 3.20)

foreach(required CC AS SOURCE OUTPUT)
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

function(count name function pattern expected)
    body("${${name}}" ${function} text)
    string(REGEX MATCHALL "\t${pattern}" found "${text}")
    list(LENGTH found actual)
    if(NOT actual EQUAL expected)
        message(FATAL_ERROR "${name}: ${function} has ${actual}, not ${expected}, of /${pattern}/\n${text}")
    endif()
endfunction()

set(r "[0-9]+")
compile(pairs -O2)
compile(O3 -O3)
compile(nounroll -O2 -fno-unroll-loops)
compile(strict -O2 -mstrict-align)
compile(nopeephole -O2 -fno-peephole2)
compile(nomerge -O2 -fno-store-merging)
compile(noschedule -O2 -fno-schedule-insns)
compile(O0 -O0)

foreach(name pairs O3)
    expect(${name} load_words "ldp w${r}, w${r}, \\[x0\\]\n")
    expect(${name} load_words "ldp w${r}, w${r}, \\[x0, #8\\]\n")
    expect(${name} load_signs "ldpsw x${r}, x${r}, \\[x0\\]\n")
    expect(${name} load_wide "ldp x${r}, x${r}, \\[x0, #16\\]\n")
    expect(${name} load_singles "ldp s${r}, s${r}, \\[x0, #8\\]\n")
    expect(${name} load_doubles "ldp d${r}, d${r}, \\[x0\\]\n")
    expect(${name} load_quads "ldp q${r}, q${r}, \\[x0\\]\n")
    expect(${name} store_words "stp w${r}, w${r}, \\[x0, #8\\]\n")
    expect(${name} store_wide "stp x1, x2, \\[x0\\]\n")
    expect(${name} store_doubles "stp d0, d${r}, \\[x0\\]\n")
    expect(${name} store_quads "stp q0, q${r}, \\[x0\\]\n")
    count(${name} clear_wide "stp xzr, xzr, " 2)
    expect(${name} clear_words "str xzr, \\[x0\\]\n")
    expect(${name} scatter "stp x${r}, x${r}, \\[x0")
    reject(${name} sum_pairs "neg [wx]")
    expect(${name} sum_pairs "ldp x${r}, x${r}, \\[x${r}\\], #(32|64)\n")
    expect(${name} sum_pairs "ldp x${r}, x${r}, \\[x${r}, #-16\\]\n")
    expect(${name} sum_ahead "ldp x${r}, x${r}, \\[x${r}, #16\\]!\n")
    expect(${name} scale_quads "stp q${r}, q${r}, \\[x${r}\\], #64\n")
    expect(${name} scale_quads "stp q${r}, q${r}, \\[x${r}, #-32\\]\n")
    # The indexed save covers the preserved registers and the spill
    # pair above them. No separate adjustment around the call.
    expect(${name} crowded "stp x19, x20, \\[sp, #-112\\]!\n")
    expect(${name} crowded "stp x${r}, x${r}, \\[sp, #96\\]\n(\t[^\n]+\n)*\tblr? ")
    expect(${name} crowded "blr? [^\n]+\n\tldp x${r}, x${r}, \\[sp, #96\\]\n")
    reject(${name} crowded "(sub|add) sp, sp,")
    # A store between that may alias, and volatile accesses, keep their
    # loads apart.
    reject(${name} load_store_load "ldp ")
    reject(${name} load_volatile "ldp ")
    # Record copies: 8 and 4 bytes of a word-aligned record, 16 bytes in a q
    # register, and two of them in a pair.
    expect(${name} copy12 "ldr x${r}, \\[x1\\]\n")
    expect(${name} copy12 "ldr w${r}, \\[x1, #8\\]\n")
    expect(${name} copy16 "ldr q${r}, \\[x1\\]\n\tstr q${r}, \\[x0\\]\n")
    expect(${name} copy28 "ldr q${r}, \\[x1\\]\n")
    expect(${name} copy40 "ldp q${r}, q${r}, \\[x1\\]\n\tstp q${r}, q${r}, \\[x0\\]\n")
    expect(${name} copy13 "ldr x${r}, \\[x1\\]\n")
endforeach()
expect(nounroll sum_pairs "ldp x${r}, x${r}, \\[x${r}\\], #16\n")
expect(nounroll scale_quads "str q${r}, \\[x${r}\\], #16\n")
# Without alignment the copies keep to what the records' alignment allows.
reject(strict copy12 "ldr x")
reject(strict copy16 "ldr q")
reject(strict copy13 "ldr [xw]|ldrh")
expect(strict copy24 "ldp x${r}, x${r}, \\[x1\\]\n")
# Without -fpeephole2 nothing pairs; without -fschedule-insns, loads that
# allocation gives one register stay apart.
foreach(function load_words store_wide clear_wide sum_pairs crowded)
    reject(nopeephole ${function} "(ldp|stp|ldpsw) [^\n]*\\[x")
endforeach()
reject(nopeephole sum_pairs "\\], #|\\]!")
reject(noschedule load_signs "ldpsw")
foreach(function load_words load_signs store_wide clear_wide)
    reject(O0 ${function} "(ldp|stp|ldpsw) [^\n]*\\[x")
endforeach()

find_program(PYTHON NAMES python3 python)
find_program(LLVM_MC NAMES llvm-mc)
foreach(name pairs O3 nounroll strict nopeephole noschedule O0)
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
