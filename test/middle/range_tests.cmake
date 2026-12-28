# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Two tests of one integer that pass for one range of values compile to one
# comparison or one masked equality.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

execute_process(
    COMMAND "${CC}" -S -O2 -fno-eval-calls -target x86_64-unknown-linux-gnu
            "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "range test compilation failed\n${stdout}\n${stderr}")
endif()
file(READ "${OUTPUT}.s" assembly)

function(comparisons function expected)
    string(FIND "${assembly}" "\n${function}:\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "no assembly for ${function}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 text)
    string(FIND "${text}" "\n.size ${function}," end)
    string(SUBSTRING "${text}" 0 ${end} text)
    string(REGEX MATCHALL "\t(cmp|test)[bwlq]\t" found "${text}")
    list(LENGTH found count)
    if(NOT count EQUAL expected)
        message(FATAL_ERROR
            "${function} has ${count} comparisons, not ${expected}\n${text}")
    endif()
endfunction()

foreach(function digits exponent masked selected retested outside inside mirrored pair neither ends three shifted
                 around_sign extremes nan64 number32 nan_branch whole_field)
    comparisons(${function} 1)
endforeach()
comparisons(gap 1)
comparisons(everything 0)
comparisons(nothing 0)
comparisons(short_ladder 1)
if(NOT assembly MATCHES "cmpl[ 	]+[$](30|31)," OR NOT assembly MATCHES "jump[.]table")
    message(FATAL_ERROR "expected an immediate comparison and a jump table\n${assembly}")
endif()

execute_process(
    COMMAND "${CC}" -S -Os -fno-eval-calls -target x86_64-unknown-linux-gnu
            "${SOURCE}" -o -
    OUTPUT_VARIABLE assembly COMMAND_ERROR_IS_FATAL ANY)
comparisons(long_ladder 1)
