# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# In-order CPUs, and the generic tuning that covers them, alternate between
# the vectors of an iteration. CPUs with issue costs do so for floating
# point only, the others keep each vector's instructions together.

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
set(quad "(\tfmul v[^\n]*\n)(\tfmul v[^\n]*\n)(\tfmul v[^\n]*\n)\tfmul v")
set(pair "(\tumull v[^\n]*\n)\tumull v")
foreach(case "generic|1|1" "cortex-a53|1|1" "cortex-a57|1|0" "neoverse-n1|0|0")
    string(REPLACE "|" ";" case "${case}")
    list(GET case 0 cpu)
    list(GET case 1 floating)
    list(GET case 2 integer)
    # Inspect the vectorizer's order before target scheduling.
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O3 -mtune=${cpu} -fno-schedule-insns
                            -S "${SOURCE}" -o "${OUTPUT}/${cpu}.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/${cpu}.s" text)
    foreach(check "polynomial|${quad}|${floating}" "blend_block|${pair}|${integer}")
        string(REGEX REPLACE "^([^|]*).*" "\\1" fn "${check}")
        string(REGEX REPLACE ".*\\|" "" expected "${check}")
        string(REGEX REPLACE "^[^|]*\\|(.*)\\|[^|]*$" "\\1" pattern "${check}")
        string(FIND "${text}" "\n${fn}:\n" first)
        string(FIND "${text}" "\n.size ${fn}," end)
        if(first LESS 0 OR end LESS first)
            message(FATAL_ERROR "missing ${fn}")
        endif()
        math(EXPR length "${end} - ${first}")
        string(SUBSTRING "${text}" ${first} ${length} body)
        set(found 0)
        if(body MATCHES "${pattern}")
            set(found 1)
        endif()
        if(NOT found EQUAL expected)
            message(FATAL_ERROR "${cpu} ${fn}: interleaved ${found}, expected ${expected}\n${body}")
        endif()
    endforeach()
    if(integer)
        # The in-order scheduler can use the bypass from a widening
        # product directly into the accumulator of the next operation.
        execute_process(COMMAND "${CC}" -target aarch64-none-elf -O3 -mtune=${cpu}
                                -fcheck-machine-writes -S "${SOURCE}" -o "${OUTPUT}/${cpu}-scheduled.s"
                                COMMAND_ERROR_IS_FATAL ANY)
        file(READ "${OUTPUT}/${cpu}-scheduled.s" scheduled)
        string(REGEX MATCH "blend_block:[^;]*[.]size blend_block," blend "${scheduled}")
        string(REGEX MATCH "	umull (v[0-9]+)[^
]*
	umlal (v[0-9]+)" chain "${blend}")
        if(NOT chain OR NOT CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_2)
            message(FATAL_ERROR "${cpu} blend_block: expected forwarded widening product")
        endif()
    endif()
endforeach()
