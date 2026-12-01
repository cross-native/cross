# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

file(MAKE_DIRECTORY "${OUTPUT}")
function(check name source expected)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    execute_process(COMMAND "${CC}" -S -g -O2 -target x86_64-unknown-linux-gnu
        -mmangling=itanium "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE error)
    if(expected)
        if(status EQUAL 0 OR NOT error MATCHES "${expected}")
            message(FATAL_ERROR "${name} expected '${expected}'\n${error}")
        endif()
        return()
    endif()
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} failed\n${error}")
    endif()
endfunction()

check(spelling [=[
typedef u32 B [[byte_order("big")]];
typedef u32 L [[byte_order("little")]];
global B big(in B *p) { return *p; }
global L little(in L *p) { return *p; }
global void copy(in B *to, in B *from) { *to = *from; }
global bool equal(in B *p) { return *p == 0x12345678u32; }
]=] "")
file(READ "${OUTPUT}/spelling.s" assembly)
foreach(spelling Eb_ El_)
    if(NOT assembly MATCHES "P[u0-9]*${spelling}u32")
        message(FATAL_ERROR "missing byte-order mangling '${spelling}'\n${assembly}")
    endif()
endforeach()
if(NOT assembly MATCHES "[.]uleb128[ \t]+101")
    message(FATAL_ERROR "missing DWARF endianity attribute")
endif()

check(unknown_order [=[
typedef u32 Word [[byte_order("middle")]];
]=] "byte_order requires")
check(pointer_attribute [=[
typedef u32 *Word [[byte_order("big")]];
]=] "requires an integer or floating typedef")
check(implicit_order [=[
typedef u32 B [[byte_order("big")]];
typedef u32 L [[byte_order("little")]];
global B *bad(in L *p) { return p; }
]=] "incompatible pointee types")
check(explicit_order [=[
typedef u32 B [[byte_order("big")]];
typedef u32 L [[byte_order("little")]];
global B *ok(in L *p) { return (B *)p; }
]=] "")
