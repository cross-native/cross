# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

function(expect_slot name branch slot)
    string(REGEX MATCH "\n${name}:\n[^;]*[.]end ${name}" body "${assembly}")
    if(NOT body MATCHES "\t${branch}\t[^\n]+\n\t${slot}([\t\n])")
        message(FATAL_ERROR "${variant}: ${name} expected ${branch} with ${slot}\n${body}")
    endif()
endfunction()

foreach(variant vr4300 mips3 disabled)
    set(tune ${variant})
    set(extra)
    if(variant STREQUAL "disabled")
        set(tune vr4300)
        set(extra -fno-delayed-branch)
    endif()
    execute_process(COMMAND "${CC}" -S -O2 -target mips-unknown-elf
        -march=vr4300 -mabi=o32 -mtune=${tune} -mfix4300 -fno-reorder-blocks
        -fno-eval-calls ${extra} "${SOURCE}" -o "${OUTPUT}-${variant}.s"
        COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}-${variant}.s" assembly)
    if(variant STREQUAL "disabled")
        expect_slot(framed_product blez nop)
        expect_slot(guarded_shift blez nop)
    else()
        if(variant STREQUAL "vr4300")
            expect_slot(framed_product blez subu)
            expect_slot(load_spacing blez nop)
        else()
            expect_slot(framed_product blez mult)
        endif()
        expect_slot(guarded_shift blez move)
        expect_slot(guarded_live blez nop)
        expect_slot(guarded_mix blez nop)
        expect_slot(guarded_two_writes blez addiu)
        expect_slot(write_read bgtzl sw)
    endif()
endforeach()

# An empty Release 6 slot lets the branch use its compact form.
execute_process(COMMAND "${CC}" -S -O2 -target mips-unknown-elf
    -march=mips32r6 -mabi=o32 -fno-reorder-blocks -fno-eval-calls
    "${SOURCE}" -o "${OUTPUT}-mips32r6.s" COMMAND_ERROR_IS_FATAL ANY)
file(READ "${OUTPUT}-mips32r6.s" assembly)
string(REGEX MATCH "\nguarded_two_writes:\n[^;]*[.]end guarded_two_writes" body "${assembly}")
if(NOT body MATCHES "\tblezc\t")
    message(FATAL_ERROR "mips32r6: expected a compact branch\n${body}")
endif()
