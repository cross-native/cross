# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

set(flags -target x86_64-unknown-linux-gnu "-${LEVEL}")
set(source "${CMAKE_CURRENT_LIST_DIR}/transport.x")
execute_process(
    COMMAND "${CC}" ${flags} --print-machine-after=selection
            -S "${source}" -o "${OUTPUT}.s"
    ERROR_VARIABLE selected
    COMMAND_ERROR_IS_FATAL ANY)

# Optimized code returns the pieces of the call from its registers.
string(REGEX MATCH "\nfunction cross_mixed\n.*return \\$rax:i64, \\$xmm0:i64" mixed "${selected}")
string(REGEX REPLACE "(\n  return \\$rax:i64, \\$xmm0:i64).*" "\\1" mixed "${mixed}")
if(NOT mixed MATCHES "\\$rax:i64, \\$xmm0:i64 = call @host_mixed, \\$rdi:i64, \\$xmm0:i64, \\$rsi:i64, \\$xmm1:i64")
    message(FATAL_ERROR "Expected explicit mixed-record pieces\n${selected}")
endif()
if(LEVEL STREQUAL "O0")
    if(NOT mixed MATCHES "x86.abi.store[^\n]*uses\\(\\$xmm0:i64\\)" OR NOT mixed MATCHES "x86.abi.load")
        message(FATAL_ERROR "Expected result stores at O0\n${mixed}")
    endif()
elseif(mixed MATCHES "x86.abi.(store|load|copy)")
    message(FATAL_ERROR "Expected direct result pieces\n${mixed}")
endif()

if(LEVEL STREQUAL "O0")
    if(NOT selected MATCHES "x86.abi.copy incoming")
        message(FATAL_ERROR "Expected a copy of the stack parameter at O0\n${selected}")
    endif()
elseif(NOT selected MATCHES "x86.abi.address incoming, [^\n]*parameter-address" OR
       NOT selected MATCHES "x86.abi.address incoming[+]24, [^\n]*parameter-address" OR
       selected MATCHES "x86.abi.copy incoming")
    message(FATAL_ERROR "Expected direct use of both incoming stack records\n${selected}")
endif()

if(NOT selected MATCHES "x86.abi.copy[^
]*outgoing" OR
   NOT selected MATCHES "\\$rax:i64 = call @host_memory_sysv" OR
   NOT selected MATCHES "\\$rax:i64 = call @host_memory_ms" OR
   NOT selected MATCHES "return \\$rax:i64")
    message(FATAL_ERROR "Expected explicit record stack copies and result pointers\n${selected}")
endif()

if(NOT selected MATCHES "\\$al:i8 = x86.abi.immediate 4:u8" OR
   NOT selected MATCHES "call @host_variadic_sysv[^
]*\\$al:i8" OR
   NOT selected MATCHES "call @host_variadic_ms[^
]*\\$xmm3:i64[^
]*\\$r9:i64" OR
   NOT selected MATCHES "x86.outgoing.store[^
]*32:u64")
    message(FATAL_ERROR "Expected explicit SysV count, Win64 shadows, and home space\n${selected}")
endif()

execute_process(
    COMMAND "${CC}" ${flags} -c "${source}" -o "${OUTPUT}.o"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(
    COMMAND "${HOST_CXX}" "${CMAKE_CURRENT_LIST_DIR}/runner.cpp"
            "${OUTPUT}.o" -o "${OUTPUT}.exe"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${OUTPUT}.exe" COMMAND_ERROR_IS_FATAL ANY)

include("${CMAKE_CURRENT_LIST_DIR}/../../../target/x86_64/automatic_abi/check.cmake")
