# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A comparison of a quotient by a constant with a constant tests the
# dividend instead (no multiply or divide remains), a signed remainder by a
# power of two compared with a constant tests the dividend's low bits and
# sign, and a digit loop's test of its quotient against 100 compares the
# dividend with 1000, on x86-64, AArch64, and MIPS; -fno-tree-ccp keeps the
# division. A quotient that stays live keeps its tests against zero, which
# branches make at no cost, and under a size goal all of its tests, while a
# test that removes the division still folds.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile label)
    execute_process(COMMAND "${CC}" -S ${ARGN} "${SOURCE}" -o "${OUTPUT}/${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stdout}\n${stderr}")
    endif()
endfunction()

function(expect label function pattern present)
    file(READ "${OUTPUT}/${label}.s" assembly)
    string(FIND "${assembly}" "\n${function}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${label}: no function ${function}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(REGEX MATCH "\n${function}:.*\n(\\.size|\\.end) ${function}" text "${tail}")
    if(present AND NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${label}: ${function} lacks '${pattern}'\n${text}")
    elseif(NOT present AND text MATCHES "${pattern}")
        message(FATAL_ERROR "${label}: ${function} has '${pattern}'\n${text}")
    endif()
endfunction()

set(x86_flags -target x86_64-unknown-linux-gnu)
set(x86_divide "\t(i?mul|i?div)[lq]?\t")
set(x86_shift "\tshrl\t[$]31,")
set(x86_exit "\tcmpl\t[$]999, ")
set(x86_zero_exit "\tcmpl\t[$]9, ")
set(aarch64_flags -target aarch64-none-elf)
set(aarch64_divide "\t([us]mull|[us]mulh|mul|[us]div) ")
set(aarch64_shift "lsr #31")
set(aarch64_exit "\tcmp w[0-9]+, #999\n")
set(aarch64_zero_exit "\tcmp w[0-9]+, #9\n")
set(mips_flags -mprofile=vr4300-o32)
set(mips_divide "\t(multu?|divu?|mfhi|mflo)\t")
set(mips_shift "\tsrl\t[$][a-z0-9]+,[$][a-z0-9]+,31\n")
set(mips_exit "\tsltiu\t[$][a-z0-9]+,[$][a-z0-9]+,1000\n")
set(mips_zero_exit "\tsltiu\t[$][a-z0-9]+,[$][a-z0-9]+,10\n")
set(targets_x86_64 x86)
set(targets_aarch64 aarch64)
set(targets_mips mips)
foreach(target IN LISTS targets_${TEST_ARCH})
    compile(${target} -O2 -fno-peel-loops ${${target}_flags})
    compile(${target}-no-ccp -O2 -fno-peel-loops -fno-tree-ccp ${${target}_flags})
    # x / 10u32 == 0 and x / 10 == 0 (signed).
    foreach(function equal_103 equal_203)
        expect(${target} ${function} "${${target}_divide}" FALSE)
        expect(${target}-no-ccp ${function} "${${target}_divide}" TRUE)
    endforeach()
    # x % 2 == -1 (signed).
    expect(${target} remainder_303 "${${target}_shift}" FALSE)
    expect(${target}-no-ccp remainder_303 "${${target}_shift}" TRUE)
    expect(${target} pairs32 "${${target}_exit}" TRUE)
    expect(${target}-no-ccp pairs32 "${${target}_exit}" FALSE)
    expect(${target} digits32 "${${target}_zero_exit}" FALSE)
    compile(${target}-Oz -Oz ${${target}_flags})
    expect(${target}-Oz equal_103 "${${target}_divide}" FALSE)
    expect(${target}-Oz pairs32 "${${target}_exit}" FALSE)
endforeach()

if(NOT TEST_ARCH STREQUAL "x86_64")
    return()
endif()

compile(x86-og -Og ${x86_flags})
expect(x86-og compare_104 "\tset[a-z]+\t[^\n]+\n\tmovb\t" FALSE)

# With LEA selection disabled, successive subtracts that combine to 2^31
# must still assemble as a signed immediate.
execute_process(COMMAND "${CC}" -c -O2 -fno-eval-calls -fno-peephole2
    ${x86_flags} "${SOURCE}" -o "${OUTPUT}/x86-no-peephole.o"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "x86 subtract boundary failed to assemble\n${stdout}\n${stderr}")
endif()
