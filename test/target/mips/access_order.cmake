# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The load orders of access_order.x at -O2:
# - under the n64 profile, whose floating operations may trap, and
#   -ffp-exception-behavior=strict, the load of an object's element runs
#   before the addition that precedes it in the source, and the load through
#   a pointer after it; under maytrap and the default ignore, both before;
# - each copy into the local loads a coordinate before it stores the one
#   before it, as the calls that reach the local do not keep its address,
#   so that no store waits for its load;
# - relative's differences after the call wait on at most one load.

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

# The loads of a body whose result the next instruction reads, other than
# loads in a delay slot and loads that end a block.
function(adjacent_uses body result)
    string(REPLACE ";" "," body "${body}")
    string(REPLACE "\n" ";" lines "${body}")
    set(count 0)
    set(loaded "")
    set(branch OFF)
    foreach(line IN LISTS lines)
        if(line MATCHES "^[.A-Za-z_$][^\t]*:")
            set(loaded "")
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
        if(NOT loaded STREQUAL "")
            set(sources "${operands}")
            if(NOT mnemonic MATCHES "^(s[bhwd]|swc1|sdc1|b.*|c\\..*|jr|jalr|mtc1|mult.*|dmult.*|div.*|ddiv.*)$")
                string(FIND "${operands}" "," comma)
                math(EXPR comma "${comma} + 1")
                string(SUBSTRING "${operands}" ${comma} -1 sources)
            endif()
            string(REPLACE "$" "\\$" pattern "${loaded}")
            if(sources MATCHES "${pattern}([^a-z0-9]|$)")
                math(EXPR count "${count} + 1")
            endif()
        endif()
        set(loaded "")
        if(NOT branch AND mnemonic MATCHES "^(lb|lbu|lh|lhu|lw|lwu|ld|lwc1|ldc1)$" AND
           operands MATCHES "^(\\$[a-z0-9]+),")
            set(loaded "${CMAKE_MATCH_1}")
        endif()
        if(mnemonic MATCHES "^(b.*|j|jal|jr|jalr)$")
            set(branch ON)
        else()
            set(branch OFF)
        endif()
    endforeach()
    set(${result} ${count} PARENT_SCOPE)
endfunction()

foreach(config "n64|-mprofile=n64;-ffp-exception-behavior=strict"
               "n64-maytrap|-mprofile=n64;-ffp-exception-behavior=maytrap"
               "n64-ignore|-mprofile=n64" "o32|-mprofile=vr4300-o32")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    compile(${name} -O2 ${fields})

    if(name MATCHES "^n64")
        function_body(${name} object_after_sum body)
        string(FIND "${body}" "%lo(weights+8)" load)
        string(FIND "${body}" "\tadd.s\t" add)
        if(load EQUAL -1 OR add EQUAL -1 OR NOT load LESS add)
            message(FATAL_ERROR "${name} object_after_sum loads the weight after the addition\n${body}")
        endif()
        function_body(${name} pointer_after_sum body)
        string(REGEX MATCH "\tlwc1\t\\$f[0-9]+,8\\(\\$a2\\)" pointer_load "${body}")
        string(FIND "${body}" "${pointer_load}" load)
        string(FIND "${body}" "\tadd.s\t" add)
        if(name STREQUAL n64 AND (pointer_load STREQUAL "" OR NOT add LESS load))
            message(FATAL_ERROR "${name} pointer_after_sum loads through the pointer before the addition\n${body}")
        elseif(NOT name STREQUAL n64 AND (pointer_load STREQUAL "" OR NOT load LESS add))
            message(FATAL_ERROR "${name} pointer_after_sum loads through the pointer after the addition\n${body}")
        endif()
    endif()

    foreach(symbol copy_spread copy_walk)
        function_body(${name} ${symbol} body)
        string(REGEX MATCHALL "\t(lwc1|swc1)\t" accesses "${body}")
        string(REPLACE "\t" "" accesses "${accesses}")
        if(NOT accesses MATCHES "^lwc1;lwc1;swc1;lwc1;swc1;swc1$")
            message(FATAL_ERROR "${name} ${symbol} does not load each coordinate before storing the one before it: ${accesses}\n${body}")
        endif()
    endforeach()

    function_body(${name} relative body)
    adjacent_uses("${body}" waits)
    if(waits GREATER 1)
        message(FATAL_ERROR "${name} relative uses ${waits} loads right after them\n${body}")
    endif()
endforeach()
