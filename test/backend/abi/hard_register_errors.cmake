# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

execute_process(
    COMMAND "${CC}" -emit-llvm "${SOURCE}" -o "${OUTPUT}"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
)
if(status EQUAL 0)
    message(FATAL_ERROR "invalid hard register objects were accepted")
endif()

foreach(expected
        "an object location requires the register storage specifier"
        "hard register 'eax' does not match object type 'i64'"
        "overlapping hard register object 'r12'")
    if(NOT stderr MATCHES "${expected}")
        message(FATAL_ERROR "missing diagnostic: ${expected}\n${stdout}\n${stderr}")
    endif()
endforeach()

file(WRITE "${OUTPUT}.write.x" [=[global void hard_stack_pointer() {
    register uptr value "rsp" = 0;
}
]=])
execute_process(COMMAND "${CC}" -emit-llvm "${OUTPUT}.write.x" -o "${OUTPUT}.write"
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(status EQUAL 0 OR NOT stderr MATCHES "write.x:2:[0-9]+: error: cannot write read-only register 'rsp'")
    message(FATAL_ERROR "missing diagnostic for stack pointer initializer: ${stderr}")
endif()

# A managed function reached only by a raw jump must keep its definition.
file(WRITE "${OUTPUT}.read.x" [=[
[[naked]] global void jump() { goto destination; }
[[noinline]] static void destination() { return; }
global uptr stack_view() { register uptr p "rsp"; return p; }
global uptr frame_view() { register uptr p "rbp"; return p; }
]=])
execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -S -O2 "${OUTPUT}.read.x" -o -
    RESULT_VARIABLE status OUTPUT_VARIABLE asm ERROR_VARIABLE stderr)
if(NOT status EQUAL 0 OR NOT asm MATCHES "jmp[ \t]+[^\n]*_destination\n"
        OR NOT asm MATCHES "\n[^\n]*_destination:\n" OR NOT asm MATCHES "%rbp" OR NOT asm MATCHES "%rsp")
    message(FATAL_ERROR "invalid naked jump or register read: ${stderr}\n${asm}")
endif()

# Source validation rejects the address of a hard register object before
# lowering, so it is checked in a separate compilation.
file(WRITE "${OUTPUT}.address.x" "global void hard_address() {
    register i32 value \"r12d\" = 1;
    i32 *pointer = &value;
}
")
execute_process(
    COMMAND "${CC}" -emit-llvm "${OUTPUT}.address.x" -o "${OUTPUT}.address"
    RESULT_VARIABLE status
    ERROR_VARIABLE stderr
)
if(status EQUAL 0 OR NOT stderr MATCHES "a register object has no address")
    message(FATAL_ERROR "missing diagnostic: a register object has no address\n${stderr}")
endif()
