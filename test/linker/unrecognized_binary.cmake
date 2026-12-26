# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
file(WRITE entry.x "global i32 start() { return 0; }\n")
execute_process(COMMAND "${CC}" -target x86_64-apple-darwin -c entry.x -o foreign.o
                COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${LD}" foreign.o -o output RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status EQUAL 1 OR NOT error MATCHES "foreign[.]o: unrecognized binary input format")
    message(FATAL_ERROR "expected an input format diagnostic: ${error}")
endif()
execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -c entry.x -o entry.o
                COMMAND_ERROR_IS_FATAL ANY)
file(WRITE input.ld "INPUT(entry.o)\n")
execute_process(COMMAND "${LD}" -e start input.ld -b binary foreign.o -o output
                COMMAND_ERROR_IS_FATAL ANY)
