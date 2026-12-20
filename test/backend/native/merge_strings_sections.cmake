# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")
file(WRITE "${OUTPUT}/names.x" [=[
global const u8 *file_text = "at file scope";
[[link_name("owner")]] global const u8 *pick() { return "in a function"; }
global const u8 *short_text() { return "hi"; }
global const u8 *embedded() { return "ab\0cd"; }
]=])
function(assemble)
    execute_process(COMMAND "${CC}" -S ${ARGN} "${OUTPUT}/names.x" -o -
        RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE error)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "cc ${ARGN} failed: ${error}")
    endif()
    set(asm "${assembly}" PARENT_SCOPE)
endfunction()
function(check_pool on)
    if(asm MATCHES "\"aMS\",@progbits,1")
        set(present ON)
    else()
        set(present OFF)
    endif()
    if(NOT "${on}" STREQUAL "${present}")
        message(FATAL_ERROR "expected merging ${on}:\n${asm}")
    endif()
endfunction()

if(TEST_ARCH STREQUAL "x86_64")
    foreach(target x86_64-pc-windows-msvc x86_64-apple-darwin)
        assemble(-target ${target} -O2 -fno-merge-constants)
        set(disabled "${asm}")
        assemble(-target ${target} -O2 -fmerge-constants)
        if(NOT asm STREQUAL disabled)
            message(FATAL_ERROR "${target} changed string output")
        endif()
    endforeach()
    return()
endif()

foreach(level O0 Og O1 O2 O3 Os Oz)
    assemble(-mprofile=n64 -${level})
    if(level STREQUAL "O0")
        check_pool(OFF)
    else()
        check_pool(ON)
    endif()
endforeach()
assemble(-fmerge-constants -O0 -mprofile=n64)
check_pool(ON)
assemble(-fno-merge-constants -O3 -mprofile=n64)
check_pool(OFF)

foreach(functions "" -ffunction-sections)
    foreach(data "" -fdata-sections)
        assemble(-O2 -mprofile=n64 ${functions} ${data})
        if(NOT asm MATCHES "[.]rodata[.]str1[.]1\",\"aMS\",@progbits,1")
            message(FATAL_ERROR "missing file-scope string section")
        endif()
        if(functions AND data)
            if(NOT asm MATCHES "[.]rodata[.]owner[.]str1[.]1\",\"aMS\"" OR
               asm MATCHES "[.]rodata[.]embedded[.]str")
                message(FATAL_ERROR "wrong section for function strings")
            endif()
        elseif(asm MATCHES "[.]owner[.]str")
            message(FATAL_ERROR "unexpected function name in shared section")
        endif()
    endforeach()
endforeach()
file(WRITE "${OUTPUT}/base.xm" [=[
data_base "short-strings" {
    base = "gp";
    sections = [".sdata", ".sbss"];
    max_size = 4;
    kinds = ["literal"];
}
]=])
assemble(-O2 -mprofile=n64 --model=${OUTPUT}/base.xm -mdata-bases=short-strings -fdata-sections)
if(NOT asm MATCHES "%gp_rel[(]([^)]*)[)]")
    message(FATAL_ERROR "missing base-relative literal reference")
endif()
string(FIND "${asm}" ".section \".sdata.${CMAKE_MATCH_1}\"" location)
if(location EQUAL -1)
    message(FATAL_ERROR "base-relative literal outside the data base")
endif()
