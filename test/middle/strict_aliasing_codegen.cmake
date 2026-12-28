# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Which loads of test/middle/strict_aliasing.x read memory again after a
# store. -fstrict-aliasing, which the -O2, -O3, -Os, and -Oz presets turn on,
# lets `incompatible`, `follow`, and `emit` read each location once and MIPS
# start the load of `scheduled` before the store; -fno-strict-aliasing and a
# profile that sets f.strict-aliasing off keep every load, and the command
# line overrides the profile. The other functions keep their loads in every
# mode, and `local_copy` reads its local copy's members from the copied values.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE MODEL OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

if(TEST_ARCH STREQUAL "x86_64")
    foreach(setting O0:off O1:off O2:on O3:on Os:on Oz:on)
        string(REPLACE ":" ";" fields "${setting}")
        list(GET fields 0 level)
        list(GET fields 1 expected)
        execute_process(COMMAND "${CC}" -${level} --print-options
            RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
        if(NOT status EQUAL 0 OR NOT stdout MATCHES "f[.]strict-aliasing  [^\n]* value: ${expected}  ")
            message(FATAL_ERROR "-${level} does not preset f.strict-aliasing ${expected}\n${stdout}\n${stderr}")
        endif()
    endforeach()
endif()

set(x86_flags -target x86_64-unknown-linux-gnu)
set(mips_flags -target mips-unknown-elf -march=vr4300 -mabi=o32)
set(aarch64_flags -target aarch64-unknown-linux-gnu)
# A load: a memory source operand other than a constant's, or a MIPS or
# AArch64 load instruction with a base register. Square brackets read as
# parentheses, which CMake lists do not group by.
set(x86_load "\t[a-z]+\t-?[0-9]*[(]%r[0-9a-hj-z][0-9a-z]*[)], ")
set(mips_load "\tl[a-z0-9]*\t[^\n]*[(][$][a-z0-9]+[)]")
set(aarch64_load "\tld[a-z0-9]*[ \t][^\n]*[(]")
set(moved incompatible follow emit)
set(kept byte_store byte_load loose record_store record_load sign union_load punned local_copy)
set(profile "--model=${MODEL}" -mprofile=unaliased-types-off)

# count_loads(label function variable): the loads in `function`.
function(count_loads label function variable)
    file(READ "${OUTPUT}/${label}.s" assembly)
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.size ${function}," end)
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "${label}: no function ${function}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    string(REPLACE "[" "(" text "${text}")
    string(REGEX MATCHALL "${load}" matches "${text}")
    list(LENGTH matches count)
    set(${variable} ${count} PARENT_SCOPE)
    set(text "${text}" PARENT_SCOPE)
endfunction()

set(architectures_x86_64 x86)
set(architectures_mips mips)
set(architectures_aarch64 aarch64)
foreach(architecture IN LISTS architectures_${TEST_ARCH})
    set(load "${${architecture}_load}")
    # Each mode strict, and with the same options otherwise but loose.
    foreach(mode O2 O3 Os Oz profile)
        foreach(variant strict loose)
            if(mode STREQUAL "profile")
                set(flags -O2 ${profile})
                if(variant STREQUAL "strict")
                    list(APPEND flags -fstrict-aliasing)
                endif()
            else()
                set(flags -${mode})
                if(variant STREQUAL "loose")
                    list(APPEND flags -fno-strict-aliasing)
                endif()
            endif()
            # Count every load between this function's own labels.
            execute_process(COMMAND "${CC}" -S -fno-eval-calls -fno-merge-function-tails
                                    ${${architecture}_flags} ${flags}
                                    "${SOURCE}" -o "${OUTPUT}/${architecture}-${mode}-${variant}.s"
                RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
            if(NOT status EQUAL 0)
                message(FATAL_ERROR "${architecture}-${mode}-${variant} failed to compile\n${stdout}\n${stderr}")
            endif()
        endforeach()
        foreach(function ${moved} ${kept})
            count_loads(${architecture}-${mode}-loose ${function} baseline)
            count_loads(${architecture}-${mode}-strict ${function} count)
            list(FIND moved ${function} found)
            if(baseline LESS 1)
                message(FATAL_ERROR "${architecture}-${mode}: ${function} loads nothing\n${text}")
            elseif(NOT found EQUAL -1 AND NOT count LESS baseline)
                message(FATAL_ERROR "${architecture}-${mode}: ${function} keeps ${count} loads\n${text}")
            elseif(found EQUAL -1 AND NOT count EQUAL baseline)
                message(FATAL_ERROR "${architecture}-${mode}: ${function} has ${count} loads, not ${baseline}\n${text}")
            endif()
        endforeach()
    endforeach()
endforeach()

if(TEST_ARCH STREQUAL "mips")
    # The VR4300 load of `scheduled` starts before the store of the other type.
    foreach(variant strict loose)
        file(READ "${OUTPUT}/mips-O2-${variant}.s" assembly)
        string(FIND "${assembly}" "\nscheduled:\n" start)
        string(SUBSTRING "${assembly}" ${start} -1 text)
        string(FIND "${text}" "\tlw\t" load)
        string(REGEX MATCH "\t(sw|swc1)\t" store_instruction "${text}")
        string(FIND "${text}" "${store_instruction}" store)
        if(load EQUAL -1 OR store EQUAL -1 OR
           (variant STREQUAL "strict" AND NOT load LESS store) OR
           (variant STREQUAL "loose" AND NOT store LESS load))
            message(FATAL_ERROR "mips-O2-${variant}: scheduled orders its load and store wrongly\n${text}")
        endif()
    endforeach()
endif()
