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
