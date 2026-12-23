# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A loop counter that one path changes keeps one register, so the branches
# that skip to the update run it in their delay slots instead of a copy.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(count_copies result)
    execute_process(COMMAND "${CC}" -S -mprofile=vr4300-o32 ${ARGN} "${SOURCE}" -o "${OUTPUT}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${ARGN} failed to compile\n${out}\n${err}")
    endif()
    file(READ "${OUTPUT}.s" assembly)
    string(FIND "${assembly}" "\nscan_ids:\n" start)
    string(FIND "${assembly}" "\n.end scan_ids" end)
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "no scan_ids in\n${assembly}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    string(REPLACE ";" "," text "${text}")
    string(REGEX MATCHALL "\tbeql\t[^\n]*\n\tmove\t" copies "${text}")
    list(LENGTH copies found)
    set(${result} ${found} PARENT_SCOPE)
endfunction()

foreach(level -O2 -Os)
    count_copies(merged ${level})
    count_copies(separate ${level} -fno-cprop-registers)
    if(NOT merged EQUAL 0 OR separate LESS 3)
        message(FATAL_ERROR "${level}: ${merged} copies in branch slots, ${separate} without merging")
    endif()
endforeach()
