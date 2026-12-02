# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile mode)
    set(path "${OUTPUT}/${mode}.s")
    execute_process(COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32
        ${ARGN} "${SOURCE}" -o "${path}"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${mode} failed to compile\n${stdout}\n${stderr}")
    endif()
    file(READ "${path}" assembly)
    foreach(name walk_back encode_digits)
        string(FIND "${assembly}" "\n${name}:\n" first)
        string(FIND "${assembly}" "\n.end ${name}\n" last)
        if(first EQUAL -1 OR last EQUAL -1)
            message(FATAL_ERROR "${mode} lacks ${name}")
        endif()
        math(EXPR length "${last} - ${first}")
        string(SUBSTRING "${assembly}" ${first} ${length} body)
        set("${mode}_${name}" "${body}" PARENT_SCOPE)
    endforeach()
endfunction()

compile(default)
compile(indexed -fno-ivopts)
compile(ordinary -mno-branch-likely)
compile(no_delay -fno-delayed-branch)

# Only the start forms an indexed element address. Both exit routes
# store through the current pointer.
string(REGEX MATCHALL "\tsll\t[^\n]+,3\n" shifts "${default_walk_back}")
list(LENGTH shifts shift_count)
if(NOT shift_count EQUAL 1 OR NOT default_walk_back MATCHES "\taddiu\t[^\n]+,-8\n")
    message(FATAL_ERROR "the walk should form its address once\n${default_walk_back}")
endif()
string(REGEX MATCHALL "\tsll\t[^\n]+,3\n" shifts "${indexed_walk_back}")
list(LENGTH shifts shift_count)
if(shift_count LESS 2)
    message(FATAL_ERROR "the indexed walk should form its address again\n${indexed_walk_back}")
endif()

# The quotient move is taken-only. The zero-quotient path uses the
# count and a separate continuation to the padding loop.
set(copy_in_likely_slot "\tbnel\t[$][a-z0-9]+,[$]zero,[^\n]+\n\tmove\t[^\n]+\n")
if(NOT default_encode_digits MATCHES "${copy_in_likely_slot}")
    message(FATAL_ERROR "the latch should issue its copy in a likely slot\n${default_encode_digits}")
endif()
if(ordinary_encode_digits MATCHES "${copy_in_likely_slot}" OR
   no_delay_encode_digits MATCHES "${copy_in_likely_slot}")
    message(FATAL_ERROR "the latch used a disabled likely slot")
endif()
