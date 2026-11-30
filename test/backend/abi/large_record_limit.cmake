# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
file(WRITE "${OUTPUT}/indirect.x" [=[
struct Payload { u8 bytes[8193]; };
static struct Payload input;
typedef u32 (*Consumer)(in struct Payload value);
global u32 forward(in Consumer consume) { return consume(input); }
]=])

execute_process(COMMAND "${CC}" "-mprofile=${PROFILE}" "-O2" -S
                        "${OUTPUT}/indirect.x" -o "${OUTPUT}/indirect.s"
                RESULT_VARIABLE status ERROR_VARIABLE diagnostic)
if(NOT status EQUAL 1 OR NOT diagnostic MATCHES
        "indirect.x:4:[0-9]+: error: record transfer of 8193 bytes exceeds the 8191-byte limit for mips")
    message(FATAL_ERROR "expected a source-located MIPS record transfer diagnostic\n${diagnostic}")
endif()
