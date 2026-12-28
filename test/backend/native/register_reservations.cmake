# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")
file(WRITE "${OUTPUT}/reserve.xm" [=[
profile "ra-reserved" {
    target = "aarch64-none-elf";
    reserved_registers = ["w9", "x18"];
}
]=])
file(WRITE "${OUTPUT}/simple.x" "global u64 sum(in u64 a, in u64 b) { return (a + b) * (a - b); }\n")
if(TEST_ARCH STREQUAL "aarch64")
    foreach(level O0 O2)
        execute_process(COMMAND "${CC}" -S -${level} "--model=${OUTPUT}/reserve.xm"
                        -mprofile=ra-reserved -ffixed-x10 "${OUTPUT}/simple.x" -o -
                        RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE errors)
        if(NOT status EQUAL 0 OR assembly MATCHES "[wx](9|10|18)[, \\n]")
            message(FATAL_ERROR "reserved AArch64 storage was used: ${errors}\n${assembly}")
        endif()
    endforeach()
endif()
if(TEST_ARCH STREQUAL "aarch64" OR TEST_ARCH STREQUAL "powerpc")
    file(WRITE "${OUTPUT}/returned.x" [=[
[[noinline, link_name("adjust")]]
static void adjust_cell(i32 ignored, i32 offset, inout i32 cell, out i32 copy) {
    cell = cell + offset;
    copy = cell ^ 12;
}
global i32 apply(i32 x) {
    i32 copy;
    adjust_cell(x, -7, x, copy);
    return x + copy;
}
]=])
    if(TEST_ARCH STREQUAL "aarch64")
        set(fixed -ffixed-w2 -ffixed-x0)
        set(returns "=x[02]([,\t]|$)")
    else()
        set(fixed -ffixed-r5 -ffixed-r3)
        set(returns "=r[35]([,\t]|$)")
    endif()
    execute_process(COMMAND "${CC}" -target "${TEST_ARCH}-unknown-linux-gnu" -O2 ${fixed}
                    --print-call-interfaces -S "${OUTPUT}/returned.x" -o "${OUTPUT}/returned.s"
                    RESULT_VARIABLE status ERROR_VARIABLE interfaces)
    if(NOT status EQUAL 0 OR NOT interfaces MATCHES "adjust\tprivate[^\n]*returned=2=" OR
       interfaces MATCHES "returned=[^\t\n]*${returns}")
        message(FATAL_ERROR "invalid private return register assignment: ${interfaces}")
    endif()
    file(WRITE "${OUTPUT}/vla.x" [=[
global u32 init(u32 n) {
    volatile u32 a[n];
    a[0] = n + 3;
    a[n - 1] = n;
    return a[0] + a[n - 1];
}
]=])
    if(TEST_ARCH STREQUAL "aarch64")
        set(fixed -ffixed-x16 -ffixed-x17)
        set(reserved "[wx]1[67][, )\n]")
    else()
        set(fixed -ffixed-r11 -ffixed-r12)
        set(reserved "%r1[12][, )\n]")
    endif()
    foreach(level O0 O2)
        execute_process(COMMAND "${CC}" -target "${TEST_ARCH}-unknown-linux-gnu"
                        -${level} ${fixed} -fcheck-machine-writes -S "${OUTPUT}/vla.x" -o -
                        RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE errors)
        if(NOT status EQUAL 0 OR assembly MATCHES "${reserved}")
            message(FATAL_ERROR "${TEST_ARCH} VLA used reserved storage: ${errors}")
        endif()
    endforeach()
endif()
if(TEST_ARCH STREQUAL "powerpc")
    set(atomic "${CMAKE_CURRENT_LIST_DIR}/../../target/powerpc/codegen/atomics.x")
    foreach(level O0 O2)
        execute_process(COMMAND "${CC}" -target powerpc-unknown-linux-gnu -${level}
                        -ffixed-r11 -ffixed-r7 -fcheck-machine-writes -S "${atomic}" -o -
                        RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE errors)
        if(NOT status EQUAL 0 OR assembly MATCHES "%r(7|11)[, )\n]")
            message(FATAL_ERROR "PowerPC atomic loop used reserved storage: ${errors}")
        endif()
    endforeach()
endif()
set(targets_aarch64 aarch64-none-elf)
set(targets_x86_64 x86_64-unknown-linux-gnu)
set(targets_mips mips-unknown-elf)
foreach(target IN LISTS targets_${TEST_ARCH})
    execute_process(COMMAND "${CC}" -target ${target} -ffixed-no_such_register
                    -S "${OUTPUT}/simple.x" -o -
                    RESULT_VARIABLE status OUTPUT_QUIET ERROR_VARIABLE errors)
    if(status EQUAL 0 OR NOT errors MATCHES "unknown reserved register")
        message(FATAL_ERROR "unknown reservation accepted: ${target}: ${errors}")
    endif()
