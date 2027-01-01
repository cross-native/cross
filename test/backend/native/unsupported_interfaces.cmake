# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
set(x86_64 -target x86_64-unknown-linux-gnu)
set(aarch64 -target aarch64-none-elf)
set(mips -mprofile=vr4300-o32)
set(powerpc -target powerpc-none-eabi)
function(reject name text reason)
    file(WRITE "${name}.x" "${text}\n")
    execute_process(COMMAND "${CC}" ${${TEST_ARCH}} -S "${name}.x" -o "${name}.s"
                    RESULT_VARIABLE status ERROR_VARIABLE error)
    if(NOT status EQUAL 1 OR NOT error MATCHES "${name}[.]x:1:[0-9]+: error: [^\n]*${reason}"
       OR error MATCHES "could not lower")
        message(FATAL_ERROR "${name} expected ${reason}: ${error}")
    endif()
endfunction()
reject(entry [=[[[interrupt("unknown")]] global void handler() {}]=] "no registered interrupt ABI")
reject(import [=[[[interrupt("unknown")]] void handler();]=] "no registered interrupt ABI")
set(type "typedef u32 sv [[scalable_vector(4)]];")
reject(argument "${type} global void f(sv x) {}" "scalable-vector values")
reject(result "${type} sv f();" "scalable-vector values")
