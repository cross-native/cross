# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Sibling MIR builders must run in source order on every compiler host.
cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")
file(WRITE "${OUTPUT}/order.x" [=[
struct record { u32 values[12]; };
global void derive(in struct record *to, in const struct record *from) {
    *to = (struct record){ *from };
}
global u32 count(in u32 x) { return $::popcount(x); }
global u64 product(in u64 a, in u64 b) { return a * b; }
]=])
execute_process(COMMAND "${CC}" -S -O0 -mprofile=r3000-o32
    --print-machine-after=selection "${OUTPUT}/order.x" -o "${OUTPUT}/order.s"
    RESULT_VARIABLE status ERROR_VARIABLE mir)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "lowering order fixture failed: ${mir}")
endif()
file(WRITE "${OUTPUT}/order.mir" "${mir}")

# Each function's selection dump ends at the next pass marker.
function(body name)
    string(FIND "${mir}" "function ${name}\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "missing selection dump for ${name}")
    endif()
    string(SUBSTRING "${mir}" ${start} -1 text)
    string(FIND "${text}" "# Machine IR" end)
    if(NOT end EQUAL -1)
        string(SUBSTRING "${text}" 0 ${end} text)
    endif()
    set(text "${text}" PARENT_SCOPE)
endfunction()
function(before first second)
    string(FIND "${text}" "${first}" a)
    string(FIND "${text}" "${second}" b)
    if(a EQUAL -1 OR b EQUAL -1 OR NOT a LESS b)
        message(FATAL_ERROR "expected '${first}' before '${second}':\n${text}")
    endif()
endfunction()

# Parameters 0/1 are to/from; %3 is the temporary's byte address. Form
# the source address before the destination in the initializer's copy.
body(derive)
before("mips.reinterpret %1:i32" "mips.reinterpret %3:i32")

# In (x >> 1) & 0x55555555, emit the shift before the mask constant.
body(count)
before("mips.constant 1:u32" "mips.constant 1431655765:u32")

# The high word is (mulh(a.low, b.low) + a.low*b.high) + a.high*b.low.
body(product)
string(REGEX MATCHALL "mips[.](mulh[.]u|mul|add) " operations "${text}")
set(expected "mips.mul ;mips.mulh.u ;mips.mul ;mips.add ;mips.mul ;mips.add ")
if(NOT operations STREQUAL expected)
    message(FATAL_ERROR "wide product builders changed order: ${operations}\n${text}")
endif()
