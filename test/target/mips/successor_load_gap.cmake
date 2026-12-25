# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls -mprofile=vr4300-o32
    "${SOURCE}" -o - RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
string(REGEX MATCH "\nwalk:\n[^;]*\n.end walk" body "${assembly}")
# The table load leaves its gap to a jump, whose slot does other work of
# the path or adds the loaded word.
if(NOT body MATCHES "\tlw\t([^,]+),[^\n]+\n\tb\t[^\n]+\n\t(addu|addiu|xori)\t")
    message(FATAL_ERROR "the jump does not separate the table load from its consumer\n${body}")
endif()
