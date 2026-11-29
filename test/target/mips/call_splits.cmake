# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Where call_splits.x's split values go at -O2:
# - outer_values' inner loop stores only values that it changes: the values
#   of the outer pass are stored once in that pass, before the inner loop;
# - local_address forms the local's address again after the call instead
#   of reloading it from the frame.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -fno-eval-calls --print-machine-after=materialize-call-splits ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
    if(name STREQUAL "o32")
        string(FIND "${stderr}" "function paired_calls\n" start)
        if(start EQUAL -1)
            message(FATAL_ERROR "missing paired_calls Machine IR after call splitting")
        endif()
        string(SUBSTRING "${stderr}" ${start} -1 tail)
        string(FIND "${tail}" "\nfunction " stop)
        string(SUBSTRING "${tail}" 0 ${stop} body)
        string(REPLACE "call @touch" ";" intervals "${body}")
        list(LENGTH intervals calls_plus_one)
        if(NOT calls_plus_one EQUAL 3)
            message(FATAL_ERROR "expected two calls in paired_calls")
        endif()
        list(GET intervals 0 before)
        list(GET intervals 1 between)
        list(GET intervals 2 after)
        string(REGEX MATCHALL [[mips\.store slot[0-9]+:i32, %[0-9]+:i32\(\$[a-z0-9]+\)]] stores "${before}")
        set(kept FALSE)
        foreach(store IN LISTS stores)
            string(REGEX MATCH [[(slot[0-9]+:i32), (%[0-9]+):i32\(\$([a-z0-9]+)\)]] parts "${store}")
            set(slot "${CMAKE_MATCH_1}")
            set(saved "${CMAKE_MATCH_2}")
            set(unit "${CMAKE_MATCH_3}")
            set(reload "([%][0-9]+):i32[(][$]${unit}[)] = mips[.]load[.]signed ${slot} load")
            if(after MATCHES "${reload}")
                set(restored "${CMAKE_MATCH_1}")
                if(NOT saved STREQUAL restored AND NOT between MATCHES "${reload}")
                    set(kept TRUE)
                endif()
            endif()
        endforeach()
        if(NOT kept)
            message(FATAL_ERROR "no physical save and deferred reload across paired calls")
        endif()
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

# The loop around the first call: from the last label before it through the
# branch back to that label and its delay slot.
function(loop_around_call body result)
    string(FIND "${body}" "\tjal\t" call)
    string(SUBSTRING "${body}" 0 ${call} head)
    string(REGEX MATCHALL "\n\\.L[A-Za-z0-9_.]+:" labels "${head}")
    list(GET labels -1 label)
    string(REGEX REPLACE "^\n(.*):$" "\\1" label "${label}")
    string(FIND "${body}" "\n${label}:" start)
    string(SUBSTRING "${body}" ${start} -1 tail)
    string(REPLACE "." "\\." pattern "${label}")
    string(REGEX MATCH "^.*,${pattern}\n[^\n]*\n" loop "${tail}")
    if(loop STREQUAL "")
        message(FATAL_ERROR "no branch back to ${label}\n${body}")
    endif()
    set(${result} "${loop}" PARENT_SCOPE)
endfunction()

foreach(config "o32|-mprofile=vr4300-o32" "n64|-mprofile=n64")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    compile(${name} -O2 ${fields})

    # Each register that the inner loop stores to the frame, it also writes
    # with an operation other than a reload.
    function_body(${name} outer_values body)
    loop_around_call("${body}" loop)
    string(REGEX MATCHALL "\n\t(sw|sd)\t\\$[a-z0-9]+,[0-9]+\\(\\$sp\\)" stores "${loop}")
    if(stores STREQUAL "")
        message(FATAL_ERROR "${name} outer_values' inner loop splits nothing\n${loop}")
    endif()
    foreach(store IN LISTS stores)
        string(REGEX MATCH "\\$[a-z0-9]+" register "${store}")
        string(REPLACE "$" "\\$" register "${register}")
        if(NOT loop MATCHES "\n\t(addu|addiu|subu|xor|or|and|sll|srl|move)\t${register},")
            message(FATAL_ERROR
                "${name} outer_values' inner loop stores ${register}, which it does not change\n${loop}")
        endif()
    endforeach()

    # The loop forms the cells' address again after a call and loads no
    # address of the frame from it.
    function_body(${name} local_address body)
    loop_around_call("${body}" loop)
    if(NOT loop MATCHES "\n\taddiu\t\\$[a-z0-9]+,\\$sp,[0-9]+\n")
        message(FATAL_ERROR "${name} local_address does not form the address again\n${loop}")
    endif()
endforeach()
