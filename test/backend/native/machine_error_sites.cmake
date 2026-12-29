# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
file(WRITE sites.x [=[global volatile f80 x;
#define STEP x = x * x + x;
global void test() {
    STEP
    STEP
}
]=])
foreach(jobs 1 4)
    execute_process(COMMAND "${CC}" -target mips-unknown-elf -j${jobs} -S sites.x -o sites.s
                    RESULT_VARIABLE status ERROR_VARIABLE error)
    if(NOT status EQUAL 1)
        message(FATAL_ERROR "expected target diagnostic: ${error}")
    endif()
    foreach(line 4 5)
        string(REGEX MATCHALL "sites[.]x:${line}:5: error: [^\n]*" sites "${error}")
        set(distinct ${sites})
        list(REMOVE_DUPLICATES distinct)
        if(NOT sites OR NOT sites STREQUAL distinct)
            message(FATAL_ERROR "expected each error once at line ${line}: ${error}")
        endif()
    endforeach()
endforeach()
