# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# What AArch64 code generation does not support yet fails with one
# source-located diagnostic and writes no output; preprocessing and
# dependency output work for every source.

cmake_minimum_required(VERSION 3.20)

foreach(required CC OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

set(prefix "AArch64 code generation does not yet support")

# Writes SOURCE to NAME.x and expects one error at LINE:COLUMN whose text
# matches MESSAGE, at -O0 and -O2, with the options in FLAGS.
set(FLAGS "")
function(unsupported name line column message source)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    foreach(level -O0 -O2)
        file(REMOVE "${OUTPUT}/${name}.s")
        execute_process(COMMAND "${CC}" -target aarch64-none-elf ${level} ${FLAGS} -S "${OUTPUT}/${name}.x"
                                -o "${OUTPUT}/${name}.s"
                        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
        string(REGEX MATCHALL "error:" errors "${err}")
        list(LENGTH errors count)
        if(status EQUAL 0 OR NOT count EQUAL 1 OR
           NOT err MATCHES "${name}\\.x:${line}:${column}: error: ${message}" OR
           EXISTS "${OUTPUT}/${name}.s")
            message(FATAL_ERROR "${name} ${level}: expected one error at ${line}:${column} "
                                "matching '${message}'\n${out}${err}")
        endif()
    endforeach()
endfunction()

unsupported(f80 2 16 "${prefix} f80 values" "global f64 round(in f64 x) {
    f80 wide = x;
    return wide;
}
")
unsupported(oversize_vector 2 8 "the AArch64 ABI 'x' cannot place this function's parameters and result"
"typedef u32 big [[vector_size(8192)]];
global void sink(in big value) {}
")
unsupported(naked 1 18 "reachable end of naked function requires an explicit target control transfer"
"[[naked]] global void entry() {
}
")
unsupported(manual 1 8 "invalid or overlapping AArch64 manual register endpoints"
"global u32 pinned(in u32 a \"w1\", in u32 b) {
    return a + b;
}
")
unsupported(overlap_stack 1 8 "invalid or overlapping AArch64 manual register endpoints"
"global void overlap(in u64 a \"stack+0\", out u32 b \"stack+4\") { b = (u32)a; }")
unsupported(unaligned_stack 1 8 "invalid or overlapping AArch64 manual register endpoints"
"global u64 read(in u64 a \"stack+3\") { return a; }")
unsupported(output_address 1 8 "invalid or overlapping AArch64 manual register endpoints"
"global void overwrite(in u64 n \"x9\", out u64 b \"*x9\") { b = n; }")
unsupported(pop_result 1 36 "invalid or overlapping AArch64 manual register endpoints"
"[[stack_cleanup(\"callee\")]] global u64 read(in u64 n \"push\") -> \"stack\" { return n; }")
unsupported(unnamed_register 1 27 "invalid or overlapping AArch64 manual register endpoints"
"[[abi(\"aapcs64\")]] global u64 read(in u64 n \"x1\", ...) { return n; }")
unsupported(unnamed_stack 1 27 "invalid or overlapping AArch64 manual register endpoints"
"[[abi(\"aapcs64\")]] global u64 read(in u64 n \"stack\", ...) { return n; }")
set(FLAGS -mno-fp)
unsupported(nofp_aapcs 1 27 "the AArch64 ABI 'aapcs64' cannot place this function's parameters and result"
"[[abi(\"aapcs64\")]] global f128 root(in f128 x) { return x; }")
set(FLAGS "")
unsupported(tls 1 46 "local-dynamic TLS needs a definition in this module or non-default visibility"
"[[thread_local, tls_model(\"local-dynamic\")]] u32 slot;
global u32 read() {
    return slot;
}
")
unsupported(tail_stack 6 25 "AArch64 cannot satisfy musttail: the callee requires more incoming stack space than the caller provides"
"[[abi(\"aapcs64\"), noinline]] static u32 nine(in u32 a1, in u32 a2, in u32 a3, in u32 a4,
        in u32 a5, in u32 a6, in u32 a7, in u32 a8, in u32 a9) {
    return a1 + a9;
}
[[abi(\"aapcs64\")]] global u32 forward(in u32 x) {
    [[musttail]] return nine(x, x, x, x, x, x, x, x, x);
}
")
unsupported(tail_preserved 9 25
"${prefix} \\[\\[musttail\\]\\] calls that pass arguments in registers the caller preserves"
"[[noinline]] static u32 eighteen(in u32 a1, in u32 a2, in u32 a3, in u32 a4, in u32 a5,
        in u32 a6, in u32 a7, in u32 a8, in u32 a9, in u32 a10, in u32 a11, in u32 a12,
        in u32 a13, in u32 a14, in u32 a15, in u32 a16, in u32 a17, in u32 a18) {
    return a1 + a17 + a18;
}
// x passes the seventeenth and eighteenth arguments in x19 and x20, which
// the caller restores before a tail transfer.
global u32 forward(in u32 x) {
    [[musttail]] return eighteen(x, x, x, x, x, x, x, x, x, x, x, x, x, x, x, x, x, x);
}
")
unsupported(tail_reference 8 25 "${prefix} \\[\\[musttail\\]\\] by-address arguments without surviving copy storage"
"struct big { u64 words[3]; };
[[abi(\"aapcs64\"), noinline]] static u64 first(in struct big b) {
    return b.words[0];
}
[[abi(\"aapcs64\")]] global u64 forward(in u64 x) {
    struct big b;
    b.words[0] = x; b.words[1] = x; b.words[2] = x;
    [[musttail]] return first(b);
}
")

# Preprocessing and dependencies need no code generation.
set(valid "${OUTPUT}/valid.x")
file(WRITE "${valid}" "global i32 add(in i32 a, in i32 b) {\n    return a + b;\n}\n")
execute_process(COMMAND "${CC}" -target aarch64-none-elf -E "${valid}" -o -
                RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 0 OR NOT out MATCHES "global i32 add[(]in i32 a, in i32 b[)]")
    message(FATAL_ERROR "-E failed for aarch64\n${out}\n${err}")
endif()
execute_process(COMMAND "${CC}" -target aarch64-none-elf -M "${valid}"
                RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 0 OR NOT out MATCHES "^valid[.]o: [^\n]*valid[.]x\n$")
    message(FATAL_ERROR "-M failed for aarch64\n${out}\n${err}")
endif()
# COFF is not supported on AArch64.
execute_process(COMMAND "${CC}" -target aarch64-pc-windows-msvc -S "${valid}" -o "${OUTPUT}/windows.s"
                RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(status EQUAL 0 OR NOT err MATCHES "error: AArch64 code generation supports ELF and Mach-O objects only")
    message(FATAL_ERROR "aarch64-pc-windows-msvc was not rejected\n${out}\n${err}")
endif()

unsupported(tail_variadic 4 25
"${prefix} \\[\\[musttail\\]\\] calls from functions with bound variadic state"
"[[abi(\"aapcs64\")]] global u32 consume(in u32 count, in void *arguments);
[[abi(\"aapcs64\"), variadic(void *arguments \"va_list\")]]
global u32 forward(in u32 count, ...) {
    [[musttail]] return consume(count, arguments);
}
")

file(WRITE "${OUTPUT}/variadic_no_fp.x"
"[[abi(\"aapcs64\")]] global u32 consume(in u32 count, in void *arguments);
[[abi(\"aapcs64\"), variadic(void *arguments \"va_list\")]]
global u32 forward(in u32 count, ...) { return consume(count, arguments); }
")
foreach(level -O0 -O2)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -mno-fp ${level}
                    -S "${OUTPUT}/variadic_no_fp.x" -o "${OUTPUT}/variadic_no_fp.s"
                    RESULT_VARIABLE status ERROR_VARIABLE err)
    if(status EQUAL 0 OR NOT err MATCHES "variadic_no_fp.x:3:8: error: ${prefix} variadic SIMD register saves without the fp feature")
        message(FATAL_ERROR "variadic saves without fp were not diagnosed\n${err}")
    endif()
endforeach()

# The linker may introduce an IP0/IP1 scratch on a branch to another
# image, another independently placed section, or a preemptible symbol.
set(FLAGS "")
unsupported(naked_fixed 3 25 "musttail in a naked function requires a symbolic entry for a direct jump" [=[
[[clobber(), address(0x1000)]] global void fixed(u64 x "x16");
[[naked]] global void jump(u64 x "x16") {
    [[musttail]] return fixed(x);
}
]=])
unsupported(naked_external 3 18 "naked musttail argument in x16 may be overwritten by a linker veneer or PLT entry" [=[
[[clobber()]] void remote(u64 a "x16");
[[naked]] global void jump(u64 a "x16") {
    [[musttail]] return remote(a);
}
]=])
unsupported(naked_section 3 18 "naked musttail argument in w17 may be overwritten by a linker veneer or PLT entry" [=[
[[naked, section(".text.far")]] static void distant(u32 a "w17") { $::_ret(); }
[[naked]] global void jump(u32 a "w17") {
    [[musttail]] return distant(a);
}
]=])
set(FLAGS -fpic -fsemantic-interposition)
unsupported(naked_plt 3 18 "naked musttail argument in x17 may be overwritten by a linker veneer or PLT entry" [=[
[[naked]] global void replaceable(u64 a "x17") { $::_ret(); }
[[naked]] global void jump(u64 a "x17") {
    [[musttail]] return replaceable(a);
}
]=])
set(FLAGS "")
unsupported(naked_stack 3 14 "naked parameter 'ninth' is passed on the stack" [=[
[[naked, abi("aapcs64")]] global u64 pick(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h, u64 ninth) {
    register u64 result "x9";
    result = ninth;
    $::_ret();
}
]=])

# Missing destinations can also exhaust the allocator's scratch registers.
foreach(scratch IN ITEMS "" ", \"v0\", \"v1\"")
    unsupported(naked_restore 5 7 [=[AArch64 naked function needs clobber\("x19", "d8"\)]=]
"[[naked, clobber(\"memory\", \"x9\"${scratch})]]
global void restore(u64 *src, f64 *values) {
    register u64 r \"x19\";
    register f64 fp \"d8\";
    r = src[0];
    fp = values[0];
    $::_ret();
}
")
endforeach()
unsupported(naked_store 4 8 [=[AArch64 naked function needs clobber\("memory"\)]=] [=[
[[naked, clobber("x9")]]
global void save(u64 *p) {
    register u64 r "x19";
    *p = r;
    $::_ret();
}
]=])
unsupported(naked_frame_pointer 4 7 "AArch64 naked function cannot write the frame pointer 'x29'" [=[
[[naked, clobber("memory", "x9")]]
global void restore(u64 *src) {
    register u64 r "x29";
    r = src[0];
    $::_ret();
}
]=])
