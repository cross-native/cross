# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A typedef that lowers alignment: accesses through it use the target's
# unaligned-safe sequences, as packed members do, in both MIPS byte orders,
# loading into their results directly, and the alignment-sensitive checks see
# the lowered alignment.
cmake_minimum_required(VERSION 3.20)

foreach(required CC OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile name source)
    file(WRITE "${OUTPUT}/${name}.x" "${source}\n")
    execute_process(COMMAND "${CC}" -S -O2 ${ARGN} "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    set(status "${status}" PARENT_SCOPE)
    set(diagnostics "${out}${err}" PARENT_SCOPE)
endfunction()

set(accesses [=[
typedef u32 u32_any [[aligned(1)]];
typedef u64 u64_any [[aligned(1)]];
typedef u16 u16_any [[aligned(1)]];
struct framed { u8 tag; u32_any value; };
global void put16(in u8 *p, in u16 v) { *(u16_any *)p = v; }
global u16 get16(in const u8 *p) { return *(const u16_any *)p; }
global void put32(in u8 *p, in u32 v) { *(u32_any *)p = v; }
global u32 get32(in const u8 *p) { return *(const u32_any *)p; }
global void put64(in u8 *p, in u64 v) { *(u64_any *)p = v; }
global u64 get64(in const u8 *p) { return *(const u64_any *)p; }
global u32 next32(in const u8 *p, in u32 i) { return *(const u32_any *)(p + i) + 3u32; }
global u64 next64(in const u8 *p, in u32 i) { return *(const u64_any *)(p + i) * 5u64; }
global u32_any *member(in struct framed *f) { return &f->value; }
global u8 lead;
global u32_any word;
global u32 getglobal() { return word; }
global void putglobal(in u32 v) { word = v; }
]=])

# Extract one function's assembly.
function(function_body assembly name result)
    string(FIND "${assembly}" "\n${name}:\n" begin)
    if(begin EQUAL -1)
        message(FATAL_ERROR "missing ${name}\n${assembly}")
    endif()
    string(SUBSTRING "${assembly}" ${begin} -1 rest)
    string(FIND "${rest}" "\n.size ${name}," end)
    string(SUBSTRING "${rest}" 0 ${end} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

# Each word access through the pointer is a left/right pair (LWL/LWR,
# SWL/SWR, LDL/LDR, SDL/SDR); no aligned access goes through it.
function(require_unaligned target body)
    string(REGEX MATCHALL "\t(lw|sw|ld|sd|lh|lhu|sh)\t[^\n]*" accesses "${body}")
    foreach(access IN LISTS accesses)
        if(NOT access MATCHES "\\(\\$(sp|fp|29|30)\\)$")
            message(FATAL_ERROR "${target}: aligned access through the pointer: ${access}\n${body}")
        endif()
    endforeach()
    # The generic word-GPR target can require a merge-load delay.
    set(gap "")
    if(target MATCHES "^mips(el)?-unknown-elf [a-z]")
        set(gap "(\tnop\n)?")
    endif()
    if(NOT body MATCHES "\t([ls][wd])l\t[^\n]*\n${gap}\t[ls][wd]r\t")
        message(FATAL_ERROR "${target}: no left/right pair\n${body}")
    endif()
endfunction()

# A halfword access through the pointer is two byte accesses.
function(require_bytes target body opcode)
    string(REGEX MATCHALL "\t(lh|lhu|sh)\t[^\n]*" accesses "${body}")
    string(REGEX MATCHALL "\t${opcode}\t" bytes "${body}")
    list(LENGTH bytes count)
    if(accesses OR count LESS 2)
        message(FATAL_ERROR "${target}: no byte pair\n${body}")
    endif()
endfunction()

if(TEST_ARCH STREQUAL "x86_64")
    compile(x86_64 "${accesses}" -target x86_64-unknown-linux-gnu)
    if(NOT status EQUAL 0 OR diagnostics MATCHES "warning")
        message(FATAL_ERROR "x86-64: unexpected diagnostics\n${diagnostics}")
    endif()

    # An atomic access needs the natural alignment that the typedef gave up.
    compile(atomic [=[
typedef u32 u32_any [[aligned(1)]];
global u32 load(in u32_any [[atomic]] *p) { return *p; }
]=] -target x86_64-unknown-linux-gnu)
    if(status EQUAL 0 OR NOT diagnostics MATCHES "atomic\\.x:[0-9]+:[0-9]+: error: an atomic object cannot be accessed through an under-aligned")
        message(FATAL_ERROR "atomic access through a lowered typedef was not diagnosed\n${diagnostics}")
    endif()
    return()
endif()

foreach(target mips-unknown-elf mipsel-unknown-elf "mips-unknown-elf -march=r3000"
               "mipsel-unknown-elf -march=r3000" "mips64-unknown-elf -mabi=n64"
               "mips64el-unknown-elf -mabi=n64")
    separate_arguments(flags NATIVE_COMMAND "-target ${target}")
    string(REGEX REPLACE "[^A-Za-z0-9]+" "_" name "${target}")
    compile(${name} "${accesses}" ${flags})
    if(NOT status EQUAL 0 OR diagnostics MATCHES "warning")
        message(FATAL_ERROR "${target}: unexpected diagnostics\n${diagnostics}")
    endif()
    file(READ "${OUTPUT}/${name}.s" assembly)
    foreach(function put32 get32 put64 get64 next32 next64 getglobal putglobal)
        function_body("${assembly}" ${function} body)
        require_unaligned("${target} ${function}" "${body}")
    endforeach()
    # A left half writes the result before the right half reads the address
    # again, so the result takes another register than the address and the
    # pair loads into it directly, never through $at.
    foreach(function get32 get64 next32 next64)
        function_body("${assembly}" ${function} body)
        if(body MATCHES "\t(lwl|ldl)\t[$](at|1),")
            message(FATAL_ERROR "${target} ${function}: a left/right load stages through $at\n${body}")
        endif()
    endforeach()
    function_body("${assembly}" get16 body)
    require_bytes("${target} get16" "${body}" "lbu")
    function_body("${assembly}" put16 body)
    require_bytes("${target} put16" "${body}" "sb")
endforeach()
