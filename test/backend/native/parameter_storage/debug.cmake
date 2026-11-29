# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

find_program(GDB NAMES gdb)
if(NOT GDB)
    message(STATUS "skipping: gdb unavailable")
    return()
endif()
get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
file(MAKE_DIRECTORY "${OUTPUT}")
foreach(mode cell captured)
    set(flags -O0)
    set(CAPTURED False)
    if(mode STREQUAL "captured")
        list(APPEND flags -ftree-sra)
        set(CAPTURED True)
    endif()
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -g ${flags}
        -fno-eval-calls -fno-private-abi -c "${CMAKE_CURRENT_LIST_DIR}/debug.x"
        -o "${OUTPUT}/${mode}.o" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${HOST_CXX}" -DCROSS_ENTRY=test_entry
        "${ROOT}/test/support/native_entry.cpp" "${OUTPUT}/${mode}.o"
        -o "${OUTPUT}/${mode}.exe" COMMAND_ERROR_IS_FATAL ANY)
    configure_file("${CMAKE_CURRENT_LIST_DIR}/debug.gdb.in" "${OUTPUT}/${mode}.gdb" @ONLY)
    execute_process(COMMAND "${GDB}" -q -batch -x "${OUTPUT}/${mode}.gdb" "${OUTPUT}/${mode}.exe"
        RESULT_VARIABLE status OUTPUT_VARIABLE result ERROR_VARIABLE errors TIMEOUT 30)
    if(NOT status STREQUAL "0" OR "${result}${errors}" MATCHES "Traceback|AssertionError|Error in")
        message(FATAL_ERROR "${mode}: invalid parameter locations\n${result}\n${errors}")
    endif()
endforeach()
