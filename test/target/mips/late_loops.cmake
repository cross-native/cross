# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

execute_process(
    COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 -fno-eval-calls -fno-if-conversion
        "-fprofile-sample-use=${PROFILE}" "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "profiled assembly compilation failed\n${stderr}")
endif()

file(READ "${OUTPUT}.s" assembly)
string(REGEX MATCH "\nfill_gaps:[^#]*[.]size fill_gaps," body "${assembly}")
if(body MATCHES "\n\tb\t" OR
   NOT body MATCHES "\n\tbltz\t[^\n]+\n\txor\t" OR
   NOT body MATCHES "\n\tbgez\t[^\n]+\n\taddiu\t")
    message(FATAL_ERROR "The entry and the shift should use the two bounds tests\n${body}")
endif()

string(REGEX MATCH "\nmeasure_samples:[^#]*[.]size measure_samples," body "${assembly}")
if(NOT body MATCHES "\n\tmtc1\t[$]zero,[^\n]+\n\tblezl\t[^\n]+\n\tswc1\t")
    message(FATAL_ERROR "The signed entry test should store the floating initializer\n${body}")
endif()
if(NOT body MATCHES "\n\tbne\t[^\n]+\n\taddiu\t[^\n]+\n\tb\t[^\n]+\n\tswc1\t")
    message(FATAL_ERROR "The latch should advance the pointer and leave the store in the exit slot\n${body}")
endif()
