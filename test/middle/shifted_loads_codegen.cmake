# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The truncated, shifted loads of test/middle/shifted_loads.x become narrow
# loads with no shift, in both MIPS byte orders, on x86-64, and on AArch64,
# while `middle` and `reused` keep their shifts.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(body label function variable)
    file(READ "${OUTPUT}-${label}.s" assembly)
    string(FIND "${assembly}" "\n${function}:\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${label}: no function ${function}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(REGEX MATCH "\n(\\.end|\\.size) ${function}" end "${tail}")
    string(FIND "${tail}" "${end}" length)
    string(SUBSTRING "${tail}" 0 ${length} text)
    set(${variable} "${text}" PARENT_SCOPE)
endfunction()

set(mips_be_flags -mprofile=vr4300-o32)
set(mips_le_flags -target mipsel-unknown-elf -march=mips32r2 -mabi=o32)
set(x86_flags -target x86_64-unknown-linux-gnu)
set(aarch64_flags -target aarch64-none-elf)
set(mips_shift "\t(sra|srl)\t")
set(x86_shift "\t(sar|shr)[bwlq]?\t")
set(aarch64_shift "(\t(asr|lsr|sbfx|ubfx) |, (asr|lsr) #[0-9])")
set(targets_mips mips_be mips_le)
set(targets_x86_64 x86)
set(targets_aarch64 aarch64)
foreach(target IN LISTS targets_${TEST_ARCH})
    execute_process(COMMAND "${CC}" -S -O2 ${${target}_flags} "${SOURCE}"
                            -o "${OUTPUT}-${target}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${target} failed to compile\n${stdout}\n${stderr}")
    endif()
    string(REGEX REPLACE "_(be|le)$" "" family "${target}")
    foreach(function high_halves second_bytes)
        body(${target} ${function} text)
        if(text MATCHES "${${family}_shift}")
            message(FATAL_ERROR "${target}: ${function} still shifts a load\n${text}")
        endif()
    endforeach()
    foreach(function middle reused)
        body(${target} ${function} text)
        if(NOT text MATCHES "${${family}_shift}")
            message(FATAL_ERROR "${target}: ${function} lost its shift\n${text}")
        endif()
    endforeach()
endforeach()
