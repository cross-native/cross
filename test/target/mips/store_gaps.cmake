# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The data cache of the VR4300 is busy in the cycle after a store: the last
# scheduling pass puts other work between a store and the next access.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

# The instructions of `function`, one per list element, and how often a load
# or store comes right after a store.
function(compile_function name function)
    execute_process(COMMAND "${CC}" -mprofile=n64 -O2 ${ARGN} -S "${SOURCE}" -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: compilation failed\n${out}\n${err}")
    endif()
    file(READ "${OUTPUT}-${name}.s" assembly)
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.end ${function}" end)
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "${name}: no ${function}\n${assembly}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} body)
    string(REGEX MATCHALL "\n\t[a-z][^\n]*" lines "${body}")
    set(waits 0)
    set(stored FALSE)
    foreach(line IN LISTS lines)
        if(stored AND line MATCHES "^\n\t(l|s)[bhwd][a-z0-9]*\t[^\n]*\\(")
            math(EXPR waits "${waits} + 1")
        endif()
        if(line MATCHES "^\n\ts[bhwd][a-z0-9]*\t[^\n]*\\(")
            set(stored TRUE)
        else()
            set(stored FALSE)
        endif()
    endforeach()
    set(body "${body}" PARENT_SCOPE)
    set(waits ${waits} PARENT_SCOPE)
endfunction()

function(expect_waits name function least most)
    compile_function(${name} ${function} ${ARGN})
    if(waits LESS least OR waits GREATER most)
        message(FATAL_ERROR "${name}: ${waits} accesses wait for a store, expected ${least} to ${most}\n${body}")
    endif()
endfunction()

expect_waits(fill fill_row 0 0)
expect_waits(fill-size fill_row 0 0 -Os)
expect_waits(save save_registers 0 0)
expect_waits(scale scale 0 0)
if(body MATCHES "\n\tmul[^\n]*\n\tmul")
    message(FATAL_ERROR "two multiplies follow each other\n${body}")
endif()
# Without the pass, and for a CPU whose stores hold nothing up.
expect_waits(plain fill_row 1 2 -fno-schedule-insns2)
expect_waits(other save_registers 1 2 -mtune=mips3)

compile_function(memory through_memory)
if(NOT body MATCHES "sw\t[$]a2,0\\([$]a0\\).*lw\t[$][a-z0-9]+,0\\([$]a1\\).*sw\t[$][a-z0-9]+,4\\([$]a1\\).*lw\t[$][a-z0-9]+,4\\([$]a0\\)")
    message(FATAL_ERROR "accesses that may overlap changed their order\n${body}")
endif()
