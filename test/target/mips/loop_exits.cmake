# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

function(check_count symbol pattern expected)
    string(REGEX MATCH "\n${symbol}:\n[^@]*[.]end[\t ]+${symbol}\n" body "${assembly}")
    string(REGEX MATCHALL "${pattern}" matches "${body}")
    list(LENGTH matches count)
    if(body STREQUAL "" OR NOT count EQUAL expected)
        message(FATAL_ERROR "${abi} ${symbol} expected ${expected} matches of ${pattern}, got ${count}\n${body}")
    endif()
endfunction()

foreach(abi o32 n64)
    if(abi STREQUAL "o32")
        set(target -mprofile=vr4300-o32)
    else()
        set(target -target mips64-unknown-elf -mabi=n64 -march=vr4300)
    endif()
    execute_process(COMMAND "${CC}" -S -O2 ${target} -DTEST_CACHE
        "${SOURCE}" -o "${OUTPUT}.${abi}.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}.${abi}.s" assembly)
    check_count(stripe "\tcache\t[^\n]*\n\tbnel\t[^\n]*\n\td?addiu\t" 2)
    check_count(mark "\tjr\t" 2)
    check_count(mark "\tb\t" 0)
    check_count(route "\tsltiu\t[^\n]*,23\n" 1)
    check_count(route "\txori\t" 0)
    check_count(route "\tbeql\t" 2)
    check_count(shift_right "\tlbu\t[^\n]*\n\td?addiu\t[^\n]*\n\tsb\t[^\n]*\n\tbne\t[^\n]*\n\td?addiu\t[^\n]*,-1\n" 1)
endforeach()

# The other edge must copy a PHI input. Without a branch-likely slot,
# a local return would leave the jump in place and add a third exit.
foreach(abi r3000 mips32r6 mips64r6)
    if(abi STREQUAL "r3000")
        set(target -mprofile=r3000-o32)
    elseif(abi STREQUAL "mips32r6")
        set(target -target mips-unknown-elf -mabi=o32 -march=mips32r6)
    else()
        set(target -target mips64-unknown-elf -mabi=n64 -march=mips64r6)
    endif()
    execute_process(COMMAND "${CC}" -S -Os ${target}
        "${CMAKE_CURRENT_LIST_DIR}/../../middle/carried_loop_loads.x"
        -o "${OUTPUT}.${abi}.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}.${abi}.s" assembly)
    check_count(carried_backedge "\tjr[c]?\t" 2)
endforeach()
