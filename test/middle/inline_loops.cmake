# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A call outside every loop of its caller is inlined only within
# -finline-growth-outside-loops (40 from -O2) or, for its callee's calls
# together, -finline-callee-growth, and a call in a loop within
# -finline-limit.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(check label kept_once kept_loop)
    execute_process(COMMAND "${CC}" -emit-llvm -fno-eval-calls ${ARGN} "${SOURCE}"
                            -o "${OUTPUT}.${label}.ll"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}.${label}.ll" ir)
    foreach(caller scramble_once scramble_loop scramble_rare scramble_guarded)
        string(REGEX MATCH "define [^@]*@\"${caller}\"\\([^}]*}" body "${ir}")
        if(body STREQUAL "")
            message(FATAL_ERROR "${label}: no ${caller}\n${ir}")
        endif()
        if(caller STREQUAL "scramble_once")
            set(kept ${kept_once})
        elseif(caller STREQUAL "scramble_guarded" AND label MATCHES "-(guard|unit)$")
            set(kept TRUE)
        elseif(caller STREQUAL "scramble_rare" AND label MATCHES "-unit$")
            set(kept TRUE)
        else()
            set(kept ${kept_loop})
        endif()
        if(kept AND NOT body MATCHES "call [^\n]*scramble\"")
            message(FATAL_ERROR "${label}: ${caller} inlined scramble\n${body}")
        elseif(NOT kept AND body MATCHES "call [^\n]*scramble\"")
            message(FATAL_ERROR "${label}: ${caller} kept its call of scramble\n${body}")
        endif()
        if(body MATCHES "call [^\n]*doubled\"")
            message(FATAL_ERROR "${label}: ${caller} kept its call of doubled\n${body}")
        endif()
    endforeach()
endfunction()

check(O2 FALSE FALSE -O2)
check(O3 FALSE FALSE -O3)
check(O2-little-growth TRUE FALSE -O2 -finline-growth-outside-loops=8)
check(O3-no-growth TRUE FALSE -O3 -finline-growth-outside-loops=0 -finline-callee-growth=0)
check(Os TRUE TRUE -Os)
# A larger per-call limit still leaves the group growth test in force.
check(Os-limit TRUE TRUE -Os -finline-limit=48)
check(Oz-limit TRUE TRUE -Oz -finline-limit=48)
check(Os-growth FALSE FALSE -Os -finline-limit=48 -finline-callee-growth=1024)

# The percentage buys 16 estimated instructions. The loop call ranks
# first and costs ten. A byte allowance of the same nominal size also
# has to cover the transfers and a possible copy of the inlined body.
set(unit -finline-unit-growth=1 -flarge-unit-insns=1600)
check(O2-unit TRUE FALSE -O2 ${unit})
check(O3-unit TRUE FALSE -O3 ${unit})
check(O3-tight TRUE TRUE -O3 -finline-unit-growth=1 -flarge-unit-insns=900)
check(O3-bytes TRUE TRUE -O3 ${unit} -finline-group-allowance=64)

# With room for three calls, the guarded call that inlining exposes stays:
# it takes the smallest share of its function's time.
check(O3-guard FALSE FALSE -O3 -finline-unit-growth=1 -flarge-unit-insns=3000)
