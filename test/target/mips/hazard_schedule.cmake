# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Scheduling after register allocation in SOURCE: under the n64 profile with
# the R4000, which interlocks neither FPU compares nor transfers, an integer
# update runs between a fused floating compare and its branch, also past
# products that may trap, and a sign flip ends away from the compare that
# reads it; under -mfix4300 tuned for the R4000, a load separates two
# floating multiplies. -fno-schedule-insns2 leaves the NOPs. The VR4300 of
# the n64 profile interlocks both, so no NOP follows a compare or a
# transfer, but its compare's condition reaches the branch a cycle late, so
# the update still runs between them. A comparison's 0 or 1 takes no jump:
# a likely branch clears a 1 that separates it from the compare, and
# without branch-likely forms (R3000) the branch's slot sets the 1.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
get_filename_component(output_directory "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${output_directory}")

# The text of function NAME in the assembly that FLAGS, a space-separated
# list, give.
function(compile_function label flags name result)
    separate_arguments(split UNIX_COMMAND "${flags}")
    execute_process(COMMAND "${CC}" ${split} -O2 -fno-eval-calls -S "${SOURCE}"
                            -o "${OUTPUT}.${label}.s"
                    RESULT_VARIABLE status ERROR_VARIABLE error)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label}: cc ${flags} failed\n${error}")
    endif()
    file(READ "${OUTPUT}.${label}.s" text)
    string(FIND "${text}" "\n${name}:\n" start)
    string(FIND "${text}" "\n.end ${name}\n" stop)
    if(start LESS 0 OR stop LESS start)
        message(FATAL_ERROR "${label}: no function ${name}")
    endif()
    math(EXPR length "${stop} - ${start}")
    string(SUBSTRING "${text}" ${start} ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

set(n64 "-mprofile=n64")
set(r4000 "-mprofile=n64 -march=r4000")
set(fix4300 "-mprofile=vr4300-o32 -mfix4300")
set(off "-fno-schedule-insns2")

# Keep a floating branch so this probe exercises compare-to-branch scheduling.
set(products_flags "-fno-if-conversion")
compile_function(products "${r4000} ${products_flags}" count_products products)
compile_function(products-off "${r4000} ${off} ${products_flags}" count_products products_off)
if(products MATCHES "\tc\\.[a-z]+\\.s\t[^\n]*\n\tnop\n" OR
   NOT products_off MATCHES "\tc\\.[a-z]+\\.s\t[^\n]*\n\tnop\n")
    message(FATAL_ERROR
        "the compare of count_products did not run an integer update "
        "before its branch, or -fno-schedule-insns2 was ignored\n"
        "${products}\nwithout:\n${products_off}")
endif()

# Where traps are handled, the negation passes through a general register.
compile_function(near "${r4000} -ffp-exception-behavior=maytrap" near_zero near)
compile_function(near-off "${r4000} -ffp-exception-behavior=maytrap ${off}" near_zero near_off)
if(near MATCHES "\tmtc1\t[^\n]*\n\tnop\n" OR
   NOT near_off MATCHES "\tmtc1\t[^\n]*\n\tnop\n")
    message(FATAL_ERROR
        "a transfer of near_zero was next to its reader, or "
        "-fno-schedule-insns2 was ignored\n${near}\nwithout:\n${near_off}")
endif()

foreach(function count_products near_zero)
    set(extra)
    if(function STREQUAL "count_products")
        set(extra "${products_flags}")
    endif()
    foreach(flags n64 off)
        if(flags STREQUAL "off")
            compile_function(${function}-vr4300-off "${n64} ${off} ${extra}" ${function} body)
        else()
            compile_function(${function}-vr4300 "${n64} ${extra}" ${function} body)
        endif()
        if(body MATCHES "\t(c\\.[a-z]+\\.[sd]|mtc1|mfc1)\t[^\n]*\n\tnop\n")
            message(FATAL_ERROR
                "a NOP followed an interlocked compare or transfer of "
                "${function} on the VR4300 (${flags})\n${body}")
        endif()
        if(function STREQUAL "count_products")
            set(adjacent "\tc\\.[a-z]+\\.s\t[^\n]*\n\tbc1")
            if((flags STREQUAL "n64" AND body MATCHES "${adjacent}") OR
               (flags STREQUAL "off" AND NOT body MATCHES "${adjacent}"))
                message(FATAL_ERROR
                    "the compare of count_products and its branch were "
                    "together with scheduling or apart without it on the "
                    "VR4300 (${flags})\n${body}")
            endif()
        endif()
    endforeach()
endforeach()

# Without -fstrict-aliasing the products' loads stay after the store of
# the other type. Tuned for the R4000, whose loads take three cycles, the
# scheduler before allocation loads all four operands first, so only
# scheduling after allocation separates the products. Tuned for the
# VR4300, whose loads take two, that order saves too little for a fourth
# floating register, and the second product's loads separate the two.
compile_function(cross "${fix4300} -mtune=r4000 -fno-strict-aliasing" cross_z cross)
compile_function(cross-off "${fix4300} -mtune=r4000 ${off} -fno-strict-aliasing"
                 cross_z cross_off)
compile_function(cross-vr4300 "${fix4300} -fno-strict-aliasing" cross_z cross_vr4300)
if(cross MATCHES "\tmul\\.s\t[^\n]*\n\tnop\n\tmul\\.s\t" OR
   NOT cross_off MATCHES "\tmul\\.s\t[^\n]*\n\tnop\n\tmul\\.s\t" OR
   cross_vr4300 MATCHES "\tmul\\.s\t[^\n]*\n\tnop\n\tmul\\.s\t")
    message(FATAL_ERROR
        "the multiplies of cross_z were next to each other, or "
        "-fno-schedule-insns2 was ignored\n${cross}\nwithout:\n${cross_off}\n"
        "VR4300:\n${cross_vr4300}")
endif()

compile_function(bits "${n64}" compare_bits bits)
if(bits MATCHES "\tb\t" OR bits MATCHES "\tc\\.[a-z]+\\.[sd]\t[^\n]*\n\tnop\n" OR
   NOT bits MATCHES "\tc\\.[a-z]+\\.[sd]\t[^\n]*\n\tli\t\\$[a-z0-9]+,1\n\tbc1[tf]l\t")
    message(FATAL_ERROR
        "a comparison's value in compare_bits jumped or waited for its "
        "compare under the n64 profile\n${bits}")
endif()
compile_function(bits-r3000 "-mprofile=r3000-o32" compare_bits bits_r3000)
if(bits_r3000 MATCHES "\tb\t" OR
   NOT bits_r3000 MATCHES "\tbc1[tf]\t[^\n]*\n\tli\t\\$[a-z0-9]+,1\n\tmove\t")
    message(FATAL_ERROR
        "a comparison's value in compare_bits jumped or did not set its 1 "
        "in the branch's slot on the R3000\n${bits_r3000}")
endif()

compile_function(arm "-mprofile=vr4300-o32" write_mode arm)
compile_function(arm-off "-mprofile=vr4300-o32 ${off}" write_mode arm_off)
set(filled "\tlw\t[^\n]*\n\taddu\t[^\n]*\n\tb(eq|ne)")
if(NOT arm MATCHES "${filled}" OR arm_off MATCHES "${filled}")
    message(FATAL_ERROR "integer arm did not fill the branch's load gap with scheduling\n${arm}")
endif()
