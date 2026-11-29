# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# pic.s and pic64.s, SVR4 PIC (abicalls) and TLS code, give the relocations
# of pic-o32.txt and pic-n64.txt in objects flagged PIC and CPIC, with TLS
# symbols for their thread-local labels; GNU as, when installed, gives the
# same objects in each PIC mode and byte order. Address macros exercise
# local, external, and late global bindings plus base registers and addends.

cmake_minimum_required(VERSION 3.20)

foreach(required AS OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
if(ASSEMBLER_TEST_SKIP)
    return()
endif()

function(expected_lines file result)
    file(STRINGS "${file}" lines REGEX "^[^#]")
    set(${result} "${lines}" PARENT_SCOPE)
endfunction()

set(o32 "${CMAKE_CURRENT_LIST_DIR}/pic.s")
set(n64 "${CMAKE_CURRENT_LIST_DIR}/pic64.s")
foreach(abi o32 n64)
    if(abi STREQUAL "o32")
        set(options -target mips-unknown-elf)
        set(flags "Flags: +0x1007, noreorder, pic, cpic, o32")
        set(tls_symbol "00000004 +0 TLS +GLOBAL +DEFAULT +[0-9]+ tls_global")
    else()
        set(options -target mips64-unknown-elf -march=mips3)
        set(flags "Flags: +0x20000007, noreorder, pic, cpic, mips3")
        set(tls_symbol "0+ +0 TLS +LOCAL +DEFAULT +[0-9]+ tls_var")
    endif()
    set(object "${OUTPUT}.${abi}.o")
    run_checked("${abi} assembly" "${AS}" ${options} "${${abi}}" -o "${object}")
    relocation_lines("${object}" actual)
    expected_lines("${CMAKE_CURRENT_LIST_DIR}/pic-${abi}.txt" expected)
    expect_lines("${abi} relocations" "${actual}" "${expected}")
    execute_process(COMMAND "${LLVM_READELF}" -h -s --wide "${object}" OUTPUT_VARIABLE text)
    foreach(pattern "${flags}" "${tls_symbol}")
        if(NOT text MATCHES "${pattern}")
            message(FATAL_ERROR "${abi} object lacks '${pattern}'\n${text}")
        endif()
    endforeach()
endforeach()

compare_with_gnu("o32 PIC" "${o32}" "-target mips-unknown-elf" "-EB -32 -march=mips1")
compare_with_gnu("o32 PIC -mno-shared" "${o32}" "-target mips-unknown-elf -mno-shared"
                 "-EB -32 -march=mips1 -mno-shared")
compare_with_gnu("o32 PIC -call_nonpic" "${o32}" "-target mips-unknown-elf -call_nonpic"
                 "-EB -32 -march=mips1 -call_nonpic")
compare_with_gnu("o32 PIC little-endian VR4300" "${o32}"
                 "-target mipsel-unknown-elf -march=vr4300 -KPIC" "-EL -32 -march=vr4300 -KPIC")
compare_with_gnu("n64 PIC" "${n64}" "-target mips64-unknown-elf -march=mips3"
                 "-EB -64 -march=mips3")
compare_with_gnu("n64 PIC little-endian" "${n64}" "-target mips64el-unknown-elf -march=mips64"
                 "-EL -64 -march=mips64")

set(addresses "${CMAKE_CURRENT_LIST_DIR}/pic_addresses.s")
foreach(abi o32 n64)
    if(abi STREQUAL "o32")
        set(options -target mips-unknown-elf)
        set(gnu "-EB -32 -march=mips1")
    else()
        set(options -target mips64-unknown-elf -march=mips3)
        set(gnu "-EB -64 -march=mips3")
    endif()
    set(object "${OUTPUT}.addresses-${abi}.o")
    run_checked("${abi} PIC addresses" "${AS}" ${options} "${addresses}" -o "${object}")
    relocation_lines("${object}" actual)
    expected_lines("${CMAKE_CURRENT_LIST_DIR}/pic-addresses-${abi}.txt" expected)
    expect_lines("${abi} PIC address relocations" "${actual}" "${expected}")
    string(JOIN " " flags ${options})
    compare_with_gnu("${abi} PIC addresses" "${addresses}" "${flags}" "${gnu}")
endforeach()
compare_with_gnu("VR4300 PIC addresses" "${addresses}" "-target mipsel-unknown-elf -march=vr4300"
                 "-EL -32 -march=vr4300")
