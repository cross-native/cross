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

unsupported(f128 1 26 "${prefix} f128 values" "global f128 copy(in f128 x) {
    return x;
}
")
unsupported(f80 2 16 "${prefix} f80 values" "global f64 round(in f64 x) {
    f80 wide = x;
    return wide;
}
")
set(vector_shapes "${prefix} vector values other than 64- and 128-bit vectors of two or more integer, f32, or f64 lanes")
unsupported(wide_vector 3 15 "${vector_shapes}" "typedef u32 u32x8 [[vector_size(32)]];
global u32 lane(in u32 a) {
    u32x8 v = (u32x8)a;
    return v[1];
}
")
unsupported(short_vector 3 14 "${vector_shapes}" "typedef u8 u8x4 [[vector_size(4)]];
global u8 lane(in u8 a) {
    u8x4 v = (u8x4)a;
    return v[1];
}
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
# Vectors need the SIMD and floating-point registers, and Cross calls no
# software floating-point routines.
set(FLAGS -mno-simd)
unsupported(nosimd 3 15 "${prefix} vector values without the simd extension" "typedef f32 f32x4 [[vector_size(16)]];
global f32 lane(in f32 a) {
    f32x4 v = (f32x4)a;
    return v[1];
}
")
set(FLAGS -mno-fp)
unsupported(nofp 1 25 "${prefix} floating-point values without the fp extension"
"global f64 scale(in f64 x) {
    return x * 2.0f64;
}
")
set(FLAGS "")
unsupported(tls 1 54 "TLS model 'global-dynamic' requires a hidden resolver call"
"[[thread_local, tls_model(\"global-dynamic\")]] static u32 slot = 1u32;
global u32 read() {
    return slot;
}
")
unsupported(tail_stack 6 25 "${prefix} \\[\\[musttail\\]\\] calls with stack arguments"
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
unsupported(tail_reference 8 25 "${prefix} \\[\\[musttail\\]\\] calls that pass records by reference"
"struct big {
    u64 words[3];
};
[[abi(\"aapcs64\"), noinline]] static u64 first(in struct big b) {
    return b.words[0];
}
[[abi(\"aapcs64\")]] global u64 forward(in struct big b) {
    [[musttail]] return first(b);
}
")
unsupported(tail_memory 12 25 "${prefix} \\[\\[musttail\\]\\] calls that return records in memory"
"struct big {
    u64 words[3];
};
[[abi(\"aapcs64\"), noinline]] static struct big make(in u64 x) {
    struct big b;
    b.words[0] = x;
    b.words[1] = x + 1u64;
    b.words[2] = x + 2u64;
    return b;
}
[[abi(\"aapcs64\")]] global struct big forward(in u64 x) {
    [[musttail]] return make(x);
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
# A Mach-O or COFF AArch64 triple has no code generator yet.
execute_process(COMMAND "${CC}" -target aarch64-apple-darwin -S "${valid}" -o "${OUTPUT}/darwin.s"
                RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(status EQUAL 0 OR NOT err MATCHES "error: AArch64 code generation supports ELF objects only")
    message(FATAL_ERROR "aarch64-apple-darwin was not rejected\n${out}\n${err}")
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
