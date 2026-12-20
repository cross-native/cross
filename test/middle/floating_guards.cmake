# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

function(check_guard target compare branch materialize)
    execute_process(COMMAND "${CC}" -O2 -S ${ARGN} "${SOURCE}" -o -
        OUTPUT_VARIABLE assembly COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCH "\nbelow:[^;]+[.]size below," body "${assembly}")
    if(NOT body MATCHES "${compare}" OR NOT body MATCHES "${branch}" OR body MATCHES "${materialize}")
        message(FATAL_ERROR "${target}: expected a direct ordered branch\n${body}")
    endif()
    if(target STREQUAL "mips")
        string(REGEX MATCH "\nscan:[^;]+[.]size scan," loop "${assembly}")
        if(NOT loop MATCHES "c[.]lt[.]s[^\n]*\n\tbc1fl[^\n]*\n\taddiu[^\n]*,1\n")
            message(FATAL_ERROR "expected the rejection edge to increment in the FCC likely slot\n${loop}")
        endif()
    endif()
endfunction()

if(TEST_ARCH STREQUAL "mips")
    check_guard(mips "c[.]lt[.]s" "bc1[tf]" "\t(beq|bne)" -mprofile=vr4300-o32)
elseif(TEST_ARCH STREQUAL "aarch64")
    check_guard(aarch64 "fcmpe? s" "b[.](mi|pl)" "cset" -target aarch64-none-elf)
elseif(TEST_ARCH STREQUAL "x86_64")
    check_guard(x86 "comiss" "\tj(a|be)\t" "\tset" -target x86_64-unknown-linux-gnu)
endif()
