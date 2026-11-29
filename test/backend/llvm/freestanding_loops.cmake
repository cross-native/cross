# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

file(WRITE "${OUTPUT}.x" [=[
global u8 source[65536];
global u8 destination[65536];
global void copy_bytes(in uptr count) {
    for (uptr i = 0uptr; i < count; ++i) destination[i] = source[i];
}
global void fill_bytes(in u8 *p, in uptr count) {
    for (uptr i = 0uptr; i < count; ++i) p[i] = 0u8;
}
]=])
execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -O2 -emit-llvm
                "${OUTPUT}.x" -o "${OUTPUT}.ll" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${OPT}" -O3 -S "${OUTPUT}.ll" -o "${OUTPUT}.opt.ll"
                COMMAND_ERROR_IS_FATAL ANY)
file(READ "${OUTPUT}.opt.ll" ir)
if(ir MATCHES "@llvm\\.mem(set|cpy|move)")
    message(FATAL_ERROR "LLVM formed a memory intrinsic from a freestanding loop")
endif()
execute_process(COMMAND "${LLC}" -O3 -filetype=obj "${OUTPUT}.opt.ll" -o "${OUTPUT}.o"
                COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${NM}" -u "${OUTPUT}.o" COMMAND_ERROR_IS_FATAL ANY
                OUTPUT_VARIABLE undefined OUTPUT_STRIP_TRAILING_WHITESPACE)
if(undefined)
    message(FATAL_ERROR "Freestanding loops have undefined symbols: ${undefined}")
endif()
