# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The ABI a compilation selects serves its functions and function pointers
# even when [[abi("name")]] may not name it.
cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")
file(READ "${MODEL}" model)
string(REPLACE "stored-bits64" "compile-only-bits64" model "${model}")
string(REPLACE "function_selectable = true;" "function_selectable = false;" model "${model}")
file(WRITE "${OUTPUT}/compile-only.xm" "${model}")
set(flags -S -O2 -mprofile=vr4300-o32 "--model=${OUTPUT}/compile-only.xm" -mabi=compile-only-bits64)

file(WRITE "${OUTPUT}/selected.x" [=[
global u32 ext(in u16 h, in i8 s, in u32 w) { return h + s + w; }
global u32 through(in u32 (*f)(in u16, in i8, in u32), in u32 w) { return f(1u16, 2i8, w); }
global u32 entry(in u32 w) { return through(ext, w); }
global void reg(in void (*f)());
static void cb() {}
global void use() { reg(cb); }
]=])
execute_process(COMMAND "${CC}" ${flags} "${OUTPUT}/selected.x" -o "${OUTPUT}/selected.s"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "the selected ABI failed its own functions:\n${errors}")
endif()

file(WRITE "${OUTPUT}/named.x" [=[
[[abi("compile-only-bits64")]] global u32 named(in u32 x) { return x; }
]=])
execute_process(COMMAND "${CC}" ${flags} -mabi=x32 "${OUTPUT}/named.x" -o "${OUTPUT}/named.s"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(status EQUAL 0 OR NOT errors MATCHES "is not function-selectable")
    message(FATAL_ERROR "naming a compilation-only ABI was accepted:\n${errors}")
endif()
