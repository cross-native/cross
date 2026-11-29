# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

set(flags -target x86_64-unknown-linux-gnu "-${LEVEL}"
          "-DBOUNDARY_ABI=\"${ABI}\"")
set(source "${CMAKE_CURRENT_LIST_DIR}/transport.x")
execute_process(
    COMMAND "${CC}" ${flags} --print-machine-after=selection
            -S "${source}" -o "${OUTPUT}.s"
    ERROR_VARIABLE selected
    COMMAND_ERROR_IS_FATAL ANY)
if(ABI STREQUAL "ms_abi")
    set(first_gpr rcx)
    set(first_xmm xmm1)
    set(stack_offset 32)
else()
    set(first_gpr rdi)
    set(first_xmm xmm0)
    set(stack_offset 0)
endif()
if(NOT selected MATCHES "copy uses\\(\\$${first_gpr}:i64\\)" OR
   NOT selected MATCHES "copy uses\\(\\$${first_xmm}:i64\\)" OR
   NOT selected MATCHES "x86.incoming.load ${stack_offset}:u64" OR
   NOT selected MATCHES "\\$rax:i64 = call @host_integer[^\n]*\n  %[^\n]* = copy uses\\(\\$rax:i64\\)" OR
   NOT selected MATCHES "\\$xmm0:i64 = call @host_float[^\n]*\n  %[^\n]* = copy uses\\(\\$xmm0:i64\\)")
    message(FATAL_ERROR "Expected entry loads, fixed entry reads and call result captures\n${selected}")
endif()

string(FIND "${selected}" "x86.call.prepare" prepare)
string(FIND "${selected}" "x86.outgoing.store" store)
string(FIND "${selected}" "$${first_gpr}:i64 = copy" copy)
string(FIND "${selected}" "$rax:i64 = call @host_integer, $${first_gpr}:i64" call)
if(prepare LESS 0 OR NOT prepare LESS store OR NOT store LESS copy OR
   NOT copy LESS call)
    message(FATAL_ERROR "Expected call-frame setup, outgoing stores, fixed copies and call uses in order
${selected}")
endif()

execute_process(
    COMMAND "${CC}" ${flags} -c "${source}" -o "${OUTPUT}.o"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(
    COMMAND "${HOST_CXX}" "-DBOUNDARY_ABI=${ABI}"
            "${CMAKE_CURRENT_LIST_DIR}/runner.cpp" "${OUTPUT}.o" -o "${OUTPUT}.exe"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${OUTPUT}.exe" COMMAND_ERROR_IS_FATAL ANY)
