# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The loads of positional_aliasing.x on VR4300 at -O2. With
# -fstrict-aliasing each `*_apart` function loads its member once, since no
# placement of its record brings the stored bytes onto it, and the loop of
# `count_marked` keeps its bound across stores to defined counters, made
# directly and by a callee, and `call_apart` its member across a callee's
# store to another member; the `*_meet` functions, `array_unknown`, and
# `loose_meet` load again after their stores. With -fno-strict-aliasing
# every function loads again.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

function(compile name)
    execute_process(COMMAND "${CC}" -S -mprofile=vr4300-o32 -O2 -DFIXED_GAUGE=0x80600000
                            ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
                    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: cc ${ARGN} failed\n${out}${err}")
    endif()
endfunction()

# The text of `symbol` from its label to its .end.
function(body name symbol result)
    file(READ "${OUTPUT}.${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name}: no function ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" "\n.end ${symbol}" length)
    string(SUBSTRING "${tail}" 0 ${length} text)
    set(${result} "${text}" PARENT_SCOPE)
endfunction()

# Whether `symbol` loads a word at `offset` from `base` `count` times.
function(expect_loads name symbol offset base count)
    body(${name} ${symbol} text)
    string(REGEX MATCHALL "\n\tlw\t\\$[a-z0-9]+,${offset}\\(\\$${base}\\)" loads "${text}")
    list(LENGTH loads found)
    if(NOT found EQUAL count)
        message(FATAL_ERROR "${name}: ${symbol} loads ${offset}(${base}) ${found} times, not ${count}\n${text}")
    endif()
endfunction()

# Whether a loop of `symbol` loads a word at `offset`: a loop runs from a
# label to a later branch back to it.
function(expect_loop name symbol offset wanted)
    body(${name} ${symbol} text)
    string(REGEX MATCHALL "\n\tb[a-z]*\t[^\n]*,\\.L[^\n,]+\n" branches "${text}")
    set(found FALSE)
    set(loops 0)
    foreach(branch IN LISTS branches)
        string(REGEX MATCH ",(\\.L[^\n,]+)\n$" target "${branch}")
        string(FIND "${text}" "\n${CMAKE_MATCH_1}:\n" label)
        string(FIND "${text}" "${branch}" at)
        if(label EQUAL -1 OR label GREATER at)
            continue()
        endif()
        math(EXPR loops "${loops} + 1")
        math(EXPR length "${at} - ${label}")
        string(SUBSTRING "${text}" ${label} ${length} loop)
        if(loop MATCHES "\n\tlw\t\\$[a-z0-9]+,${offset}\\(")
            set(found TRUE)
        endif()
    endforeach()
    if(loops EQUAL 0)
        message(FATAL_ERROR "${name}: ${symbol} has no loop\n${text}")
    endif()
    if(NOT found STREQUAL wanted)
        message(FATAL_ERROR "${name}: ${symbol} loads ${offset} in its loop: ${found}\n${text}")
    endif()
endfunction()

compile(strict)
compile(plain -fno-strict-aliasing -DNO_STRICT_ALIASING)
foreach(case "spec_apart|4|a0" "nested_apart|4|a0" "array_apart|4|a0" "union_apart|0|a0"
             "defined_apart|4|a0" "holder_apart|8|a0" "counter_apart|0|a0"
             "local_apart|32|[astv][0-9]" "call_apart|4|[astv][0-9]"
             "bytes_apart|0|a0" "packet_bytes_apart|0|a0")
    string(REPLACE "|" ";" fields "${case}")
    list(GET fields 0 symbol)
    list(GET fields 1 offset)
    list(GET fields 2 base)
    expect_loads(strict ${symbol} ${offset} "${base}" 1)
    expect_loads(plain ${symbol} ${offset} "${base}" 2)
endforeach()
foreach(case "spec_meet|4|a0" "nested_meet|4|a0" "frame_meet|0|a0" "array_meet|4|a0"
             "array_unknown|0|a0" "union_meet|4|a0" "loose_meet|4|a0" "defined_meet|4|a0"
             "fixed_meet|4|a0" "call_meet|0|[astv][0-9]")
    string(REPLACE "|" ";" fields "${case}")
    list(GET fields 0 symbol)
    list(GET fields 1 offset)
    list(GET fields 2 base)
    expect_loads(strict ${symbol} ${offset} "${base}" 2)
endforeach()
expect_loop(strict count_marked 4 FALSE)
expect_loop(plain count_marked 4 TRUE)
