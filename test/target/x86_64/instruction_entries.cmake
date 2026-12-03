# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
set(target -target x86_64-unknown-linux-gnu)
set(model "${OUTPUT}/extra.xm")
set(loaded "--model=${model}")

function(run)
    execute_process(COMMAND ${ARGV} RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${ARGV} failed\n${stderr}")
    endif()
endfunction()

function(reject expected)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE status OUTPUT_QUIET ERROR_VARIABLE stderr)
    if(status EQUAL 0 OR NOT stderr MATCHES "${expected}")
        message(FATAL_ERROR "Expected '${expected}' from ${ARGN}\n${stderr}")
    endif()
endfunction()

file(WRITE "${model}" [=[
instruction "extra.branch.encodings" {
    architecture = "x86-64";
    forms = ["loopagain rel8 : legacy one 75 d near=0f85"];
}

instruction "loopagain.interface" {
    architecture = "x86-64";
    mnemonic = "loopagain";
    operands = ["to:rel8"];
    encoding = "forms";
    builtin = false;
}

instruction "swapword" {
    architecture = "x86-64";
    operands = ["dst:gpr64"];
    encoding = "legacy 0f c8 o w";
    reads = ["dst"];
    writes = ["dst"];
    latency = 3;
    issue = 2;
}

instruction "extraswap" {
    architecture = "x86-64";
    alias = "swapword";
}

instruction "loadword" {
    architecture = "x86-64";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "legacy one 8b rm w";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "shiftvector" {
    architecture = "x86-64";
    operands = ["dst:ymm", "src:ymm", "count:i8"];
    encoding = "vex 0f 72 vm pp=66 digit=6 l256";
    features = ["avx2"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "addvector" {
    architecture = "x86-64";
    operands = ["dst:zmm", "a:zmm", "b:mem512", "mask:k"];
    encoding = "evex 0f 58 rvm l512 mask zero broadcast32 tuple=full";
    requires = ["avx512f"];
    reads = ["a", "memory"];
    writes = ["dst"];
    mask = "mask";
    zeroing = true;
    broadcast = "b";
    broadcast_count = 16;
}

instruction "roundvec" {
    architecture = "x86-64";
    operands = ["dst:zmm", "a:zmm", "b:zmm", "control:i8"];
    encoding = "evex 0f3a 50 rvm pp=66 l512 sae";
    requires = ["avx512dq"];
    reads = ["a", "b"];
    writes = ["dst"];
    rounding = "sae";
}

instruction "alwayspause" {
    architecture = "x86-64";
    encoding = "legacy one 90 none pp=f3";
}

instruction "rdpru" {
    architecture = "x86-64";
    encoding = "legacy 0f 01 none modrm=fd";
    reads = ["rcx"];
    writes = ["rax", "rdx"];
    volatile = true;
}
]=])

set(source "${OUTPUT}/extra.s")
file(WRITE "${source}" [=[
.text
loopagain 1f
.fill 130,1,0x90
1: loopagain 1b
swapword %r9
extraswap %rax
loadword 32(%r12,%r10,4), %r11
loadword obj@GOTPCREL(%rip), %r11
shiftvector $8, %ymm10, %ymm9
addvector 64(%r12){1to16}, %zmm19, %zmm18{%k2}{z}
alwayspause
rdpru
.intel_syntax noprefix
swapword r11
]=])
set(reference "${OUTPUT}/reference.s")
file(WRITE "${reference}" [=[
.text
jne 1f
.fill 130,1,0x90
1: jne 1b
bswapq %r9
bswapq %rax
movq 32(%r12,%r10,4), %r11
movq obj@GOTPCREL(%rip), %r11
vpslld $8, %ymm10, %ymm9
vaddps 64(%r12){1to16}, %zmm19, %zmm18{%k2}{z}
pause
.byte 0x0f, 0x01, 0xfd
.intel_syntax noprefix
bswap r11
]=])
run("${AS}" ${target} "${loaded}" -march=skylake-avx512 "${source}" -o "${OUTPUT}/extra.o")
run("${AS}" ${target} -march=skylake-avx512 "${reference}" -o "${OUTPUT}/reference.o")
run("${CMAKE_COMMAND}" -E compare_files "${OUTPUT}/extra.o" "${OUTPUT}/reference.o")
reject("unknown instruction 'swapword'" "${AS}" ${target} "${source}" -o "${OUTPUT}/bad.o")
reject("shiftvector.*unavailable" "${AS}" ${target} "${loaded}" "${source}" -o "${OUTPUT}/bad.o")
reject("addvector.*unavailable" "${AS}" ${target} "${loaded}" -mavx2 "${source}" -o "${OUTPUT}/bad.o")

set(explicit "${OUTPUT}/explicit.x")
file(WRITE "${explicit}" [=[
[[naked, link_name("custom_swap")]]
global u64 custom_swap() -> "rax" {
    register u64 word "rax" = 0x0102030405060708;
    $::_extraswap(word);
    $::_ret();
}

[[naked, link_name("read_extra_register"), clobber("rax", "rdx")]]
global void read_extra_register(in u32 selector "ecx") {
    $::_rdpru();
    $::_ret();
}
]=])
run("${CC}" ${target} "${loaded}" -c -save-temps "${explicit}" -o "${OUTPUT}/explicit.o")
file(READ "${OUTPUT}/explicit.s" listing)
if(NOT listing MATCHES "extraswap[ \t]+%rax" OR NOT listing MATCHES "
[ 	]+rdpru
")
    message(FATAL_ERROR "The explicit built-ins did not emit their model mnemonics")
endif()
# Keep the same listing path in both objects, including their ELF file symbols.
string(REPLACE "extraswap" "bswapq" listing "${listing}")
string(REPLACE "	rdpru
" "	.byte 0x0f, 0x01, 0xfd
" listing "${listing}")
file(WRITE "${OUTPUT}/explicit.s" "${listing}")
run("${AS}" ${target} "${OUTPUT}/explicit.s" -o "${OUTPUT}/explicit-reference.o")
run("${CMAKE_COMMAND}" -E compare_files "${OUTPUT}/explicit.o" "${OUTPUT}/explicit-reference.o")
reject("extraswap" "${CC}" ${target} -c "${explicit}" -o "${OUTPUT}/bad.o")

set(ordinary "${OUTPUT}/ordinary.x")
file(WRITE "${ordinary}" [=[
global u64 ordinary(u64 x) {
    return $::bswap(x);
}
]=])
foreach(level O0 O2 O3 Os)
    run("${CC}" ${target} "-${level}" -S "${ordinary}" -o "${OUTPUT}/base.s")
    run("${CC}" ${target} "${loaded}" "-${level}" -S "${ordinary}" -o "${OUTPUT}/new.s")
    run("${CMAKE_COMMAND}" -E compare_files "${OUTPUT}/base.s" "${OUTPUT}/new.s")
endforeach()
file(READ "${OUTPUT}/new.s" listing)
if(NOT listing MATCHES "bswapq" OR listing MATCHES "(extra|word)swap")
    message(FATAL_ERROR "Ordinary byte-swap lowering did not select the shipped instruction")
endif()

set(invalid "${OUTPUT}/invalid.xm")
file(WRITE "${invalid}" [=[
instruction "broken" {
    architecture = "x86-64";
    operands = ["dst:gpr64", "a:gpr64"];
    encoding = "vex 0f 58 rvm";
}
]=])
reject("invalid[.]xm:4: error: too few operands" "${CC}" ${target} "--model=${invalid}" --print-instructions)
file(WRITE "${invalid}" [=[
instruction "alternate.swap" {
    mnemonic = "bswapq";
    architecture = "x86-64";
    operands = ["dst:gpr64"];
    encoding = "legacy 0f c8 o";
}
]=])
reject("already has shipped encodings" "${CC}" ${target} "--model=${invalid}" --print-instructions)

file(WRITE "${invalid}" [=[
instruction "intelonly" {
    architecture = "x86-64";
    encoding = "legacy one 90 none intel-only";
    builtin = "intelonly";
}
]=])
reject("unavailable in 64-bit AT&T assembly" "${CC}" ${target} "--model=${invalid}" --print-instructions)


file(WRITE "${invalid}" [=[
instruction "extra.family" {
    architecture = "x86-64";
    forms = ["bswapq gpr64 : legacy 0f c8 o w"];
}
]=])
reject("already has shipped encodings" "${AS}" ${target} "--model=${invalid}" "${source}" -o "${OUTPUT}/bad.o")


file(WRITE "${OUTPUT}/round.x" [=[
typedef f32 f32x16 [[ext_vector_type(16)]];
[[naked]]
global void rounded() {
    register f32x16 dst "zmm0";
    register f32x16 left "zmm1";
    register f32x16 right "zmm2";
    $::_roundvec(dst, left, right, 3);
    $::_ret();
}
]=])
run("${CC}" ${target} "${loaded}" -mavx512dq -c "${OUTPUT}/round.x" -o "${OUTPUT}/round.o")

foreach(option unmasked-zero positioned-rounding gas-fixups prefix-padding)
    file(WRITE "${invalid}" "instruction \"badoption\" { architecture = \"x86-64\"; forms = [\"badoption : legacy one 90 none ${option}\"]; }")
    reject("unknown or repeated encoding option" "${CC}" ${target} "--model=${invalid}" --print-instructions)
endforeach()
file(WRITE "${invalid}" "instruction \"badfamily\" { architecture = \"x86-64\"; encoding_defaults = \"\"; forms = [\"badfamily : legacy one 90 none\"]; }")
reject("encoding_defaults" "${CC}" ${target} "--model=${invalid}" --print-instructions)
file(WRITE "${invalid}" "instruction \"badencoding\" { architecture = \"x86-64\"; encoding = \"native\"; }")
reject("expected 'SPACE MAP OPCODE LAYOUT'" "${CC}" ${target} "--model=${invalid}" --print-instructions)
