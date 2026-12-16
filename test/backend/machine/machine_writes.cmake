# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

file(MAKE_DIRECTORY "${OUTPUT}")
file(WRITE "${OUTPUT}/writes.x" [=[
global u64 quotient(in u64 a, in u64 b) { return a / b; }
global i32 product32(in i32 a, in i32 b) { return a * b; }
global i32 quotient32(in i32 a, in i32 b) { return a / b; }
global f32 product(in f32 a, in f32 b) { return a * b; }
global bool ordered(in f32 a, in f32 b) { return a < b; }
[[noreturn]] global void stop(u64 code);
[[noinline, noreturn]] void stop_after(in u64 code) { stop(code + 1); }
global u64 checked(in u64 a, in u64 b) {
    if (b == 0) stop_after(a);
    return a / b;
}
]=])
if(EMULATED_TLS)
    file(APPEND "${OUTPUT}/writes.x" [=[
[[thread_local, tls_model("local-exec")]] static u64 thread_cell;
[[runtime_only]] global u64 *thread_cell_address() { return &thread_cell; }
[[runtime_only]] global void write_special(in u32 word, in f32 a, in f32 b) {
    $::_mthi(word);
    $::_mtlo(word);
    $::_ctc1(word, 31);
    $::_c_eq_s(a, b);
}
]=])
endif()
if("${TARGET}" STREQUAL "aarch64-none-elf")
    file(APPEND "${OUTPUT}/writes.x" [=[
[[thread_local, tls_model("global-dynamic")]] static u64 thread_cell;
[[runtime_only]] global u64 *thread_cell_address() { return &thread_cell; }
]=])
endif()
foreach(mode -fno-check-machine-writes -fcheck-machine-writes)
    execute_process(
        COMMAND "${CC}" -target "${TARGET}" ${FLAGS} -O2 -S "${mode}"
                "${OUTPUT}/writes.x" -o "${OUTPUT}/${mode}.s"
        RESULT_VARIABLE status ERROR_VARIABLE message)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${mode} failed\n${message}")
    endif()
endforeach()
file(READ "${OUTPUT}/-fcheck-machine-writes.s" audited)
file(READ "${OUTPUT}/-fno-check-machine-writes.s" ordinary)
if(NOT audited STREQUAL ordinary)
    message(FATAL_ERROR "write auditing changed generated assembly")
endif()
if("${TARGET}" STREQUAL "aarch64-none-elf" AND NOT audited MATCHES "R_AARCH64_TLSDESC_CALL")
    message(FATAL_ERROR "missing the AArch64 TLS descriptor calling sequence")
endif()
