# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
file(WRITE "${OUTPUT}/manual.x" [=[
[[noinline]]
global u64 named(in u64 first "rdi", ...) { return first; }
global u64 direct() { return named(1u64, 2u64); }
]=])
file(WRITE "${OUTPUT}/indirect.x" [=[
typedef u64 (*Reader)(in u64 first "rdi", ...);
global u64 indirect(in Reader reader) { return reader(1u64, 2u64); }
]=])

function(check_source target source expected)
    execute_process(COMMAND "${CC}" -target "${target}" -S -O2
                            "${source}" -o "${OUTPUT}/result.s"
                    RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(expected STREQUAL "")
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "${target} rejected ${source}\n${stderr}")
        endif()
    elseif(NOT status EQUAL 1 OR NOT stderr MATCHES ":[0-9]+:[0-9]+: error: ${expected}")
        message(FATAL_ERROR "${target} did not issue the expected diagnostic for ${source}\n${stderr}")
    endif()
endfunction()

if(TEST_ARCH STREQUAL "x86_64")
    check_source(x86_64-unknown-linux-gnu "${LANES}" "")
    check_source(x86_64-unknown-linux-gnu "${OUTPUT}/manual.x" "")
    check_source(x86_64-unknown-linux-gnu "${OUTPUT}/indirect.x" "")
elseif(TEST_ARCH STREQUAL "aarch64")
    check_source(aarch64-none-elf "${LANES}" "")
    check_source(aarch64-none-elf "${OUTPUT}/manual.x"
        "invalid or overlapping AArch64 manual register endpoints")
    check_source(aarch64-none-elf "${OUTPUT}/indirect.x"
        "the AArch64 ABI 'x' cannot place this call's arguments")
elseif(TEST_ARCH STREQUAL "mips")
    check_source(mips64-unknown-elf "${LANES}"
        "this operation on a 128-bit integer has no runtime-free lowering for the target")
    check_source(mips64-unknown-elf "${OUTPUT}/manual.x"
        "manual MIPS input requires a compatible location")
    check_source(mips64-unknown-elf "${OUTPUT}/indirect.x"
        "manual MIPS input requires a compatible location")

    file(WRITE "${OUTPUT}/overlap.x" [=[
global u64 illegal(in u64 first "a1", ...) { return first; }
]=])
    check_source(mips64-unknown-elf "${OUTPUT}/overlap.x"
        "manual endpoint overlaps an unnamed argument register")
endif()
