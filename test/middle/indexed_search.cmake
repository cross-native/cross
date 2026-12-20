# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
set(triple x86_64-unknown-linux-gnu)
function(compile tag)
    execute_process(COMMAND "${CC}" -S -O2 -target ${triple}
                    -fno-eval-calls ${ARGN} "${SOURCE}" -o "${OUTPUT}/${tag}.s"
                    COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/${tag}.s" text)
    set(assembly "${text}" PARENT_SCOPE)
endfunction()

function(check name required forbidden)
    string(FIND "${assembly}" "\n${name}:\n" begin)
    string(FIND "${assembly}" "\n.size ${name}," end)
    if(begin LESS 0 OR end LESS begin)
        message(FATAL_ERROR "Missing function ${name}")
    endif()
    math(EXPR length "${end} - ${begin}")
    string(SUBSTRING "${assembly}" ${begin} ${length} body)
    if(NOT body MATCHES "${required}" OR (forbidden AND body MATCHES "${forbidden}"))
        message(FATAL_ERROR "Unexpected instructions in ${body}")
    endif()
endfunction()

if(TEST_ARCH STREQUAL "aarch64")
    file(WRITE "${OUTPUT}/costs.xm" [=[
cpu "costly-long" {
    architecture = "aarch64";
    inherits = "cortex-a57";
    instruction "smaddl" { latency = 20; }
}
]=])
    set(triple aarch64-none-elf)
    compile(long -fmachine-combine -DLARGE_STRIDES)
    check(relative "\tsmaddl " "\tsxtw ")
    check(absolute "\tumaddl " "\tsxtw ")
    check(wide "\tmadd " "\t[us]maddl ")
    check(next_signed "\tmadd " "\t[us]maddl ")
    check(next_unsigned "\tumaddl " "\tsmaddl ")
    check(next_wide "\tmadd " "\t[us]maddl ")
    compile(plain -fno-machine-combine -DLARGE_STRIDES)
    check(next_wide "\tmadd " "\t[us]maddl ")
    check(relative "\tmadd " "\tsmaddl ")
    check(absolute "\tmadd " "\tumaddl ")
    compile(costly "--model=${OUTPUT}/costs.xm" -mtune=costly-long)
    check(relative "\tmadd " "\tsmaddl ")
    return()
endif()

compile(default)
check(follow "\tj[a-z]+" "\tset")
check(scan "\ttestb\t[$]239," "\tset")
check(total "\taddq\t[$]16," "\tmovslq")
check(assemble "\tbswapl" "\tmovzb")
check(little "\tmovq" "\tmovzb|\tbswap")
check(observed "\tmovzb" "\tbswap")
check(changed "\tmovzb" "\tbswap")
check(paint "\tmovdqu" "\tcall")
compile(risc -mrisc-cisc-balance=0)
check(follow "\tset" "")
compile(explicit -fif-conversion-limit=32)
check(follow "\tset" "")
