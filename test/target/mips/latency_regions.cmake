# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Under a speed goal, release_mix in latency_regions.x keeps the latency
# order of its release body, the second load before the store, although that
# of its unrolled inner loop needs more moves.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -fno-eval-calls ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body name symbol result)
    file(READ "${OUTPUT}.${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

compile(vr4300 -O2 -mprofile=vr4300-o32)
compile(vr4300_O3 -O3 -mprofile=vr4300-o32)
compile(n64 -O2 -mprofile=n64)
foreach(name vr4300 vr4300_O3 n64)
    function_body(${name} release_mix body)
    if(NOT body MATCHES "\tlhu\t[^\n]*\n(\t[^\n]*\n)*\tlhu\t[^\n]*\n(\t[^\n]*\n)*\tsw\t")
        message(FATAL_ERROR
            "${name} release_mix lost its release body's latency order\n${body}")
    endif()
endforeach()
