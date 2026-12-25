# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# What inlining adds to its caller and to the group, on x86-64, MIPS, and
# AArch64 at -O2 with small limits and no budget: a loop's helper is inlined into a small caller and stays a
# call in a caller larger than -finline-large-function, also when the loop
# comes from an always_inline function. Outside loops, a small helper that
# six functions call is inlined for its small growth at each call, a larger
# helper that two functions call for its small growth over both, counting off
# its body, and the larger helper called from three functions stays a call.
# Raising -finline-large-function inlines the loop's helper everywhere;
# without the allowance per call the small helper stays a call, and without
# the allowance per callee the helper of two calls does.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

# Expects CALLER to call the helper NAME (a static function) COUNT times.
function(expect_calls label ir caller name count)
    string(REGEX MATCH "define [^@]*@\"${caller}\"\\([^}]*}" body "${ir}")
    if(body STREQUAL "")
        message(FATAL_ERROR "${label}: no ${caller}\n${ir}")
    endif()
    string(REGEX MATCHALL "call [^\n]*_${name}\"" calls "${body}")
    list(LENGTH calls found)
    if(NOT found EQUAL count)
        message(FATAL_ERROR "${label}: ${caller} calls ${name} ${found} times, not ${count}\n${body}")
    endif()
endfunction()

set(targets_x86_64 "-target\;x86_64-unknown-linux-gnu")
set(targets_mips "-mprofile=vr4300-o32")
set(targets_aarch64 "-target\;aarch64-none-elf")
foreach(target IN LISTS targets_${TEST_ARCH})
    string(REGEX REPLACE "[^a-z0-9]+" "-" name "${target}")
    foreach(variant O2 unlimited per-call0 per-callee0)
        set(flags -O2 -finline-limit=36 -finline-growth-outside-loops=8 -finline-callee-growth=14
                  -finline-large-function=1024 -fno-inline-unit-growth)
        if(variant STREQUAL "unlimited")
            list(APPEND flags -finline-large-function=1048576)
        elseif(variant STREQUAL "per-call0")
            list(APPEND flags -finline-growth-outside-loops=0)
        elseif(variant STREQUAL "per-callee0")
            list(APPEND flags -finline-callee-growth=0)
        endif()
        set(label "${name}${variant}")
        execute_process(COMMAND "${CC}" ${target} ${flags} -emit-llvm -fno-eval-calls
                                "${SOURCE}" -o "${OUTPUT}.${label}.ll"
            RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "${label} failed\n${stdout}\n${stderr}")
        endif()
        file(READ "${OUTPUT}.${label}.ll" ir)
        set(large 1)
        set(paired 0)
        set(small 0)
        if(variant STREQUAL "unlimited")
            set(large 0)
        elseif(variant STREQUAL "per-call0")
            set(small 1)
        elseif(variant STREQUAL "per-callee0")
            set(paired 1)
        endif()
        expect_calls(${label} "${ir}" small_loop churn 0)
        expect_calls(${label} "${ir}" small_rounds churn 0)
        expect_calls(${label} "${ir}" large_loop churn ${large})
        expect_calls(${label} "${ir}" large_rounds churn ${large})
        expect_calls(${label} "${ir}" pair_one blend ${paired})
        expect_calls(${label} "${ir}" pair_two blend ${paired})
        foreach(caller pair_one pair_two pair_three)
            expect_calls(${label} "${ir}" ${caller} blend3 1)
        endforeach()
        foreach(caller pair_one pair_two pair_three nudge_four nudge_five nudge_six)
            expect_calls(${label} "${ir}" ${caller} nudge ${small})
        endforeach()
    endforeach()
endforeach()