endforeach()
if(TEST_ARCH STREQUAL "aarch64")
    file(WRITE "${OUTPUT}/distinct.xm" [=[
instruction "ra-distinct" {
    architecture = "aarch64";
    mnemonic = "radistinct";
    operands = ["rd:x", "rn:x"];
    encoding = "10101010000 rn:5 00000011111 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    distinct = [["rd", "rn"]];
    builtin = false;
}
]=])
    file(WRITE "${OUTPUT}/good.s" "radistinct x1, x2\n")
    file(WRITE "${OUTPUT}/bad.s" "radistinct x1, x1\n")
    execute_process(COMMAND "${AS}" -target aarch64-none-elf "--model=${OUTPUT}/distinct.xm"
                    "${OUTPUT}/good.s" -o "${OUTPUT}/good.o"
                    RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "distinct model rejected: ${errors}")
    endif()
    execute_process(COMMAND "${AS}" -target aarch64-none-elf "--model=${OUTPUT}/distinct.xm"
                    "${OUTPUT}/bad.s" -o "${OUTPUT}/bad.o"
                    RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(status EQUAL 0 OR NOT errors MATCHES "distinct registers")
        message(FATAL_ERROR "equal distinct operands accepted: ${errors}")
    endif()
endif()

# Keep enough independent values alive across a call to exercise preserved
# palettes as well as volatile ones on both existing allocators.
set(pressure "global volatile u32 data[32];\n[[abi(\"@ABI@\")]] global u32 touch();\nglobal u32 pressure() {\n")
foreach(index RANGE 0 29)
    string(APPEND pressure "  const u32 v${index} = data[${index}];\n")
endforeach()
string(APPEND pressure "  const u32 called = touch();\n  return called")
foreach(index RANGE 0 29)
    string(APPEND pressure " + v${index}")
endforeach()
string(APPEND pressure ";\n}\n")
file(WRITE "${OUTPUT}/legacy.xm" [=[
profile "ra-mips" {
    target = "mips-unknown-elf";
    abi = "o32";
    reserved_registers = ["s1"];
}
profile "ra-x86" {
    target = "x86_64-unknown-linux-gnu";
    abi = "sysv_abi";
    reserved_registers = ["r13d"];
}
]=])
set(architectures_mips mips)
set(architectures_x86_64 x86)
foreach(architecture IN LISTS architectures_${TEST_ARCH})
    if(architecture STREQUAL "mips")
        set(abi o32)
        set(target mips-unknown-elf)
        set(fixed s0)
        set(used "[$]s0")
        set(forbidden "[$]s[01]")
    else()
        set(abi sysv_abi)
        set(target x86_64-unknown-linux-gnu)
        set(fixed r12d)
        set(used "%r12")
        set(forbidden "%r1[23]")
    endif()
    string(REPLACE "@ABI@" "${abi}" source "${pressure}")
    file(WRITE "${OUTPUT}/${architecture}.x" "${source}")
    execute_process(COMMAND "${CC}" -target ${target} -mabi=${abi} -O2 -S "${OUTPUT}/${architecture}.x" -o -
                    RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE errors)
    if(NOT status EQUAL 0 OR NOT assembly MATCHES "${used}")
        message(FATAL_ERROR "${architecture} fixture did not exercise its palette: ${errors}\n${assembly}")
    endif()
    execute_process(COMMAND "${CC}" "--model=${OUTPUT}/legacy.xm" -mprofile=ra-${architecture}
                    -ffixed-${fixed} -O2 -S "${OUTPUT}/${architecture}.x" -o -
                    RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE errors)
    if(NOT status EQUAL 0 OR assembly MATCHES "${forbidden}")
        message(FATAL_ERROR "${architecture} reservation violated: ${errors}\n${assembly}")
    endif()
endforeach()

if(TEST_ARCH STREQUAL "x86_64")
    foreach(reg eax r11 xmm3)
        execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -ffixed-${reg}
                        -O2 -S "${OUTPUT}/simple.x" -o -
                        RESULT_VARIABLE status OUTPUT_QUIET ERROR_VARIABLE errors)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "unused x86-64 staging reservation -ffixed-${reg} rejected: ${errors}")
        endif()
    endforeach()
