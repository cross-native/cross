# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

file(MAKE_DIRECTORY "${OUTPUT}")
file(WRITE "${OUTPUT}/unused.x" [=[
[[abi("sysv_abi")]] global u64 identity(in u64 value) { return value; }
]=])
file(WRITE "${OUTPUT}/used.x" [=[
[[abi("sysv_abi")]] global u64 quotient(in u64 a, in u64 b) { return a / b; }
]=])
set(fixed -ffixed-rax -ffixed-edx -ffixed-r11d -ffixed-xmm2)
execute_process(
    COMMAND "${CC}" -target x86_64-unknown-linux-gnu -O2 -S ${fixed}
            "${OUTPUT}/unused.x" -o "${OUTPUT}/unused.s"
    RESULT_VARIABLE status ERROR_VARIABLE message)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "unused fixed staging registers must be accepted\n${message}")
endif()
execute_process(
    COMMAND "${CC}" -target x86_64-unknown-linux-gnu -O2 -S -ffixed-edx
            "${OUTPUT}/used.x" -o "${OUTPUT}/used.s"
    RESULT_VARIABLE status ERROR_VARIABLE message)
if(status EQUAL 0 OR NOT message MATCHES "reserved register 'rdx' is required by x86-64 instruction 'div'")
    message(FATAL_ERROR "fixed division staging must be diagnosed\n${message}")
endif()

function(require_register name reg mnemonic source)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    execute_process(
        COMMAND "${CC}" -target x86_64-unknown-linux-gnu -O2 -S "-ffixed-${reg}"
                ${ARGN} "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE message)
    if(status EQUAL 0 OR NOT message MATCHES "reserved register '${reg}' is required by x86-64 instruction '${mnemonic}'")
        message(FATAL_ERROR "missing ${mnemonic} register diagnostic\n${message}")
    endif()
endfunction()

require_register(shift rcx shl [=[
[[abi("sysv_abi")]] global u64 shift(in u64 a, in u64 b) { return a << b; }
]=])
require_register(exchange rax cmpxchg [=[
global u32 [[atomic]] cell;
global bool exchange(inout u32 old, in u32 next) {
    return $::atomic_compare_exchange(&cell, &old, next, $::memory::acq_rel, $::memory::acquire);
}
]=])
require_register(pair rbx cmpxchg16b [=[
global u128 [[atomic]] cell;
global bool exchange(inout u128 old, in u128 next) {
    return $::atomic_compare_exchange(&cell, &old, next, $::memory::acq_rel, $::memory::acquire);
}
]=] -march=x86-64-v3)
