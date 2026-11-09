# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Scheduling after register allocation in SOURCE: under the n64 profile, an
# integer update runs between a fused floating compare and its branch, also
# past products that may trap, and a sign flip ends away from the compare
# that reads it; under -mfix4300, a load separates two floating multiplies.
# -fno-schedule-insns2 leaves the NOPs. A comparison's 0 or 1 takes no jump:
# a likely branch clears a 1 that separates it from the compare, and without
# branch-likely forms (R3000) the branch's slot sets the 1.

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
set(fix4300 "-mprofile=vr4300-o32 -mfix4300")
set(off "-fno-schedule-insns2")

compile_function(products "${n64}" count_products products)
compile_function(products-off "${n64} ${off}" count_products products_off)
if(products MATCHES "\tc\\.[a-z]+\\.s\t[^\n]*\n\tnop\n" OR
   NOT products_off MATCHES "\tc\\.[a-z]+\\.s\t[^\n]*\n\tnop\n")
    message(FATAL_ERROR
        "the compare of count_products did not run an integer update "
        "before its branch, or -fno-schedule-insns2 was ignored\n"
        "${products}\nwithout:\n${products_off}")
endif()

compile_function(near "${n64}" near_zero near)
compile_function(near-off "${n64} ${off}" near_zero near_off)
if(near MATCHES "\tmtc1\t[^\n]*\n\tnop\n" OR
   NOT near_off MATCHES "\tmtc1\t[^\n]*\n\tnop\n")
    message(FATAL_ERROR
        "a transfer of near_zero was next to its reader, or "
        "-fno-schedule-insns2 was ignored\n${near}\nwithout:\n${near_off}")
endif()

compile_function(cross "${fix4300}" cross_z cross)
compile_function(cross-off "${fix4300} ${off}" cross_z cross_off)
if(cross MATCHES "\tmul\\.s\t[^\n]*\n\tnop\n\tmul\\.s\t" OR
   NOT cross_off MATCHES "\tmul\\.s\t[^\n]*\n\tnop\n\tmul\\.s\t")
    message(FATAL_ERROR
        "the multiplies of cross_z were next to each other, or "
        "-fno-schedule-insns2 was ignored\n${cross}\nwithout:\n${cross_off}")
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
