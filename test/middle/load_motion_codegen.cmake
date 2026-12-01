# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Which loads of test/middle/load_motion.x leave their loops: a loop's
# instructions are those from the label that a backward branch targets
# through that branch and the instruction after it (a MIPS delay slot), the
# widest such range that holds no return.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -fno-eval-calls ${ARGN} "${SOURCE}" -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body name symbol variable)
    file(READ "${OUTPUT}-${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${variable} "${body}" PARENT_SCOPE)
endfunction()

function(last_loop body variable)
    string(REPLACE "\n" ";" lines "${body}")
    set(names "")
    set(positions "")
    set(best_start -1)
    set(best_count 0)
    set(index 0)
    foreach(line IN LISTS lines)
        if(line MATCHES "^([^ \t:]+):$")
            list(APPEND names "${CMAKE_MATCH_1}")
            list(APPEND positions ${index})
        elseif(line MATCHES "^[ \t]+[a-z]" AND line MATCHES "[ \t,]([^ \t,]+)$")
            list(FIND names "${CMAKE_MATCH_1}" found)
            if(NOT found EQUAL -1)
                list(GET positions ${found} start)
                math(EXPR count "${index} - ${start} + 2")
                list(SUBLIST lines ${start} ${count} range)
                string(REPLACE ";" "\n" range "${range}")
                if(count GREATER best_count AND
                   NOT range MATCHES "\t(jr\t\\$ra|ret|retq)(\n|$)")
                    set(best_start ${start})
                    set(best_count ${count})
                endif()
            endif()
        endif()
        math(EXPR index "${index} + 1")
    endforeach()
    if(best_start EQUAL -1)
        message(FATAL_ERROR "no loop in\n${body}")
    endif()
    list(SUBLIST lines ${best_start} ${best_count} loop)
    string(REPLACE ";" "\n" loop "${loop}")
    set(${variable} "${loop}" PARENT_SCOPE)
endfunction()

function(count_in text pattern variable)
    string(REGEX MATCHALL "${pattern}" matches "${text}")
    list(LENGTH matches count)
    set(${variable} ${count} PARENT_SCOPE)
endfunction()

function(expect_loop name symbol pattern expected why)
    function_body(${name} ${symbol} body)
    last_loop("${body}" loop)
    count_in("${loop}" "${pattern}" count)
    if(NOT count EQUAL expected)
        message(FATAL_ERROR
            "${name} ${symbol}: ${why}: ${count} matches of '${pattern}' in the loop, "
            "expected ${expected}\n${loop}\nfunction:\n${body}")
    endif()
endfunction()

set(mips_load "\t(lw|lwc1)\t")
compile(mips -O2 -mprofile=vr4300-o32)
compile(mips_no_licm -O2 -mprofile=vr4300-o32 -fno-move-loop-invariants)
compile(mips_no_pre -O2 -mprofile=vr4300-o32 -fno-tree-pre)
compile(mips_size -Os -mprofile=vr4300-o32)
compile(n64 -O2 -mprofile=n64 -ffp-exception-behavior=strict)
compile(n64_maytrap -O2 -mprofile=n64 -ffp-exception-behavior=maytrap)
compile(x86 -O2 -target x86_64-unknown-linux-gnu)
compile(aarch64 -O2 -target aarch64-none-elf -mstrict-align)

# The count, read in the loop's test, and the items pointer, read in its
# body, both leave: the body's read behind a guard that runs it only when
# the loop runs. The element address then advances as a pointer.
expect_loop(mips span_total "${mips_load}" 1 "count and items were not hoisted")
expect_loop(mips span_total "\tsll\t" 0 "the element index was not a pointer recurrence")
function_body(mips span_total span_body)
if(NOT span_body MATCHES "\tblez\t[^\n]*\n[^\n]*\n[^\n]*\n\tlw\t[^\n]*,4\\(")
    message(FATAL_ERROR "the items pointer is read before the loop's guard\n${span_body}")
endif()
expect_loop(mips_no_licm span_total "${mips_load}" 3
            "-fno-move-loop-invariants moved a load")
expect_loop(x86 span_total "\\(%" 1 "x86-64 rereads count or items")
expect_loop(aarch64 span_total "\tldr" 1 "AArch64 rereads count or items")
# A guard costs a test where a loop is entered; under a size goal only the
# test's read of the count leaves, and the items pointer stays.
function_body(mips_size span_total size_body)
if(size_body MATCHES "\tblez\t")
    message(FATAL_ERROR "-Os guarded a loop\n${size_body}")
endif()
expect_loop(mips_size span_total "${mips_load}" 2 "-Os moved other than the count")

# A store through another pointer on every pass and a volatile access keep
# the count's read, and with it the loop's test and the items pointer, in
# the loop. The count's store, which only flagged items make, and the call,
# which only some passes make, keep it in a register under -ftree-pre: the
# store gives it its value, and it is read again after the call; the items
# pointer, which the count's store cannot write, then leaves. Without
# -ftree-pre both keep the count's read in the loop.
expect_loop(mips shrinking "${mips_load}" 2 "the count or the items pointer stayed in the loop")
expect_loop(mips_no_pre shrinking "${mips_load}" 4 "a read was hoisted past a store to it")
expect_loop(mips other_pointer "${mips_load}" 4 "a read was hoisted past a store that may alias it")
expect_loop(mips with_call "${mips_load}" 3 "a read was hoisted past a call")
function_body(mips with_call call_body)
if(NOT call_body MATCHES "\tjal\ttrim\n[^\n]*\n\tlw\t[^\n]*,0\\(")
    message(FATAL_ERROR "the count is not read again after the call\n${call_body}")
endif()
expect_loop(mips_no_pre with_call "${mips_load}" 3 "a read was hoisted past a call")
expect_loop(mips with_volatile "${mips_load}" 4 "a read was hoisted past a volatile access")
# A read of a local table at a variable index may fault, so it stays after
# a call that may not return.
expect_loop(mips after_check "${mips_load}" 1 "a read moved before a call that may not return")
# A read that only some passes run stays; one that every pass runs leaves
# behind the loop's guard.
expect_loop(mips some_passes "${mips_load}" 1 "a conditional read left the loop")
expect_loop(mips every_pass "${mips_load}" 0 "the read of every pass stayed")
# `i <= 24` and `i >= 1` are strict tests against 25 and 0: the addresses
# advance as pointers, and the pointers end the loops.
expect_loop(mips inclusive_up "\tslti?\t" 0 "an inclusive bound kept the index")
expect_loop(mips inclusive_down "\tslti?\t" 0 "an inclusive bound kept the index")

# Where floating operations may trap in place (n64 under strict), a read
# after a multiply in the first pass keeps its place; without traps, or
# under maytrap, where a trap need not come before a read, it leaves.
expect_loop(mips scaled "\tlwc1\t" 1 "the factor's read stayed in the loop")
expect_loop(n64 scaled "\tlwc1\t" 2 "the factor's read moved before a trapping multiply")
expect_loop(n64 reach "\tlwc1\t" 1 "a read before every trapping compare stayed")
expect_loop(n64_maytrap scaled "\tlwc1\t" 1 "the factor's read stayed in the loop under maytrap")

# Use the third argument's load to distinguish the invariant weight from
# the input loads and check that the pressured loop still fits without spills.
compile(mips_pressure -O2 -mprofile=vr4300-o32 -mfix4300 -ffp-contract=off
        -fno-tree-pre -fno-unroll-loops -fno-peel-loops)
set(weight_load "\tlwc1\t[^\n]*,0\\(\\$a2\\)")
expect_loop(mips_pressure weight_with_room "${weight_load}" 0
            "the invariant weight stayed despite free registers")
expect_loop(mips_pressure weight_under_pressure "${weight_load}" 1
            "the weight used the last floating color")
expect_loop(mips_pressure weight_under_pressure "\\(\\$sp\\)" 0
            "the loop spills despite keeping the weight local")

expect_loop(mips_pressure weight_at_spill_limit "\tlwc1\t[^\n]*,0\\(\\$a3\\)" 1
            "the weight left a loop whose register bank is full")
expect_loop(mips_pressure weight_at_spill_limit "\\(\\$sp\\)" 0
            "loop-invariant motion caused a spill")
compile(mips_forced_hoist -O2 -mprofile=vr4300-o32 -mfix4300 -ffp-contract=off
        -fno-tree-pre -fno-unroll-loops -fno-peel-loops -DTEST_FORCE_HOIST)
function_body(mips_forced_hoist weight_at_spill_limit forced_body)
last_loop("${forced_body}" forced_loop)
if(NOT forced_loop MATCHES "\\(\\$sp\\)")
    message(FATAL_ERROR "the forced hoist should spill in the loop\n${forced_loop}")
endif()
