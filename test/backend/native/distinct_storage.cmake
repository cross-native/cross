# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")
file(WRITE "${OUTPUT}/distinct.xm" [=[
instruction "ra-mixed" {
    architecture = "aarch64";
    mnemonic = "ramixed";
    operands = ["rd:x", "rn:d"];
    encoding = "10101010000 rn:5 00000011111 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    distinct = [["rd", "rn"]];
    builtin = false;
}
instruction "ra-mips-memory" {
    architecture = "mips";
    mnemonic = "ramemory";
    operands = ["rt:gpr32", "address:mem32"];
    encoding = "100011 address.base:5 rt:5 address.offset:16";
    reads = ["memory"];
    writes = ["rt"];
    distinct = [["rt", "address"]];
    builtin = false;
}
instruction "ra-mips-pair" {
    architecture = "mips";
    mnemonic = "rapair";
    operands = ["fd:fpr64", "fs:fpr32"];
    encoding = "010001 10001 00000 fs:5 fd:5 000110";
    reads = ["fs"];
    writes = ["fd"];
    distinct = [["fd", "fs"]];
    builtin = false;
}
]=])
function(assemble target expected source)
    set(options)
    if(target STREQUAL "mips-unknown-elf")
        set(options -mfp32 -modd-spreg)
    endif()
    file(WRITE "${OUTPUT}/case.s" "${source}\n")
    execute_process(COMMAND "${AS}" -target ${target} ${options} "--model=${OUTPUT}/distinct.xm"
        "${OUTPUT}/case.s" -o "${OUTPUT}/case.o"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(expected STREQUAL "good")
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "valid distinct storage rejected: ${source}: ${errors}")
        endif()
    elseif(status EQUAL 0 OR NOT errors MATCHES "distinct registers")
        message(FATAL_ERROR "overlapping distinct storage accepted: ${source}: ${errors}")
    endif()
endfunction()
# Compare banks and memory bases, not the common encoding number or offset.
assemble(aarch64-none-elf good "ramixed x0, d0")
assemble(aarch64-none-elf good "ldr x0, [x1, #0]!")
assemble(aarch64-none-elf bad "ldr x1, [x1, #8]!")
assemble(aarch64-none-elf bad "ldr w1, [x1], #4")
assemble(aarch64-none-elf good "ldr xzr, [sp], #8")
assemble(aarch64-none-elf good "stp xzr, xzr, [sp, #-16]!")
assemble(aarch64-none-elf good "ldp x0, x1, [sp], #16")
assemble(aarch64-none-elf bad "ldp x0, x0, [sp]")
assemble(aarch64-none-elf bad "ldp d0, d0, [sp]")
# SIMD and GPR banks are separate, so q1 and x1 may share their number.
assemble(aarch64-none-elf good "ldp q0, q1, [x1], #32")
assemble(aarch64-none-elf bad "ldp x0, x1, [x1], #16")
assemble(aarch64-none-elf good "stxr wzr, w1, [sp]")
assemble(aarch64-none-elf bad "stxr w0, w1, [x0]")
assemble(aarch64-none-elf bad "stxr w0, x0, [sp]")
assemble(mips-unknown-elf good "ramemory $2, 2($3)")
assemble(mips-unknown-elf bad "ramemory $2, 4($2)")
# A double in FR=0 occupies both halves, including the odd single view.
assemble(mips-unknown-elf good "rapair $f2, $f4")
assemble(mips-unknown-elf bad "rapair $f2, $f3")
