# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The LLVM serializer marks the narrow integer arguments and results that an
# ABI model promotes with signext or zeroext, on definitions, declarations,
# and calls: sysv_abi arguments, and both under the "promoted" ABI, which
# MODEL defines. A sysv_abi result is not promoted and stays unmarked.
cmake_minimum_required(VERSION 3.20)

foreach(required CC MODEL OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

file(WRITE "${OUTPUT}.x" "[[abi(\"sysv_abi\")]] {
    global i64 take(in i8 x);
    global i32 widen(in i8 c, in u16 d) { return (i32)c + (i32)d; }
    global i64 relay(in u8 c) { return take((i8)c); }
    global i8 low(in u32 v) { return (i8)v; }
}
[[abi(\"promoted\")]] global u8 narrow(in u32 v);
[[abi(\"sysv_abi\")]] global u32 use(in u32 v) { return (u32)narrow(v); }
")
execute_process(
    COMMAND "${CC}" -emit-llvm -O0 -target x86_64-unknown-linux-gnu
            "--model=${MODEL}" "${OUTPUT}.x" -o "${OUTPUT}.ll"
    RESULT_VARIABLE status
    ERROR_VARIABLE stderr
)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "LLVM serialization failed\n${stderr}")
endif()
file(READ "${OUTPUT}.ll" ir)
foreach(expected
        "declare x86_64_sysvcc i64 @\"take\"(i8 signext)"
        "@\"widen\"(i8 signext %arg0, i16 zeroext %arg1)"
        "@\"relay\"(i8 zeroext %arg0)"
        "call x86_64_sysvcc i64 @\"take\"(i8 signext "
        "define x86_64_sysvcc i8 @\"low\"(i32 %arg0)"
        "zeroext i8 @\"narrow\"(i32)"
        "call  zeroext i8 @\"narrow\"(i32 ")
    string(FIND "${ir}" "${expected}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "missing `${expected}`\n${ir}")
    endif()
endforeach()
find_program(LLC NAMES llc)
if(LLC)
    execute_process(
        COMMAND "${LLC}" -O2 "${OUTPUT}.ll" -o "${OUTPUT}.s"
        RESULT_VARIABLE status
        ERROR_VARIABLE stderr
    )
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "llc rejected the serialization\n${stderr}")
    endif()
endif()
