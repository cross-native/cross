# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../support/native_link.cmake")

if(WIN32)
    set(abi ms_abi)
else()
    set(abi sysv_abi)
endif()

foreach(level O0 O2 O3 Os Oz)
    set(stem "${OUTPUT}-${level}")
    execute_process(COMMAND "${CC}" "-mabi=${abi}" -${level} -fbounds-trap
            -c "${SOURCE}" -o "${stem}.o" COMMAND_ERROR_IS_FATAL ANY)
    foreach(entry loops_ok loops_forward loops_backward loops_strided loops_wrapping loops_nested loops_early)
        execute_process(COMMAND "${HOST_CXX}" ${native_link_flags} "-DCROSS_ENTRY=${entry}"
                "${CMAKE_CURRENT_LIST_DIR}/bounds_trap_loops.cpp" "${stem}.o"
                -o "${stem}-${entry}.exe" COMMAND_ERROR_IS_FATAL ANY)
        execute_process(COMMAND "${stem}-${entry}.exe"
            RESULT_VARIABLE status TIMEOUT 5)
        if(NOT status STREQUAL "0")
            message(FATAL_ERROR "${entry} at -${level} did not report the expected result or trap trace (${status})")
        endif()
    endforeach()
endforeach()

function(compile_assembly level)
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu
        -march=x86-64-v3 -${level} -fbounds-trap -S "${SOURCE}" -o "${OUTPUT}.s"
        COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}.s" assembly)
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

function(function_assembly name)
    string(REGEX MATCH "\n${name}:.*[.]size ${name}," body "${assembly}")
    if(body STREQUAL "")
        message(FATAL_ERROR "missing function ${name}")
    endif()
    set(body "${body}" PARENT_SCOPE)
endfunction()

compile_assembly(O2)
foreach(name proved_range proved_signed_guard proved_descending proved_limit)
    function_assembly(${name})
    if(body MATCHES "[\t ]ud2")
        message(FATAL_ERROR "${name} kept a redundant check\n${body}")
    endif()
endforeach()
function_assembly(proved_vla_guard)
string(REGEX MATCHALL "[\t ]ud2" traps "${body}")
list(LENGTH traps trap_count)
# The VLA allocation itself has zero-size and overflow traps.
if(NOT trap_count EQUAL 2)
    message(FATAL_ERROR "proved_vla_guard kept a subscript check\n${body}")
endif()
function_assembly(dominated)
string(REGEX MATCHALL "[\t ]ud2" traps "${body}")
list(LENGTH traps trap_count)
if(NOT trap_count EQUAL 1)
    message(FATAL_ERROR "dominated should have one remaining check\n${body}")
endif()
function_assembly(version_sum)
if(NOT body MATCHES "[\t ]ud2" OR NOT body MATCHES "[\t ]vpaddd")
    message(FATAL_ERROR "version_sum needs a checked fallback and a vector loop\n${body}")
endif()
foreach(level Os Oz)
    compile_assembly(${level})
    function_assembly(version_sum)
    if(NOT body MATCHES "[\t ]ud2" OR body MATCHES "[\t ]vpaddd")
        message(FATAL_ERROR "version_sum should stay checked under -${level}\n${body}")
    endif()
endforeach()
