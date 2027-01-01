# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The assembly of branches.x: cbz, cbnz, tbz, and tbnz under
# -fcompare-branch-fusion, loops that test at the bottom with a copy of the
# test at their entry under -freorder-blocks, and neither without the
# options. Cross as and llvm-mc encode the forms alike.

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

compile(fused)
compile(plain -fno-compare-branch-fusion)
compile(unordered -fno-reorder-blocks)
# Exercise scalar countdown layout independently of stream vectorization.
compile(countdown -fno-tree-loop-vectorize)
compile(countdown_unordered -fno-tree-loop-vectorize -fno-reorder-blocks)
compile(selects -fno-compare-select-fusion)

set(w "w[0-9]+")
set(x "x[0-9]+")
set(label "\\.L[^\n]+\n")
expect(fused zero32 "cbn?z ${w}, ${label}")
expect(fused zero64 "cbn?z ${x}, ${label}")
expect(fused unsigned_zero "cbn?z ${w}, ${label}")
expect(fused unsigned_zero "cbn?z ${x}, ${label}")
expect(fused test_low_word "cmn ${w}, #1")
reject(fused test_low_word "mov ${w}, ${w}")
expect(fused power_limit "lsrv ${w}, ${w}, ${w}")
expect(fused power_limit "lsrv ${x}, ${x}, ${x}")
expect(plain power_limit "lslv ")
expect(fused sign32 "tbn?z ${w}, #31, ${label}")
expect(fused sign64 "tbn?z ${x}, #63, ${label}")
# Bits of an extension are tested in its source.
expect(fused sign8 "tbn?z ${w}, #7, ${label}")
expect(fused sign8 "tbn?z ${w}, #15, ${label}")
expect(fused bit32 "tbn?z ${w}, #6, ${label}")
expect(fused bit32 "tbn?z ${w}, #31, ${label}")
expect(fused bit64 "tbn?z ${x}, #40, ${label}")
expect(fused bit64 "tbn?z ${x}, #0, ${label}")
expect(fused bit8 "tbn?z w0, #4, ${label}")
expect(fused truth "tbn?z w0, #0, ${label}")
expect(fused extended "cbn?z w0, ${label}")
# Bit 0 of a comparison's zero extension is the comparison. The other
# bits are clear, so the second branch and its condition disappear.
expect(fused compared_bits "tst ${w}, #0xf0\n\tb\\.(eq|ne) ${label}")
# Either outcome can be the fallthrough of the first test. Place the call
# between that test and its join, so the call returns directly to the join.
reject(fused compared_bits "b [.]L")
reject(fused compared_bits "cset |tbn?z [^,]+, #2, ")
# Without the proof, the test must read the result of cset.
compile(unfolded -fno-tree-ccp -fno-thread-jumps)
body("${unfolded}" compared_bits text)
set(set_register "")
if(text MATCHES "\tcset (w[0-9]+), ne\n(\t[^\n]*\n)*\ttst (w[0-9]+), #0x4")
    set(set_register "${CMAKE_MATCH_1}")
    set(tested_register "${CMAKE_MATCH_3}")
endif()
if(set_register STREQUAL "" OR NOT set_register STREQUAL tested_register)
    message(FATAL_ERROR "unfolded: compared_bits tests bit 2 outside the register that cset sets\n${text}")
endif()
expect(fused bits_set "cbnz ${x}, ${label}")
foreach(function zero32 zero64 unsigned_zero sign32 sign64 sign8 bit32 bit64 bit8 truth extended)
    reject(fused ${function} "(cmp|tst|cset|sxt|uxt) ")
    reject(plain ${function} "(cb|tb)n?z ")
endforeach()
expect(plain zero32 "cmp ${w}, #0\n")
expect(plain bit32 "tst ${w}, #0x40\n")
expect(plain truth "tst w0, #0xff\n")
# The loop's test follows its body and branches back while the count is
# nonzero; its entry copy leaves when it is zero, so no jump enters it.
expect(countdown copy_words "cbz ${w}, ${label}")
expect(countdown copy_words "cbnz ${w}, ${label}")
reject(countdown copy_words "b \\.L")
# The entry falls through to the zero test. The body can exit directly
# and the backward latch test falls through on exhaustion.
expect(fused earlier "mov ${w}, ${w}\n${label}\tcbz ${w}, ${label}")
expect(fused earlier "b[.]ls ${label}${label}\tmov ${w}, ${w}\n\tcbnz ${w}, ${label}")
body("${fused}" earlier two_exits)
string(REGEX MATCHALL "\tb [.]L[^\n]+" jumps "${two_exits}")
list(LENGTH jumps jump_count)
if(NOT jump_count EQUAL 1)
    message(FATAL_ERROR "earlier: expected only the outer loop entry jump\n${two_exits}")
endif()
# A block that only jumps is bypassed.
reject(fused sum_below "b \\.L[^\n]+\n\\.L[^\n]+:\n\tb \\.L")
expect(countdown_unordered copy_words "b \\.L")
reject(countdown_unordered copy_words "cbnz ")
# Chains compare their first comparison and the others conditionally.
expect(fused either "ccmn ${w}, #3, #8, le\n")
expect(fused both "ccmp ${w}, ${w}, #4, eq\n")
expect(fused three "ccmp ${x}, ${x}, #0, hs\n\tccmp ${x}, #0, #4, hs\n")
expect(fused outside "fccmpe d[0-9]+, d[0-9]+, #0, pl\n")
expect(fused inside "ccmp ${w}, ${w}, #[0-9]+, (hs|lo)\n")
foreach(function either both three outside inside)
    reject(fused ${function} "(cset|orr|and) ")
endforeach()
foreach(function either both three)
    reject(plain ${function} "f?cc(mp|mn)e? ")
endforeach()
foreach(function outside inside)
    reject(selects ${function} "f?cc(mp|mn)e? ")
endforeach()

find_program(PYTHON NAMES python3 python)
find_program(LLVM_MC NAMES llvm-mc)
foreach(name fused plain unordered selects)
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
