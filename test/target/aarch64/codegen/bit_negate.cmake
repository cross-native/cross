# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
foreach(mode bit no-fusion explicit)
    set(flags)
    if(mode STREQUAL "no-fusion")
        list(APPEND flags -fno-compare-branch-fusion)
    elseif(mode STREQUAL "explicit")
        list(APPEND flags -fif-conversion-limit=6)
    endif()
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 ${flags}
        -S "${SOURCE}" -o "${OUTPUT}/${mode}.s"
        COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/${mode}.s" assembly)
    string(REGEX MATCH "signed_bit:[^;]*[.]size[ \t]+signed_bit" single "${assembly}")
    string(REGEX MATCH "signed_mask:[^;]*[.]size[ \t]+signed_mask" multiple "${assembly}")
    if(mode STREQUAL "bit")
        if(NOT single MATCHES "tbn?z w[0-9]+, #7, " OR NOT single MATCHES "fneg " OR single MATCHES "fcsel ")
            message(FATAL_ERROR "expected a bit branch around the negation\n${single}")
        endif()
    elseif(NOT single MATCHES "fcsel ")
        message(FATAL_ERROR "${mode}: expected a floating select\n${single}")
    endif()
    if(NOT multiple MATCHES "fcsel ")
        message(FATAL_ERROR "the mask covering two bits should use a floating select\n${multiple}")
    endif()
endforeach()
