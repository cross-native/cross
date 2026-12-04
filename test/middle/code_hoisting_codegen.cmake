# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The scaled index of test/middle/code_hoisting.x is computed once (two
# shifts on MIPS) where every arm addresses the element, with
# -fcode-hoisting at -O2, and in each arm without it; the divisions of
# `divided` stay in their arms.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -mprofile=n64 -O2 -fno-eval-calls ${ARGN} "${SOURCE}"
                -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(count_in name symbol pattern variable)
    file(READ "${OUTPUT}-${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    string(REGEX MATCHALL "${pattern}" matches "${body}")
    list(LENGTH matches count)
    set(${variable} ${count} PARENT_SCOPE)
    set(body "${body}" PARENT_SCOPE)
endfunction()

compile(hoisted)
compile(kept -fno-code-hoisting)
foreach(symbol pick chain after_effects)
    count_in(hoisted ${symbol} "\tsll\t" shifts)
    if(NOT shifts EQUAL 2)
        message(FATAL_ERROR "${symbol}: ${shifts} shifts with -fcode-hoisting, expected 2\n${body}")
    endif()
    count_in(kept ${symbol} "\tsll\t" shifts)
    if(NOT shifts GREATER 2)
        message(FATAL_ERROR "${symbol}: ${shifts} shifts with -fno-code-hoisting, expected more than 2\n${body}")
    endif()
endforeach()
count_in(hoisted divided "\tdiv\t" divisions)
if(NOT divisions EQUAL 2)
    message(FATAL_ERROR "divided: ${divisions} divisions, expected one in each arm\n${body}")
endif()

# Keep the address PHI when both incoming addresses already feed loads.
# A fifth multiply would recompute the address for the final field.
foreach(level O1 Og)
    compile(${level} -${level})
    count_in(${level} chain "\tmultu\t" scales)
    if(NOT scales EQUAL 4)
        message(FATAL_ERROR "chain: -${level} emits ${scales} address multiplies, expected 4\n${body}")
    endif()
endforeach()
