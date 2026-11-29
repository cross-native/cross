# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A receiver relies on the promotion of what it receives: a sysv_abi narrow
# parameter and a result of the "promoted" ABI, which MODEL defines, are
# extended to 32 bits already, so extending them that far takes no MOVSX or
# MOVZX, and forwarding them to another promoting boundary none either.
cmake_minimum_required(VERSION 3.20)

foreach(required CC MODEL OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

file(WRITE "${OUTPUT}.x" "[[abi(\"sysv_abi\")]] {
    global i64 take(in i8 x);
    global i32 widen(in i8 c) { return (i32)c; }
    global u32 widen_unsigned(in u16 c) { return (u32)c; }
    global i32 sum(in i8 a, in i8 b) { return (i32)a + (i32)b; }
    global i64 relay(in i8 c) { return take(c); }
}
[[abi(\"promoted\")]] global i8 narrow(in u32 v);
[[abi(\"sysv_abi\")]] global i32 result(in u32 v) { return (i32)narrow(v) + 1; }
")
execute_process(
    COMMAND "${CC}" -S -O2 -target x86_64-unknown-linux-gnu "--model=${MODEL}"
            "${OUTPUT}.x" -o "${OUTPUT}.s"
    RESULT_VARIABLE status
    ERROR_VARIABLE stderr
)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "compilation failed\n${stderr}")
endif()
file(READ "${OUTPUT}.s" assembly)
foreach(function widen widen_unsigned sum relay result)
    string(FIND "${assembly}" "\n${function}:\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "no assembly for ${function}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 text)
    string(FIND "${text}" "\n.size ${function}," end)
    string(SUBSTRING "${text}" 0 ${end} text)
    if(text MATCHES "\tmov[sz][bw]")
        message(FATAL_ERROR "${function} extends what it received extended\n${text}")
    endif()
endforeach()
