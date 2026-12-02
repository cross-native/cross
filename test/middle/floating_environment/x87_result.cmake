# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

set(test_dir "${CMAKE_CURRENT_LIST_DIR}")
set(common -O2 -target x86_64-unknown-linux-gnu "--model=${test_dir}/environments.xm")
if(CASE STREQUAL "flush")
    list(APPEND common -mprofile=flush-fp -DFLUSH)
endif()

if(CASE STREQUAL "trap")
    set(source "${test_dir}/x87_result_trap.x")
    list(APPEND common -mprofile=flush-inexact-fp)
    execute_process(COMMAND "${CC}" ${common} -DREQUIRED -S "${source}" -o "${OUTPUT}.s"
        RESULT_VARIABLE result ERROR_VARIABLE errors)
    if(result EQUAL 0 OR NOT errors MATCHES "inexact")
        message(FATAL_ERROR "expected a translation-time inexact trap\n${errors}")
    endif()
    execute_process(COMMAND "${CC}" ${common} -target x86_64-w64-windows-gnu
        -S "${source}" -o "${OUTPUT}.s" RESULT_VARIABLE result ERROR_VARIABLE errors)
    if(result EQUAL 0 OR NOT errors MATCHES "requires a temporary x87 precision change")
        message(FATAL_ERROR "expected a Windows x87 precision diagnostic\n${errors}")
    endif()
    execute_process(COMMAND "${CC}" ${common} -target x86_64-w64-windows-gnu
        -DEXACT_CONVERSIONS -c "${source}" -o "${OUTPUT}.coff.o" RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "exact Windows integer conversions must remain available")
    endif()
    execute_process(COMMAND "${CC}" ${common} -c "${source}" -o "${OUTPUT}.o"
        RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "compiling the x87 trap probe failed")
    endif()
    execute_process(COMMAND "${HOST_CXX}" -DTRAP "${test_dir}/x87_result_main.cpp"
        "${OUTPUT}.o" -o "${OUTPUT}.exe" RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "linking the x87 trap probe failed")
    endif()
    execute_process(COMMAND "${OUTPUT}.exe" RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "expected an x87 inexact trap, saw ${result}")
    endif()
else()
    set(SOURCE "${test_dir}/x87_result.x")
    set(CC_FLAGS ${common})
    set(RUNNER "${test_dir}/x87_result_main.cpp")
    set(ENTRY test_entry)
    set(EXPECTED 0)
    include("${test_dir}/../../support/run_native.cmake")
endif()
