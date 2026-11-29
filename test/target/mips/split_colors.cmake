# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# In split_colors.x, the values of crossing that cross the calls of its loop
# and the one call that changes every s-register keep preserved registers
# stored and reloaded around that call, so that the loop around the first
# call reloads nothing, under o32 on the VR4300 and R3000 and under n64.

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

foreach(config
        "vr4300|-O2;-mprofile=vr4300-o32"
        "r3000|-O2;-mprofile=r3000-o32"
        "n64|-O2;-mprofile=n64")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    compile(${name} ${fields})
    function_body(${name} crossing body)
    loop_around_call("${body}" loop)
    if(loop MATCHES "\n\tl[wd]\t[^\n]*\\(\\$(sp|29)\\)")
        message(FATAL_ERROR "${name} crossing reloads in the loop of its calls\n${body}")
    endif()
    if(NOT body MATCHES "\n\tjal\tscramble\n")
        message(FATAL_ERROR "${name} crossing does not call scramble\n${body}")
    endif()
endforeach()
