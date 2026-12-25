# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
execute_process(
    COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 -fno-eval-calls
            --print-machine-after=allocation "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE dump)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "floating spill compilation failed\n${stdout}\n${dump}")
endif()
file(WRITE "${OUTPUT}.dump" "${dump}")
file(READ "${OUTPUT}.s" assembly)
foreach(path arithmetic convert reinterpret memory copies calls zero)
    string(REGEX MATCH "function spill_${path}\n[^#]*" body "${dump}")
    if(NOT body MATCHES "floating\n")
        message(FATAL_ERROR "spill_${path} has no floating spill")
    endif()
    foreach(scratch t0 t1 t2 t3)
        if(NOT body MATCHES "integer -> [$]${scratch}\n")
            message(FATAL_ERROR "floating spills prevent ${scratch} coloring in spill_${path}")
        endif()
    endforeach()
    string(REGEX MATCH "\nspill_${path}:[^;]*[.]end spill_${path}" code "${assembly}")
    # An explicit reload can use an allocated volatile pair. Callee-saved
    # register restores in the epilogue do not satisfy the spill check.
    # A dynamically aligned outgoing area leaves local spills based at fp.
    if(NOT code MATCHES "\n\tldc1\t[$]f([02468]|1[02468]),[0-9]+[(][$][fs]p[)]" OR
       NOT code MATCHES "[$]t[0-3],")
        message(FATAL_ERROR "spill_${path} lacks floating reloads alongside scratch colors")
    endif()
endforeach()

# Zero constants declare no GPR scratch. Force even their short-lived values
# through homes and check their emission alongside allocated t0-t3 values.
get_filename_component(source_dir "${SOURCE}" DIRECTORY)
execute_process(
    COMMAND "${CC}" -S -O2 "--model=${source_dir}/floating_spill_scratch.xm"
            -mprofile=floating-spill -fno-eval-calls -fthread-jumps-limit=0
            --print-machine-after=allocation "${SOURCE}" -o "${OUTPUT}.forced.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE dump)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "forced floating spill compilation failed\n${stdout}\n${dump}")
endif()
file(WRITE "${OUTPUT}.forced.dump" "${dump}")
string(REGEX MATCH "function spill_zero\n[^#]*" body "${dump}")
string(REGEX MATCH "(%[0-9]+:i64[(][$]f[0-9]+[)]) = mips[.]fconstant 0:u64[^\n]*\n  mips[.]fstore slot[0-9]+:i64, " zero "${body}")
string(FIND "${body}" "${zero}${CMAKE_MATCH_1} store" store)
if(NOT zero OR store LESS 0)
    message(FATAL_ERROR "spill_zero has no allocated zero followed by its spill store")
endif()
foreach(scratch t0 t1 t2 t3)
    if(NOT body MATCHES "integer -> [$]${scratch}\n")
        message(FATAL_ERROR "forced zero spills prevent ${scratch} coloring")
    endif()
endforeach()
file(READ "${OUTPUT}.forced.s" assembly)
string(REGEX MATCH "\nspill_zero:[^;]*[.]end spill_zero" code "${assembly}")
if(NOT code MATCHES "\n\td?mtc1\t[$]zero,[$]f0\n" OR
   NOT code MATCHES "\n\tsdc1\t[$]f0,[0-9]+[(][$]sp[)]")
    message(FATAL_ERROR "a spilled zero constant does not use the floating scratch")
endif()