elseif(TEST_ARCH STREQUAL "mips")
    execute_process(COMMAND "${CC}" -target mips-unknown-elf -ffixed-t0
                    -O2 -S "${OUTPUT}/simple.x" -o -
                    RESULT_VARIABLE status OUTPUT_QUIET ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "MIPS could not replace a reserved staging register: ${errors}")
    endif()

    # A fifth word needs t0 under the private ABI and a stack slot under o32.
    # After an integer, a double uses f12/f13 privately and a2/a3 under o32.
    file(WRITE "${OUTPUT}/fixed_private.x" [=[
[[noinline]] static u32 fifth(u32 a, u32 b, u32 c, u32 d, u32 e) {
    return a + b * c + d * e;
}
global u32 wrapper(u32 x) { return fifth(x, x+1, x+2, x+3, x+4) + 11; }
[[noinline]] static u32 second(u32 x, f64 y) { return x + (u32)y; }
global u32 from_pair(u32 x) { return second(x, (f64)x + 3.0) + 11; }
]=])
    execute_process(COMMAND "${CC}" -target mips-unknown-elf -march=mips32r2 -mabi=o32
                    -O2 -fprivate-abi -mfp32 -ffixed-t0 -ffixed-f13 -fcheck-machine-writes
                    -S "${OUTPUT}/fixed_private.x" -o -
                    RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE errors)
    if(NOT status EQUAL 0 OR assembly MATCHES "[$]t0|[$]f1[23]([^0-9]|$)")
        message(FATAL_ERROR "private arguments used reserved t0 or the f12/f13 pair: ${errors}")
    endif()

    # A reserved FR=0 register still names its pair in a save: an o32 entry that
    # calls a function preserving no FPR saves each even/odd pair as a doubleword,
    # also the pair whose even register is outside the palette. The caller must
    # not learn which registers the callee leaves alone.
    file(WRITE "${OUTPUT}/fixed_pair.x" "[[noinline]] global u32 xcallee(in u32 a) { return a * 3u32; }\n[[abi(\"o32\"), noinline]] global u32 entry(in u32 a) { return xcallee(a) + 1u32; }\n")
    foreach(fixed_case "mips32r2;-mfp32;-O2;f20" "mips32;-O2;f24" "mips2;-O0;f30")
        list(POP_BACK fixed_case reg)
        list(POP_FRONT fixed_case march)
        execute_process(COMMAND "${CC}" -target mips-unknown-elf -march=${march} ${fixed_case}
                        -fno-ipa-ra -ffixed-${reg} -S "${OUTPUT}/fixed_pair.x" -o -
                        RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE errors)
        if(NOT status EQUAL 0 OR NOT assembly MATCHES "sdc1[\t ]+[$]${reg},")
            message(FATAL_ERROR "${march} -ffixed-${reg} lost its pair save: ${errors}\n${assembly}")
        endif()
    endforeach()
elseif(TEST_ARCH STREQUAL "aarch64")
    # A conservative PHI-cycle estimate must not reject encodable wide accesses.
    set(wide "global volatile u64 wide_data[700];\nglobal u64 wide(in u64 n) {\n")
    foreach(index RANGE 0 699)
        string(APPEND wide "  u64 s${index} = wide_data[${index}];\n")
    endforeach()
    string(APPEND wide "  for (u64 k = 0u64; k < n; ++k) {\n")
    foreach(index RANGE 0 699)
        math(EXPR next "(${index} + 1) % 700")
        string(APPEND wide "    s${index} = s${index} + s${next};\n")
    endforeach()
    string(APPEND wide "  }\n  return 0u64")
    foreach(index RANGE 0 699)
        string(APPEND wide " + s${index}")
    endforeach()
    string(APPEND wide ";\n}\n")
    file(WRITE "${OUTPUT}/wide.x" "${wide}")
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -mabi=aapcs64 -O2
                    -ffixed-x16 -fcheck-machine-writes -S "${OUTPUT}/wide.x" -o -
                    RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE errors)
    if(NOT status EQUAL 0 OR assembly MATCHES "[wx]16[, \n]")
        message(FATAL_ERROR "encodable wide PHI homes incorrectly require x16: ${errors}")
    endif()
    set(frame_repro "${CMAKE_CURRENT_LIST_DIR}/../../target/aarch64/codegen/allocator/regressions")
    execute_process(COMMAND "${CC}" -target aarch64-none-elf "--model=${frame_repro}/models.xm"
                    -ffixed-x16 -O2 -S "${frame_repro}/preserved_x16_frame_scratch.x" -o -
                    RESULT_VARIABLE status OUTPUT_QUIET ERROR_VARIABLE errors)
    if(status EQUAL 0 OR NOT errors MATCHES "large AArch64 frame access requires reserved register x16")
        message(FATAL_ERROR "a required reserved x16 was not diagnosed: ${errors}")
    endif()
endif()
