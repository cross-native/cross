# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The loads of struct_path.x on VR4300 at -O2: with -fstrict-aliasing the
# count of `unrelated`, `cast_through`, and `byte_member` is loaded before
# their loops and `forwarded` loads it once; `nested`, `shared`, `raw_bytes`,
# and `loose_store` load it in their loops, and `loose_member` and
# `loose_element` load their key again after their store. With
# -fno-strict-aliasing every loop loads it and `forwarded` loads it twice.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

function(compile name)
    execute_process(COMMAND "${CC}" -S -mprofile=vr4300-o32 -O2 ${ARGN} "${SOURCE}"
                            -o "${OUTPUT}.${name}.s"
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

# Whether a loop of `symbol` loads the halfword at `offset`($a0): a loop
# runs from a label to a later branch back to it.
function(loads_in_loop name symbol offset result)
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
        if(loop MATCHES "\n\tlhu\t\\$[a-z0-9]+,${offset}\\(\\$a0\\)")
            set(found TRUE)
        endif()
    endforeach()
    if(loops EQUAL 0)
        message(FATAL_ERROR "${name}: ${symbol} has no loop\n${text}")
    endif()
    set(${result} ${found} PARENT_SCOPE)
endfunction()

function(expect_loop name symbol offset wanted)
    loads_in_loop(${name} ${symbol} ${offset} found)
    if(NOT found STREQUAL wanted)
        body(${name} ${symbol} text)
        message(FATAL_ERROR "${name}: ${symbol} loads ${offset}($a0) in its loop: ${found}\n${text}")
    endif()
endfunction()

function(expect_loads name symbol offset count)
    body(${name} ${symbol} text)
    string(REGEX MATCHALL "\n\tlhu\t\\$[a-z0-9]+,${offset}\\(\\$a0\\)" loads "${text}")
    list(LENGTH loads found)
    if(NOT found EQUAL count)
        message(FATAL_ERROR "${name}: ${symbol} loads ${offset}($a0) ${found} times, not ${count}\n${text}")
    endif()
endfunction()

compile(strict)
compile(plain -fno-strict-aliasing)
foreach(symbol unrelated cast_through byte_member)
    expect_loop(strict ${symbol} 4 FALSE)
    expect_loop(plain ${symbol} 4 TRUE)
endforeach()
foreach(case "nested|0" "shared|0" "raw_bytes|4" "loose_store|4")
    string(REPLACE "|" ";" fields "${case}")
    list(GET fields 0 symbol)
    list(GET fields 1 offset)
    expect_loop(strict ${symbol} ${offset} TRUE)
endforeach()
expect_loads(strict forwarded 4 1)
expect_loads(plain forwarded 4 2)
expect_loads(strict loose_member 0 2)
expect_loads(strict loose_element 8 2)
