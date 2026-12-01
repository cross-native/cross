# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

file(MAKE_DIRECTORY "${OUTPUT}")
function(check name source expected)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    execute_process(COMMAND "${CC}" -S -O2 -target x86_64-unknown-linux-gnu
        -mmangling=itanium "--model=${MODEL}" "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE error)
    if(expected)
        if(status EQUAL 0 OR NOT error MATCHES "${expected}")
            message(FATAL_ERROR "${name} expected '${expected}'\n${error}")
        endif()
    elseif(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} failed\n${error}")
    endif()
endfunction()

check(distances [=[
typedef u32 [[address_space("fixed")]] *Near;
typedef u32 [[address_space("flat32")]] *Flat;
global const Near at = (Near)(u32 *)0x1210uptr;
$::static_assert((u32 *)at == (u32 *)0x1210uptr, "base addition");
$::static_assert(at == (u32 *)0x1210uptr, "comparison joins at generic space");
$::static_assert((uptr)at == 0x210uptr, "integer cast yields the stored distance");
$::static_assert(at + 1 > at && (at + 1) - at == 1iptr, "distance arithmetic");
$::static_assert((u32 *)(Near)0 == 0, "null conversion");
global u32 *up(in Near p) { return p; }
global u32 get(in Flat p) { return *p; }
]=] "")
file(READ "${OUTPUT}/distances.s" assembly)
foreach(spelling Un5_fixed Un6_flat32)
    if(NOT assembly MATCHES "${spelling}u32")
        message(FATAL_ERROR "missing named address-space mangling '${spelling}'")
    endif()
endforeach()

check(narrowing [=[
typedef u32 [[address_space("flat32")]] *Near;
global Near bad(in u32 *p) { return p; }
]=] "implicit pointer conversion changes address space")
check(unregistered [=[
typedef u32 [[address_space(7)]] *Device;
global Device p = 0;
]=] "address space 7 is not registered")
check(unknown_space [=[
typedef u32 [[address_space("missing")]] *Device;
]=] "unknown address_space model")
check(overflow [=[
typedef u32 [[address_space("fixed")]] *Near;
global Near p = (Near)(u32 *)0x11000uptr;
]=] "pointer distance is not representable")
check(runtime_base [=[
typedef u32 [[address_space("bank")]] *Near;
global Near p = (Near)(u32 *)0x11000uptr;
]=] "pointer distance is not representable")

file(WRITE "${OUTPUT}/width.x" "global i32 entry() { return 0; }\n")
foreach(width 24 -8 "\"32\"")
    file(WRITE "${OUTPUT}/width.xm"
        "address_space \"wrong_width\" { bits = ${width}; base = 0; }\n")
    execute_process(COMMAND "${CC}" -S -target x86_64-unknown-linux-gnu
        "--model=${OUTPUT}/width.xm" "${OUTPUT}/width.x" -o "${OUTPUT}/width.s"
        RESULT_VARIABLE status ERROR_VARIABLE error)
    if(status EQUAL 0 OR NOT error MATCHES
        "address_space 'wrong_width' requires a stored width of 8, 16, 32, or 64 bits")
        message(FATAL_ERROR "unexpected diagnostic for width ${width}\n${error}")
    endif()
endforeach()
