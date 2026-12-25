# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -O2 ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body name symbol result)
    file(READ "${OUTPUT}.${name}.s" assembly)
    string(REGEX MATCH "\n${symbol}:\n[^@]*[.]end[\t ]+${symbol}\n" body "${assembly}")
    if(body STREQUAL "")
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

function(expect name symbol)
    function_body(${name} ${symbol} body)
    cmake_parse_arguments(PARSE_ARGV 2 expect "" "" "MATCH;REJECT")
    foreach(pattern IN LISTS expect_MATCH)
        if(NOT body MATCHES "${pattern}")
            message(FATAL_ERROR "${name} ${symbol} lacks '${pattern}'\n${body}")
        endif()
    endforeach()
    foreach(pattern IN LISTS expect_REJECT)
        if(body MATCHES "${pattern}")
            message(FATAL_ERROR "${name} ${symbol} has '${pattern}'\n${body}")
        endif()
    endforeach()
endfunction()

set(o32 -mprofile=vr4300-o32)
set(n64 -mprofile=mips64-n64 -mabi=n64)
compile(o32 ${o32})
compile(o32_no_slsr ${o32} -fno-tree-slsr)
compile(o32_cisc ${o32} -mrisc-cisc-balance=100)
compile(n64 ${n64})
compile(n64_no_slsr ${n64} -fno-tree-slsr)

# A right-shifted index whose skipped bits are clear addresses bytes by a
# shorter shift; -fno-tree-slsr and CISC costs keep the scale.
set(scale "[\t ]d?sll[\t ][^\n]*,1\n")
foreach(variant o32 n64)
    expect(${variant} shifted_halfword MATCH "[\t ]srl[\t ][^\n]*,15\n" REJECT "${scale}")
    expect(${variant} shifted_word MATCH "[\t ]srl[\t ][^\n]*,2\n" REJECT "[\t ]d?sll[\t ][^\n]*,2\n")
    expect(${variant} halved_halfword REJECT "[\t ]d?s[rl]l[\t ]")
    expect(${variant} unaligned_halfword MATCH "[\t ]srl[\t ][^\n]*,15\n" "[\t ]andi[\t ][^\n]*,126\n" REJECT "${scale}")
    expect(${variant} middle_byte MATCH "[\t ]srl[\t ][^\n]*,6\n" "[\t ]andi[\t ][^\n]*,1020\n" REJECT "[\t ]d?sll[\t ][^\n]*,2\n")
    expect(${variant} low_bits MATCH "[\t ]sll[\t ][^\n]*,1\n" "[\t ]andi[\t ][^\n]*,252\n" REJECT "[\t ]srl[\t ]")
    expect(${variant}_no_slsr unaligned_halfword MATCH "[\t ]srl[\t ][^\n]*,16\n" "${scale}")
    expect(${variant}_no_slsr shifted_halfword MATCH "[\t ]srl[\t ][^\n]*,16\n" "${scale}")
endforeach()
expect(o32_cisc shifted_halfword MATCH "${scale}")
# An index as wide as the address folds without the zero extension.
expect(n64 shifted_wide MATCH "[\t ]dsrl[\t ][^\n]*,31\n" REJECT "${scale}")
# A left shift takes the scale too, unless a wider address needs its low
# 32 bits first.
foreach(symbol quad_word quad_of narrow_quad)
    expect(o32 ${symbol} MATCH "[\t ]sll[\t ][^\n]*,4\n" REJECT "[\t ]sll[\t ][^\n]*,2\n")
    expect(o32_no_slsr ${symbol} MATCH "[\t ]sll[\t ][^\n]*,2\n")
endforeach()
expect(n64 narrow_quad MATCH "[\t ]dsll[\t ][^\n]*,2\n")
