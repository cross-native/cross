# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Zero-valued static objects, with or without an initializer of all zero
# bits, start in zero-filled storage; -fzero-init-in-data places them with
# the initialized data, with and without -fdata-sections, on every object
# format. A negative zero, an address, and a constant object keep theirs.
cmake_minimum_required(VERSION 3.20)

foreach(required CC OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

file(WRITE "${OUTPUT}.x"
    "global i32 zero_global;\n"
    "global i32 zero_explicit = 0;\n"
    "global f32 zero_floats[3] = { 0.0f32, 0.0f32, 0.0f32 };\n"
    "global f64 negative_zero = -0.0f64;\n"
    "global void *null_pointer = (void *)0;\n"
    "global i32 *address_value = &zero_explicit;\n"
    "global const u32 constant_zero = 0u32;\n"
    "[[noinit]] global u32 noinit_value;\n"
    "global i32 read_all() { return zero_global + zero_explicit + (i32)noinit_value; }\n")
file(WRITE "${OUTPUT}-tls.x"
    "[[thread_local]] global u32 zero_tls;\n"
    "global u32 read_tls() { return zero_tls; }\n")

function(compile output_var source target suffix)
    execute_process(COMMAND "${CC}" -S -target "${target}" ${ARGN} "${source}"
        -o "${OUTPUT}-${suffix}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${suffix} failed\n${out}\n${err}")
    endif()
    file(READ "${OUTPUT}-${suffix}.s" text)
    set(${output_var} "${text}" PARENT_SCOPE)
endfunction()

function(expect text suffix)
    foreach(pattern IN LISTS ARGN)
        if(NOT text MATCHES "${pattern}")
            message(FATAL_ERROR "${suffix} lacks '${pattern}'\n${text}")
        endif()
    endforeach()
endfunction()

function(reject text suffix)
    foreach(pattern IN LISTS ARGN)
        if(text MATCHES "${pattern}")
            message(FATAL_ERROR "${suffix} has '${pattern}'\n${text}")
        endif()
    endforeach()
endfunction()

# The label of each object follows the directive of its section.
set(targets_x86_64 x86_64-unknown-linux-gnu)
set(targets_mips mips-unknown-elf)
foreach(target IN LISTS targets_${TEST_ARCH})
    compile(text "${OUTPUT}.x" ${target} ${target}-default)
    expect("${text}" ${target}-default "\n[.]bss\n[^:]*zero_global:" "\n[.]bss\n[^:]*zero_explicit:"
        "\n[.]bss\n[^:]*zero_floats:" "\n[.]bss\n[^:]*null_pointer:"
        "\n[.]data\n[^:]*negative_zero:" "\n[.]data\n[^:]*address_value:"
        "[.]noinit\"?,\"aw\",@nobits\n[^:]*noinit_value:")
    reject("${text}" ${target}-default "[.]bss\n[^:]*constant_zero:")
    compile(text "${OUTPUT}.x" ${target} ${target}-data -fzero-init-in-data)
    expect("${text}" ${target}-data "\n[.]data\n[^:]*zero_global:" "\n[.]data\n[^:]*zero_explicit:"
        "[.]noinit\"?,\"aw\",@nobits\n[^:]*noinit_value:")
    reject("${text}" ${target}-data "[.]bss")
    compile(text "${OUTPUT}.x" ${target} ${target}-split -fdata-sections)
    expect("${text}" ${target}-split "\"[.]bss[.]zero_global\",\"aw\",@nobits")
    compile(text "${OUTPUT}.x" ${target} ${target}-split-data -fdata-sections -fzero-init-in-data)
    expect("${text}" ${target}-split-data "\"[.]data[.]zero_global\",\"aw\",@progbits"
        "\"[.]noinit[.]noinit_value\",\"aw\",@nobits")
    reject("${text}" ${target}-split-data "[.]bss")
endforeach()

if(NOT TEST_ARCH STREQUAL "x86_64")
    return()
endif()

compile(text "${OUTPUT}-tls.x" x86_64-unknown-linux-gnu tls-default)
expect("${text}" tls-default "\"[.]tbss\",\"awT\",@nobits\n[^:]*zero_tls:")
compile(text "${OUTPUT}-tls.x" x86_64-unknown-linux-gnu tls-data -fzero-init-in-data)
expect("${text}" tls-data "\"[.]tdata\",\"awT\",@progbits\n[^:]*zero_tls:")

set(coff x86_64-w64-windows-gnu)
compile(text "${OUTPUT}.x" ${coff} coff-default)
expect("${text}" coff-default "\n[.]bss\n[^:]*zero_global:")
compile(text "${OUTPUT}.x" ${coff} coff-data -fzero-init-in-data)
expect("${text}" coff-data "\n[.]data\n[^:]*zero_global:")
reject("${text}" coff-data "[.]bss")
compile(text "${OUTPUT}.x" ${coff} coff-split -fdata-sections)
expect("${text}" coff-split "\"[.]bss[$]zero_global\",\"bw\"")
compile(text "${OUTPUT}.x" ${coff} coff-split-data -fdata-sections -fzero-init-in-data)
expect("${text}" coff-split-data "\"[.]data[$]zero_global\",\"dw\"")
reject("${text}" coff-split-data "[.]bss")

set(macho x86_64-apple-darwin)
compile(text "${OUTPUT}.x" ${macho} macho-default)
expect("${text}" macho-default "__DATA,__bss,zerofill\n[^:]*_zero_global:")
compile(text "${OUTPUT}.x" ${macho} macho-data -fzero-init-in-data)
expect("${text}" macho-data "__DATA,__data\n[^:]*_zero_global:")
reject("${text}" macho-data "__bss")
