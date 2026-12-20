# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The inliner's size estimate on x86-64, MIPS, and AArch64: at -O2 a helper
# that adds three loaded fields is no larger than its call, so it is inlined
# outside loops, and a helper with output parameters and a loop is inlined
# in a loop. -O3 inlines all of them, -Os keeps the field helper, and
# -finline-growth-outside-loops=0 with -finline-callee-growth=0 keeps every
# call that would grow the group, where a constant mode still leaves one arm
# of a helper and helpers that are no larger than their calls together with
# their bodies are inlined. Recursive calls stay. A count of - is not
# checked.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

# Expects CALLER to call the helper NAME (a static function) COUNT times.
function(expect_calls label ir caller name count)
    if(count STREQUAL "-")
        return()
    endif()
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
    foreach(level O2 O3 Os O2-growth0)
        set(flags -${level})
        if(level STREQUAL "O2-growth0")
            set(flags -O2 -finline-growth-outside-loops=0 -finline-callee-growth=0)
        endif()
        set(label "${name}${level}")
        execute_process(COMMAND "${CC}" ${target} ${flags} -emit-llvm -fno-eval-calls
                                "${SOURCE}" -o "${OUTPUT}.${label}.ll"
            RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "${label} failed\n${stdout}\n${stderr}")
        endif()
        file(READ "${OUTPUT}.${label}.ll" ir)
        if(level STREQUAL "O2")
            set(counts 0 0 - - 0 0 0)
        elseif(level STREQUAL "O3")
            set(counts 0 0 0 0 0 0 0)
        elseif(level STREQUAL "Os")
            set(counts 2 1 2 2 1 0 0)
        else()
            set(counts 2 0 3 2 0 0 0)
        endif()
        list(GET counts 0 outside)
        list(GET counts 1 looped)
        list(GET counts 2 shaped)
        list(GET counts 3 digest)
        list(GET counts 4 digest_looped)
        list(GET counts 5 accumulate)
        list(GET counts 6 fill)
        expect_calls(${label} "${ir}" vectors_outside vec_add ${outside})
        expect_calls(${label} "${ir}" vectors_loop vec_add ${looped})
        expect_calls(${label} "${ir}" modes shaped ${shaped})
        expect_calls(${label} "${ir}" outputs digest ${digest})
        expect_calls(${label} "${ir}" outputs_loop digest ${digest_looped})
        expect_calls(${label} "${ir}" locals accumulate ${accumulate})
        expect_calls(${label} "${ir}" locals fill_span ${fill})
        expect_calls(${label} "${ir}" recursion tri 1)
    endforeach()
endforeach()
