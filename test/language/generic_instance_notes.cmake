# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
set(x86_64 -target x86_64-unknown-linux-gnu)
set(aarch64 -target aarch64-none-elf)
set(mips -mprofile=vr4300-o32)
set(powerpc -target powerpc-none-eabi)
function(reject name code)
    file(WRITE "${name}.x" "${code}")
    execute_process(COMMAND "${CC}" ${${TEST_ARCH}} -S "${name}.x" -o "${name}.s"
                    RESULT_VARIABLE status ERROR_VARIABLE error)
    if(NOT status EQUAL 1 OR error MATCHES "[$]G[0-9]")
        message(FATAL_ERROR "unexpected status or internal name: ${error}")
    endif()
    foreach(expected IN LISTS ARGN)
        string(FIND "${error}" "${expected}" index)
        if(index EQUAL -1)
            message(FATAL_ERROR "missing ${expected}: ${error}")
        endif()
    endforeach()
endfunction()
reject(member [=[static T bad<T>(T x) { return x.foo; }
global u64 f() {
    return bad(1u64)
         + bad(2u32);
}
]=] "member access requires a record object"
    "member.x:3:12: note: in instance 'bad::<u64>'"
    "member.x:4:12: note: in instance 'bad::<u32>'")
reject(assertion [=[static T check<T>(T x) { $::static_assert(sizeof(T) == 0, "size"); return x; }
global u32 f() { return check(1u32); }
]=] "$::static_assert failed: size" "assertion.x:2:25: note: in instance 'check::<u32>'")
