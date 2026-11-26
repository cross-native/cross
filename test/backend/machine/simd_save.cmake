# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
set(asm "${OUTPUT}/simd_save.s")
set(executable "${OUTPUT}/simd_save")
execute_process(
    COMMAND "${CC}" -S "-${LEVEL}" -target x86_64-unknown-linux-gnu
            -fno-eval-calls "${SOURCE}/simd_save.x" -o "${asm}"
    COMMAND_ERROR_IS_FATAL ANY)
file(READ "${asm}" text)
string(REGEX MATCH "many_exits:\n[^#]*\\.size many_exits," many "${text}")
string(REGEX MATCH "one_exit:\n[^#]*\\.size one_exit," one "${text}")
string(REGEX MATCHALL "retq" returns "${many}")
list(LENGTH returns return_count)
if(return_count LESS 5 OR many MATCHES "movdqu[ \t]+%xmm([6-9]|1[0-5]),")
    message(FATAL_ERROR "Expected five exits without a callee SIMD save\n${many}")
endif()
if(NOT one MATCHES "movdqu[ \t]+%xmm6, [0-9]+\\(%rsp\\)" OR
   NOT one MATCHES "movdqu[ \t]+[0-9]+\\(%rsp\\), %xmm6")
    message(FATAL_ERROR "Expected the full XMM6 save and restore\n${one}")
endif()
execute_process(
    COMMAND "${HOST_CXX}" -std=c++20 -O2 "${asm}" "${SOURCE}/simd_save.cpp" -o "${executable}"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${executable}" COMMAND_ERROR_IS_FATAL ANY)
