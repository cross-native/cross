# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# How far the first reader of each load in load_latency.x follows it at
# -O2. The VR4300 interlocks a load's next instruction for one cycle, so its
# loads take two cycles: blend reads its word after one independent
# instruction, although the shifts could fill a longer delay, and each load
# of third reads the register that the load before it writes, with no NOP.
# The R3000 does not interlock loads, so no instruction reads a load's
# result right after it, and third waits with NOPs.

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

# For each load of a body, in order, the number of instructions from it to
# the first instruction of its block that reads its result: 1 when the next
# one does, 0 when none does before the block ends or the register changes.
function(reader_distances body result)
    string(REPLACE ";" "," body "${body}")
    string(REPLACE "\n" ";" lines "${body}")
    set(loads 0)
    set(pending "")
    foreach(line IN LISTS lines)
        if(line MATCHES "^[.A-Za-z_$][^\t]*:")
            set(pending "")
            continue()
        endif()
        if(NOT line MATCHES "^\t([a-z0-9.]+)(\t(.*))?$")
            continue()
        endif()
        set(mnemonic "${CMAKE_MATCH_1}")
        set(operands "${CMAKE_MATCH_3}")
        if(mnemonic MATCHES "^\\.")
            continue()
        endif()
        set(sources "${operands}")
        set(target "")
        if(NOT mnemonic MATCHES "^(s[bhwd]|swc1|sdc1|swl|swr|b.*|j|jr|jal|jalr|mtc1|mult.*|dmult.*|div.*|ddiv.*|nop)$")
            string(FIND "${operands}" "," comma)
            if(comma LESS 0)
                set(sources "")
            else()
                string(SUBSTRING "${operands}" 0 ${comma} target)
                math(EXPR comma "${comma} + 1")
                string(SUBSTRING "${operands}" ${comma} -1 sources)
            endif()
        endif()
        set(waiting "")
        foreach(index IN LISTS pending)
            math(EXPR distance_${index} "${distance_${index}} + 1")
            string(REPLACE "$" "\\$" pattern "${register_${index}}")
            if(sources MATCHES "${pattern}([^a-z0-9]|$)")
                set(found_${index} ${distance_${index}})
            elseif(NOT "${target}" STREQUAL "${register_${index}}")
                list(APPEND waiting ${index})
            endif()
        endforeach()
        set(pending "${waiting}")
        if(mnemonic MATCHES "^(lb|lbu|lh|lhu|lw|lwu|ld|lwc1|ldc1)$" AND
           operands MATCHES "^(\\$[a-z0-9]+),")
            set(register_${loads} "${CMAKE_MATCH_1}")
            set(distance_${loads} 0)
            set(found_${loads} 0)
            list(APPEND pending ${loads})
            math(EXPR loads "${loads} + 1")
        endif()
    endforeach()
    set(ordered "")
    if(loads GREATER 0)
        math(EXPR last "${loads} - 1")
        foreach(index RANGE ${last})
            list(APPEND ordered ${found_${index}})
        endforeach()
    endif()
    set(${result} "${ordered}" PARENT_SCOPE)
endfunction()

compile(vr4300 -mprofile=vr4300-o32)
compile(r3000 -mprofile=r3000-o32)

function_body(vr4300 blend body)
reader_distances("${body}" distances)
if(NOT distances STREQUAL "2")
    message(FATAL_ERROR
        "the VR4300 load of blend is not read after exactly one other "
        "instruction (${distances})\n${body}")
endif()

function_body(vr4300 third body)
reader_distances("${body}" distances)
list(GET distances 0 first)
if(NOT first EQUAL 1 OR body MATCHES "\tnop\n")
    message(FATAL_ERROR
        "the first VR4300 load of third is not read by the next "
        "instruction, or third waits with a NOP (${distances})\n${body}")
endif()

foreach(symbol blend third)
    function_body(r3000 ${symbol} body)
    reader_distances("${body}" distances)
    if(NOT distances OR "1" IN_LIST distances)
        message(FATAL_ERROR
            "an R3000 load of ${symbol} is read by the next instruction "
            "(${distances})\n${body}")
    endif()
endforeach()
function_body(r3000 third body)
if(NOT body MATCHES "\tlw\t[^\n]*\n\tnop\n\tlw\t")
    message(FATAL_ERROR "the R3000 loads of third do not wait with a NOP\n${body}")
endif()
