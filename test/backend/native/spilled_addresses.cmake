# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Addresses that get no register are formed again on the cold paths that read
# them, and never stored to the frame. At speed one read in every round of a
# loop is formed ahead of it, and one read on an unlikely path is not.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT TEST_ARCH)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
if(TEST_ARCH STREQUAL "aarch64")
    set(argument "\tadd x0, x[0-9]+, :lo12:[^\n]*string")
    set(formed "\tadrp x[0-9]+, [^\n]*weights")
    set(expected 9)
else()
    set(argument "\taddi %r3,%r[0-9]+,[^\n]*string[^\n]*@l")
    set(formed "\tlis %r[0-9]+,[^\n]*weights@ha")
    # Three of the messages get a preserved register.
    set(expected 6)
endif()

function(body name out)
    string(FIND "${assembly}" "\n${name}:\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "no assembly for ${name}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 text)
    string(FIND "${text}" "\n.size ${name}," end)
    string(SUBSTRING "${text}" 0 ${end} text)
    set(${out} "${text}" PARENT_SCOPE)
endfunction()

foreach(level O2 O3 Os Oz)
    execute_process(COMMAND "${CC}" -target ${TEST_ARCH}-unknown-linux-gnu -${level}
            -fcheck-machine-writes -S "${SOURCE}" -o "${OUTPUT}-${level}.s"
        COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}-${level}.s" assembly)
    body(retry text)
    string(REGEX MATCHALL "${argument}" found "${text}")
    list(LENGTH found count)
    if(count LESS expected)
        message(FATAL_ERROR "-${level}: ${count} of 9 messages are formed where they are read\n${text}")
    endif()
    body(weigh text)
    string(REGEX MATCHALL "${formed}" found "${text}")
    list(LENGTH found count)
    # At a size goal it may move to its only read.
    if(NOT count EQUAL 1 OR level MATCHES "[23]$" AND NOT text MATCHES "^\nweigh:\n[^:]*:\n[^:]*${formed}")
        message(FATAL_ERROR "-${level}: the address of the table is formed in the loop\n${text}")
    endif()
    body(watch text)
    if(level MATCHES "[23]$" AND text MATCHES "^\nwatch:\n[^:]*:\n[^:]*string")
        message(FATAL_ERROR "-${level}: the rare message holds a register in the loop\n${text}")
    endif()
endforeach()
