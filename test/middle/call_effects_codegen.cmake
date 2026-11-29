# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Which loads of test/middle/call_effects.x leave their loops at -O2, with
# and without -fipa-modref, on x86-64, MIPS (the n64 profile), and AArch64.
# A loop's instructions are those from the label that a backward branch
# targets through that branch and the instruction after it (a MIPS delay
# slot), the widest such range that holds no return.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls ${ARGN} "${SOURCE}" -o "${OUTPUT}-${name}.s"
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

function(only_loop body variable)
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

# Expects `expected` matches of `pattern` in the loop of `symbol`.
function(expect_loop name symbol pattern expected why)
    function_body(${name} ${symbol} body)
    only_loop("${body}" loop)
    count_in("${loop}" "${pattern}" count)
    if(NOT count EQUAL expected)
        message(FATAL_ERROR
            "${name}: ${symbol}: ${why}: ${count} matches of ${pattern}, "
            "expected ${expected}\n${loop}")
    endif()
endfunction()

foreach(target x86 mips a64 vr4300)
    if(target STREQUAL "x86")
        set(flags -target x86_64-unknown-linux-gnu)
        set(limit_load "limit\\(%rip\\)")
        set(any_load "\t(mov|add|sub|cmp|and|or|xor|test)[a-z]*\t[^,\n]*\\(")
    elseif(target STREQUAL "mips")
        set(flags -mprofile=n64)
        set(limit_load "\tlw\t[^\n]*limit")
        set(any_load "\t(lw|lh|lhu|lb|lbu|lwc1|ldc1|ld)\t")
    elseif(target STREQUAL "a64")
        set(flags -target aarch64-unknown-linux-gnu)
        set(limit_load "\tldr[ \t][^\n]*limit\\]")
        set(any_load "\t(ldr|ldp|ldur)[a-z]*[ \t]")
    else()
        set(flags -mprofile=vr4300-o32)
        set(limit_load "\tlw\t[^\n]*limit")
    endif()
    compile(${target} ${flags})
    compile(${target}-no-modref ${flags} -fno-ipa-modref)

    expect_loop(${target} distinct_loop "${limit_load}" 0
        "the call writes only other named objects")
    expect_loop(${target}-no-modref distinct_loop "${limit_load}" 1
        "without a summary the call may write limit")
    foreach(mode "${target}" "${target}-no-modref")
        function_body(${mode} distinct_forward body)
        count_in("${body}" "${limit_load}" loads)
        if(mode STREQUAL target)
            set(expected 1)
        else()
            set(expected 2)
        endif()
        if(NOT loads EQUAL expected)
            message(FATAL_ERROR "${mode}: distinct_forward: ${loads} loads, expected ${expected}\n${body}")
        endif()
    endforeach()
    if(target STREQUAL "vr4300")
        continue()
    endif()
    expect_loop(${target} below_limit "${limit_load}" 0
        "a call that writes only through its argument keeps limit")
    expect_loop(${target}-no-modref below_limit "${limit_load}" 1
        "every call may write limit")
    expect_loop(${target} local_scan "${any_load}" 0
        "the array reaches only a call that does not keep it")
    expect_loop(${target}-no-modref local_scan "${any_load}" 1
        "every call may write the array")
    expect_loop(${target} limit_through_argument "${limit_load}" 1
        "the call writes limit through its argument")
    expect_loop(${target} volatile_callee "${limit_load}" 1
        "the callee's volatile store may write anything")
    expect_loop(${target} atomic_callee "${limit_load}" 1
        "the callee's fence may let other threads' writes in")
    expect_loop(${target} weak_callee "${limit_load}" 1
        "the link may replace a weak callee")
endforeach()

# The stores to the local leave the pointer argument's member known: one
# load of h->data and three of its elements before the first call.
function_body(mips parameter_and_local body)
string(FIND "${body}" "\tjal\tkeep" call)
string(SUBSTRING "${body}" 0 ${call} before)
count_in("${before}" "\tlw\t" loads)
if(NOT loads EQUAL 4)
    message(FATAL_ERROR
        "mips: parameter_and_local: ${loads} loads before the call, expected 4\n${body}")
endif()
