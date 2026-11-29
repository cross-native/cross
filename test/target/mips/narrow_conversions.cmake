# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The loads that test/target/mips/narrow_conversions.x converts reach
# MTC1 without another extension, on o32 and n64; a truncated sum keeps
# its extension.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(body label function variable)
    file(READ "${OUTPUT}-${label}.s" assembly)
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.end ${function}\n" end)
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "${label}: no function ${function}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    set(${variable} "${text}" PARENT_SCOPE)
endfunction()

function(count text pattern variable)
    string(REGEX MATCHALL "${pattern}" matches "${text}")
    list(LENGTH matches found)
    set(${variable} ${found} PARENT_SCOPE)
endfunction()

foreach(profile vr4300-o32 n64 r3000-o32)
    execute_process(COMMAND "${CC}" -S -O2 -mprofile=${profile} "${SOURCE}"
                            -o "${OUTPUT}-${profile}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${profile} failed to compile\n${stdout}\n${stderr}")
    endif()
    foreach(function halves bytes)
        body(${profile} ${function} text)
        count("${text}" "\t(sra|andi)\t" extensions)
        if(NOT extensions EQUAL 0)
            message(FATAL_ERROR "${profile}: ${function} extends a loaded value again\n${text}")
        endif()
    endforeach()
    body(${profile} wrapped text)
    count("${text}" "\tsra\t" signed)
    body(${profile} unsigned_wrapped text)
    count("${text}" "\tandi\t" unsigned)
    if(NOT signed EQUAL 1 OR NOT unsigned EQUAL 1)
        message(FATAL_ERROR "${profile}: a truncated sum is not extended once\n"
                "${text}")
    endif()
endforeach()
