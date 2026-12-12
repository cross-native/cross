# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

function(compile_group source abi exports)
    execute_process(COMMAND "${CC}" --model=${CMAKE_CURRENT_LIST_DIR}/group_word.xm
        -target mips-unknown-elf -march=vr4300 -mabi=${abi} -O2 -S -fno-eval-calls
        -fwhole-program -fwhole-program-exports=${exports} ${ARGN}
        "${CMAKE_CURRENT_LIST_DIR}/${source}.x" -o "${OUTPUT}.s"
        COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}.s" text)
    set(asm "${text}" PARENT_SCOPE)
endfunction()

function(body name)
    string(FIND "${asm}" "\n${name}:\n" start)
    string(FIND "${asm}" ".end ${name}\n" end)
    if(start LESS 0 OR end LESS start)
        message(FATAL_ERROR "Missing function ${name}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${asm}" ${start} ${length} text)
    set(${name} "${text}" PARENT_SCOPE)
endfunction()

file(WRITE "${OUTPUT}.exports" "drive\nstatus\nreset_state\n")
compile_group(group_instruction wordbank "${OUTPUT}.exports")
body(update)
body(set_config)
body(check)
body(drive)
if(NOT update MATCHES "\tj\treset_state" OR update MATCHES "\t(sd|ld|jal)\t")
    message(FATAL_ERROR "Narrow call still needs a frame\n${update}")
endif()
if(NOT set_config MATCHES "\tmtc0\t" OR NOT check MATCHES "\tcache\t" OR
   "${set_config}${check}${update}" MATCHES "\tsll\t[^\n]*,0\n" OR
   NOT drive MATCHES "\tjal\tcheck\n" OR drive MATCHES "\tsll\t[$]v0,[$]v0,0")
    message(FATAL_ERROR "Group word was extended again\n${asm}")
endif()

# A fixed wide carrier leaves the high half unspecified. CACHE needs a
# canonical base even with word pointers. MTC0 only consumes the low word.
compile_group(group_instruction widebank "${OUTPUT}.exports" -fno-ipa-ra)
body(set_config)
body(check)
if(set_config MATCHES "\tsll\t" OR NOT check MATCHES "\tsll\t[$]a0,[$]a0,0")
    message(FATAL_ERROR "Unexpected fixed-carrier use\n${set_config}\n${check}")
endif()

compile_group(group_instruction widebank "${OUTPUT}.exports" -fno-ipa-ra -fno-machine-combine)
body(set_config)
if(NOT set_config MATCHES "\tsll\t")
    message(FATAL_ERROR "Missing extension with combining disabled\n${set_config}")
endif()

foreach(abi wordbank widebank)
    compile_group(group_word ${abi} "${CMAKE_CURRENT_LIST_DIR}/group_word.exports")
    body(bridge)
    body(sample)
    string(REGEX MATCHALL "\tsd\t" saves "${bridge}")
    list(LENGTH saves count)
    if((abi STREQUAL wordbank AND NOT count EQUAL 1) OR
       (abi STREQUAL widebank AND NOT count EQUAL 0))
        message(FATAL_ERROR "Unexpected ${abi} width saves\n${bridge}")
    endif()
    if(sample MATCHES "\tmove\t")
        message(FATAL_ERROR "Parameter copies remain at a loop join\n${sample}")
    endif()
endforeach()
