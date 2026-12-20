# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A loop that tests what an inlined helper returns, a logical expression
# widened to i32 or u8 or a bool it negates, branches on the helper's
# comparisons: on MIPS no 0/1 value is formed and masked, on x86-64 no
# SETcc and MOVZX, on AArch64 no CSET or byte test. Without -fthread-jumps
# the MIPS loop still forms the 0/1 value.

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

set(walks walk_i32 walk_u8 walk_bool walk_returns)
if(TEST_ARCH STREQUAL "mips")
    set(mips_mask "\tandi\t[$][a-z0-9]+,[$][a-z0-9]+,255\n")
    set(mips_one "\tli\t[$][a-z0-9]+,1\n")
    set(mips_branch "\tbc1[tf]l?\t")
    foreach(level O2 Os)
        compile(mips-${level} -${level} -mprofile=vr4300-o32)
        foreach(function ${walks})
            expect(mips-${level} ${function} "${mips_mask}" FALSE)
            expect(mips-${level} ${function} "${mips_one}" FALSE)
            expect(mips-${level} ${function} "${mips_branch}" TRUE)
        endforeach()
    endforeach()
    expect(mips-O2 walk_recorded "${mips_mask}" FALSE)
    expect(mips-O2 walk_recorded "\tsw\t" TRUE)
    expect(mips-O2 recorded_byte "${mips_mask}" TRUE)
    compile(mips-no-thread -O2 -fno-thread-jumps -mprofile=vr4300-o32)
    expect(mips-no-thread walk_i32 "${mips_one}" TRUE)
elseif(TEST_ARCH STREQUAL "x86_64")
    compile(x86 -O2 -target x86_64-unknown-linux-gnu)
elseif(TEST_ARCH STREQUAL "aarch64")
    compile(aarch64 -O2 -target aarch64-none-elf)
endif()
foreach(function ${walks})
    if(TEST_ARCH STREQUAL "x86_64")
        expect(x86 ${function} "\t(set[a-z]+|movz[bw][lq]?)\t" FALSE)
    elseif(TEST_ARCH STREQUAL "aarch64")
        expect(aarch64 ${function} "\t(cset|tst) w[0-9]+" FALSE)
    endif()
endforeach()
