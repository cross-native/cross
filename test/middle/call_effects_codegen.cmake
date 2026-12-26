# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Which loads of test/middle/call_effects.x leave their loops at -O2, with
# and without -fipa-modref, on x86-64, MIPS (the n64 profile), and AArch64.
# Count the loads on cyclic paths, including out-of-line call arms.

cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../support/assembly_loop.cmake")

foreach(required CC SOURCE OUTPUT PYTHON)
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

function(count_in text pattern variable)
    string(REGEX MATCHALL "${pattern}" matches "${text}")
    list(LENGTH matches count)
    set(${variable} ${count} PARENT_SCOPE)
endfunction()

# Expects `expected` matches of `pattern` in the loop of `symbol`.
function(expect_loop name symbol pattern expected why)
    function_body(${name} ${symbol} body)
    set(arch mips)
    if(name MATCHES "^x86")
        set(arch x86)
    elseif(name MATCHES "^(a64|aarch64)")
        set(arch aarch64)
    endif()
    assembly_loop("${OUTPUT}-${name}.s" ${symbol} ${arch} loop)
    count_in("${loop}" "${pattern}" count)
    if(NOT count EQUAL expected)
        message(FATAL_ERROR
            "${name}: ${symbol}: ${why}: ${count} matches of ${pattern}, "
            "expected ${expected}\n${loop}")
    endif()
endfunction()

set(targets_x86_64 x86)
set(targets_mips mips vr4300)
set(targets_aarch64 a64)
foreach(target IN LISTS targets_${TEST_ARCH})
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

    function_body(${target} read_twice body)
    count_in("${body}" "(callq?|bl|jal)[ \t]+read_with_nop" calls)
    if(NOT calls EQUAL 2)
        message(FATAL_ERROR "${target}: read_twice must issue both calls, found ${calls}")
    endif()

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

if(TEST_ARCH STREQUAL "mips")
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
endif()
