# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Division by a constant selects multiply-high sequences under a speed
# objective, keeps the divide under a size objective or -fno-div-by-constant,
# and honors an explicit -fdiv-by-constant at -O0.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

function(compile name)
    execute_process(COMMAND "${CC}" -S ${ARGN} "${SOURCE}" -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "division compile ${name} failed\n${err}")
    endif()
    file(READ "${OUTPUT}-${name}.s" assembly)
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

function(body function terminator)
    string(FIND "${assembly}" "\n${function}:" start)
    if(start LESS 0)
        message(FATAL_ERROR "missing function ${function}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 text)
    string(FIND "${text}" "${terminator} ${function}" end)
    string(SUBSTRING "${text}" 0 ${end} text)
    set(text "${text}" PARENT_SCOPE)
endfunction()

function(expect mode function terminator pattern present)
    body(${function} "${terminator}")
    if(present AND NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${mode}: ${function} lacks '${pattern}'\n${text}")
    elseif(NOT present AND text MATCHES "${pattern}")
        message(FATAL_ERROR "${mode}: ${function} has '${pattern}'\n${text}")
    endif()
endfunction()

if(TEST_ARCH STREQUAL "arm")
    # Without a divide instruction the alternative is a loop over the bits.
    foreach(cpu "armv7-unknown-linux-gnueabihf;-march=cortex-a8" "armv6k-none-eabi" "armv4t-none-eabi;-mthumb"
                "thumbv6m-none-eabi")
        compile("${cpu}" -target ${cpu} -O2)
        foreach(function quotient_508 quotient_609 remainder_613)
            expect("${cpu}" ${function} ".size" "\t([su]mull|muls) " TRUE)
            expect("${cpu}" ${function} ".size" "\tb(cc|cs|ne|eq|hi|ls|ge|lt) " FALSE)
        endforeach()
    endforeach()
    return()
endif()

if(TEST_ARCH STREQUAL "mips")
    set(r3000 -target mips-unknown-elf -march=r3000 -mabi=o32)
    compile(r3000-O2 ${r3000} -O2)
    # Scheduling may run independent work before the MFHI.
    expect(r3000-O2 quotient_508 ".end" "\tdivu?\t" FALSE)
    expect(r3000-O2 quotient_508 ".end" "\tmultu\t[^\n]*\n(\t[a-z]+\t[^\n]*\n)*\tmfhi\t" TRUE)
    expect(r3000-O2 quotient_609 ".end" "\tmult\t[^\n]*\n(\t[a-z]+\t[^\n]*\n)*\tmfhi\t" TRUE)
    expect(r3000-O2 remainder_613 ".end" "\tdivu?\t" FALSE)
    # 64-bit quotients multiply the words of their pairs instead of running the
    # shift-and-subtract loop, which a size goal keeps once for all callers.
    set(pair_loop "\tli\t[$][a-z0-9]+,64\n")
    foreach(function quotient_707 remainder_707 quotient_810 remainder_811)
        expect(r3000-O2 ${function} ".end" "${pair_loop}" FALSE)
        expect(r3000-O2 ${function} ".end" "\tmultu\t" TRUE)
    endforeach()
    compile(r3000-Os ${r3000} -Os)
    expect(r3000-Os quotient_707 ".end" "${pair_loop}" FALSE)
    expect(r3000-Os quotient_707 ".end" "\tj(al)?\t__cross_div_u64\n" TRUE)
    expect(r3000-Os __cross_div_u64 ".end" "${pair_loop}" TRUE)
    compile(r3000-Os-inline ${r3000} -Os -fno-share-operations)
    expect(r3000-Os-inline quotient_707 ".end" "${pair_loop}" TRUE)

    set(vr4300 -target mips-unknown-elf -march=vr4300 -mabi=o32)
    compile(vr4300-O2 ${vr4300} -O2)
    expect(vr4300-O2 quotient_707 ".end" "\tddivu\t" FALSE)
    expect(vr4300-O2 quotient_707 ".end" "\tdmultu\t" TRUE)
    expect(vr4300-O2 quotient_810 ".end" "\tdmult\t" TRUE)

    # sample's fifth argument occupies t0 in x32. Its callers still need the
    # conditional colors of the staging palette inside the quotient loops. With
    # exact private registers the quotients would leave them volatile ones.
    compile(x32-pressure -target mips-unknown-elf -march=mips32r2 -mabi=x32 -O2 -g -fno-ipa-ra)
    body(check_701 ".end")
    string(REGEX MATCHALL "\tlw\t" loads "${text}")
    string(REGEX MATCHALL "\tsw\t" stores "${text}")
    list(LENGTH loads load_count)
    list(LENGTH stores store_count)
    if(NOT text MATCHES "\tli\t[$]t0,0\n")
        message(FATAL_ERROR "check_701 did not form the fifth argument in t0")
    endif()
    if(load_count GREATER 12 OR store_count GREATER 11)
        message(FATAL_ERROR "x32 staging introduced spills in check_701 (${load_count} lw, ${store_count} sw)")
    endif()
    return()
endif()

set(x86 -target x86_64-unknown-linux-gnu)
set(x86_divide "\t(i)?div[lq]\t")

compile(x86-O2 ${x86} -O2)
string(REGEX MATCHALL "\n(quotient|remainder)_[0-9]+:" labels "${assembly}")
list(LENGTH labels count)
if(count LESS 200)
    message(FATAL_ERROR "expected every divisor function, found ${count}")
endif()
foreach(label IN LISTS labels)
    string(REGEX REPLACE "[\n:]" "" function "${label}")
    # Full-width u128 / 10 and i128 / 7 need more than a word's
    # multiply-high. Their wide expansion divides by a one-word magnitude.
    if(function MATCHES "_(1003|1105)$")
        body(${function} ".size")
        string(REGEX MATCHALL "\tdivq\t" word_divides "${text}")
        list(LENGTH word_divides count)
        if(NOT count EQUAL 2)
            message(FATAL_ERROR "expected two word divides in ${function}\n${text}")
        endif()
    else()
        expect(x86-O2 ${function} ".size" "${x86_divide}" FALSE)
    endif()
endforeach()
expect(x86-O2 widened_quotient128 ".size" "${x86_divide}" FALSE)
expect(x86-O2 widened_quotient128 ".size" "\tmulq\t" TRUE)
expect(x86-O2 quotient_508 ".size" "\timulq\t" TRUE)
expect(x86-O2 quotient_508 ".size" "\tshrq\t[$]35," TRUE)
expect(x86-O2 quotient_609 ".size" "\timulq\t" TRUE)
expect(x86-O2 quotient_707 ".size" "\tmulq\t" TRUE)
expect(x86-O2 quotient_808 ".size" "\timulq\t" TRUE)

compile(x86-frame ${x86} -mabi=sysv_abi -O2 -fstack-usage)
compile(x86-frame-debug ${x86} -mabi=sysv_abi -O2 -fstack-usage -g)
file(READ "${OUTPUT}-x86-frame.su" frame)
file(READ "${OUTPUT}-x86-frame-debug.su" debug_frame)
if(NOT frame STREQUAL debug_frame)
    message(FATAL_ERROR "debug locations changed the x86-64 stack usage")
endif()

compile(x86-disabled ${x86} -O2 -fno-div-by-constant)
expect(x86-disabled quotient_508 ".size" "${x86_divide}" TRUE)
expect(x86-disabled quotient_502 ".size" "${x86_divide}" TRUE)

compile(x86-Os ${x86} -Os)
expect(x86-Os quotient_508 ".size" "${x86_divide}" TRUE)
expect(x86-Os quotient_502 ".size" "${x86_divide}" FALSE)
expect(x86-Os remainder_518 ".size" "${x86_divide}" FALSE)

compile(x86-O0-enabled ${x86} -O0 -fdiv-by-constant)
expect(x86-O0-enabled quotient_508 ".size" "${x86_divide}" FALSE)
