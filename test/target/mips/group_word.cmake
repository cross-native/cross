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

foreach(cpu vr4300 r4000)
    set(flags -S -target mips-unknown-elf -mabi=o32 -march=${cpu} -O2 -fno-eval-calls)
    execute_process(COMMAND "${CC}" ${flags} -fwhole-program
        "-fwhole-program-exports=${CMAKE_CURRENT_LIST_DIR}/group_word.exports"
        "${CMAKE_CURRENT_LIST_DIR}/group_word.x" -o "${OUTPUT}.${cpu}.s"
        COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}.${cpu}.s" asm)
    body(labeled)
    body(read_signed)
    body(combine)
    body(separate)
    # The low return word of the i64 sum itself still needs the o32
    # normalization after DADDIU. Check the argument and result of labeled.
    if(labeled MATCHES "\tsll\t[^\n]*,0\n" OR
       NOT read_signed MATCHES "\tjal\tlabeled\n\t[^\n]*\n\tdaddiu\t[^\n]*,[$]v0,1" OR
       "${combine}${separate}" MATCHES "\t(andi|sll|sra)\t" OR
       NOT separate MATCHES "\tlh\t" OR NOT separate MATCHES "\tlhu\t")
        message(FATAL_ERROR "${cpu}: redundant extension at private call\n${labeled}${read_signed}${combine}${separate}")
    endif()
    execute_process(COMMAND "${CC}" ${flags} "${CMAKE_CURRENT_LIST_DIR}/extension_sources.x"
        -o "${OUTPUT}.${cpu}.sources.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}.${cpu}.sources.s" asm)
    body(widen)
    body(bucket)
    body(large)
    body(blend)
    if(blend MATCHES "\tsll\t" OR NOT blend MATCHES "\tmtc1\t")
        message(FATAL_ERROR "${cpu}: MTC1 reads only the low word\n${blend}")
    endif()
    if(widen MATCHES "\tsll\t" OR NOT widen MATCHES "\taddiu\t" OR
       NOT bucket MATCHES "\tddivu\t" OR NOT bucket MATCHES "\tdsubu\t" OR
       bucket MATCHES "\t(mfhi|dsubu)\t[^\n]*\n([.]L[^\n]*\n)*\tsll\t[^\n]*,0\n" OR
       NOT large MATCHES "\tmfhi\t[^\n]*\n\tsll\t[^\n]*,0\n")
        message(FATAL_ERROR "${cpu}: unexpected extension of address or remainder\n${asm}")
    endif()
endforeach()
