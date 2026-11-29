# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

execute_process(
    COMMAND "${CC}" -S -O2 -fno-eval-calls -target x86_64-unknown-linux-gnu
            "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "zero-test compilation failed\n${stderr}")
endif()
file(READ "${OUTPUT}.s" assembly)
foreach(function select_parameter select_volatile)
    string(REGEX MATCH "\n${function}:\n[^@]*\n\\.size ${function}," body "${assembly}")
    string(REGEX MATCH "testb[\t ]+%([a-z0-9]+), %([a-z0-9]+)" test "${body}")
    if(NOT test OR NOT CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_2 OR
       body MATCHES "cmpb[\t ]+[$]0, %")
        message(FATAL_ERROR "${function} should use a byte register self-test\n${body}")
    endif()
endforeach()
