# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The loads of rename_registers.x at -O2, with and without
# -frename-registers. On the VR4300, which interlocks a load's next
# instruction, renaming leaves no load of translate_rows or add_weighted
# read by the next instruction, and fewer such loads in fold_words and
# under the n64 profile, where -mfix4300 keeps multiplies apart. The R3000
# does not interlock loads, so renaming leaves fewer NOPs after them,
# translate_rows_wide's FR=0 pairs included.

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

# The loads of a body that the next instruction reads, and its NOPs.
function(load_waits body adjacent nops)
    string(REPLACE ";" "," body "${body}")
    string(REPLACE "\n" ";" lines "${body}")
    set(count 0)
    set(empty 0)
    set(loaded "")
    foreach(line IN LISTS lines)
        if(NOT line MATCHES "^\t([a-z0-9.]+)(\t(.*))?$")
            continue()
        endif()
        set(mnemonic "${CMAKE_MATCH_1}")
        set(operands "${CMAKE_MATCH_3}")
        if(mnemonic MATCHES "^\\.")
            continue()
        endif()
        if(mnemonic STREQUAL "nop")
            math(EXPR empty "${empty} + 1")
        endif()
        set(sources "${operands}")
        if(NOT mnemonic MATCHES "^(s[bhwd]|swc1|sdc1|b.*|j|jr|jal|jalr|mtc1|dmtc1|c\\..*|mult.*|div.*)$")
            string(FIND "${operands}" "," comma)
            if(comma LESS 0)
                set(sources "")
            else()
                math(EXPR comma "${comma} + 1")
                string(SUBSTRING "${operands}" ${comma} -1 sources)
            endif()
        endif()
        if(NOT loaded STREQUAL "")
            string(REPLACE "$" "\\$" pattern "${loaded}")
            if(sources MATCHES "${pattern}([^a-z0-9]|$)")
                math(EXPR count "${count} + 1")
            endif()
        endif()
        set(loaded "")
        if(mnemonic MATCHES "^(lb|lbu|lh|lhu|lw|lwu|ld|lwc1|ldc1)$" AND
           operands MATCHES "^(\\$[a-z0-9]+),")
            set(loaded "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    set(${adjacent} ${count} PARENT_SCOPE)
    set(${nops} ${empty} PARENT_SCOPE)
endfunction()

foreach(profile vr4300-o32 n64 r3000-o32)
    compile(${profile} -mprofile=${profile})
    compile(${profile}-off -mprofile=${profile} -fno-rename-registers)
endforeach()

foreach(symbol translate_rows add_weighted fold_words)
    foreach(profile vr4300-o32 n64)
        function_body(${profile} ${symbol} renamed)
        function_body(${profile}-off ${symbol} kept)
        load_waits("${renamed}" renamed_waits renamed_nops)
        load_waits("${kept}" kept_waits kept_nops)
        if(NOT renamed_waits LESS kept_waits)
            message(FATAL_ERROR
                "${profile} ${symbol} reads ${renamed_waits} loads right after "
                "them with -frename-registers, ${kept_waits} without\n"
                "${renamed}\n${kept}")
        endif()
    endforeach()
endforeach()

foreach(symbol translate_rows add_weighted)
    function_body(vr4300-o32 ${symbol} body)
    load_waits("${body}" waits nops)
    if(NOT waits EQUAL 0)
        message(FATAL_ERROR
            "VR4300 ${symbol} reads ${waits} loads right after them\n${body}")
    endif()
endforeach()

foreach(symbol translate_rows translate_rows_wide add_weighted fold_words)
    function_body(r3000-o32 ${symbol} renamed)
    function_body(r3000-o32-off ${symbol} kept)
    load_waits("${renamed}" renamed_waits renamed_nops)
    load_waits("${kept}" kept_waits kept_nops)
    if(NOT renamed_waits EQUAL 0 OR NOT renamed_nops LESS kept_nops)
        message(FATAL_ERROR
            "R3000 ${symbol} has ${renamed_nops} NOPs with -frename-registers, "
            "${kept_nops} without, and ${renamed_waits} loads read next\n"
            "${renamed}\n${kept}")
    endif()
endforeach()
