# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC LLVM_AS SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

file(WRITE "${OUTPUT}.x" [=[
[[abi("sysv_abi")]] {
    typedef i32 (*reader)(...);
    global i32 consume(...);
    global i32 relay(in reader f) { return consume() + f(1.0f32); }
}
]=])
execute_process(
    COMMAND "${CC}" -emit-llvm -O2 "${SOURCE}" "${OUTPUT}.x" -o "${OUTPUT}.ll"
    RESULT_VARIABLE compile_status
    OUTPUT_VARIABLE compile_stdout
    ERROR_VARIABLE compile_stderr
)
if(NOT compile_status EQUAL 0)
    message(FATAL_ERROR
        "cc failed (${compile_status})\n${compile_stdout}\n${compile_stderr}")
endif()

file(READ "${OUTPUT}.ll" ir)
foreach(call "call x86_64_sysvcc i32 (...) @\"consume\"()"
             "call x86_64_sysvcc i32 (...) %"
             "call x86_64_sysvcc i32 (i64, ...) @"
             "call win64cc i32 (i64, ...) @")
    string(FIND "${ir}" "${call}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "missing variadic call type in `${call}`\n${ir}")
    endif()
endforeach()

execute_process(
    COMMAND "${LLVM_AS}" "${OUTPUT}.ll" -o "${OUTPUT}.bc"
    RESULT_VARIABLE assemble_status
    OUTPUT_VARIABLE assemble_stdout
    ERROR_VARIABLE assemble_stderr
)
if(NOT assemble_status EQUAL 0)
    message(FATAL_ERROR
        "llvm-as failed (${assemble_status})\n${assemble_stdout}\n${assemble_stderr}")
endif()
