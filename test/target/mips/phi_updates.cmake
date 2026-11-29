# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The pointer steps of phi_updates.x at -O2 follow the loads through the
# pointers they replace, so that each pointer keeps one register: in
# skip_terms and past_zero every step adds 1 to its own register and no copy
# follows the first load, and copy_text steps its source in place, on the
# VR4300 (o32 and the n64 profile) and the R3000.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
get_filename_component(output_directory "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${output_directory}")

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body name symbol result)
    file(READ "${OUTPUT}.${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:\n" start)
    string(FIND "${assembly}" "\n.end ${symbol}\n" stop)
    if(start LESS 0 OR stop LESS start)
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    math(EXPR length "${stop} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

# Whether every `addiu` by 1 in BODY writes the register it reads.
function(steps_in_place body result)
    string(REGEX MATCHALL "\taddiu\t\\$[a-z0-9]+,\\$[a-z0-9]+,1\n" steps "${body}")
    set(in_place ON)
    foreach(step IN LISTS steps)
        string(REGEX MATCH "\taddiu\t(\\$[a-z0-9]+),(\\$[a-z0-9]+),1\n" match "${step}")
        if(NOT "${CMAKE_MATCH_1}" STREQUAL "${CMAKE_MATCH_2}")
            set(in_place OFF)
        endif()
    endforeach()
    if(NOT steps)
        set(in_place OFF)
    endif()
    set(${result} ${in_place} PARENT_SCOPE)
endfunction()

foreach(config "vr4300|-mprofile=vr4300-o32" "n64|-mprofile=n64"
               "r3000|-mprofile=r3000-o32")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    compile(${name} ${fields})
    foreach(symbol skip_terms past_zero)
        function_body(${name} ${symbol} body)
        steps_in_place("${body}" in_place)
        string(FIND "${body}" "\tlbu\t" load)
        string(SUBSTRING "${body}" ${load} -1 loops)
        # A PHI on a separate return edge can donate a result move to
        # jr. That edge never enters the pointer loop.
        string(REGEX REPLACE "\tjr\t[$]ra\n\tmove\t[^\n]*" "" loops "${loops}")
        if(NOT in_place OR loops MATCHES "\tmove\t")
            message(FATAL_ERROR
                "${name} ${symbol} steps a pointer into another register "
                "before its load\n${body}")
        endif()
    endforeach()
    function_body(${name} copy_text body)
    string(REGEX MATCH "\tlbu\t\\$[a-z0-9]+,0\\((\\$[a-z0-9]+)\\)\n" load "${body}")
    string(REPLACE "$" "\\$" source "${CMAKE_MATCH_1}")
    if(load STREQUAL "" OR NOT body MATCHES "\taddiu\t${source},${source},1\n")
        message(FATAL_ERROR
            "${name} copy_text does not step its source in place\n${body}")
    endif()
endforeach()
