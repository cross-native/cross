# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile_assembly flags suffix variable)
    separate_arguments(arguments NATIVE_COMMAND "${flags}")
    execute_process(
        COMMAND "${CC}" -S -O3 -fno-eval-calls ${arguments} ${ARGN}
                -target x86_64-unknown-linux-gnu "${SOURCE}"
                -o "${OUTPUT}.${suffix}.s"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE compile_stdout
        ERROR_VARIABLE compile_stderr
    )
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "${suffix} loop-unrolling compilation failed\n"
            "${compile_stdout}\n${compile_stderr}")
    endif()
    file(READ "${OUTPUT}.${suffix}.s" assembly)
    set(${variable} "${assembly}" PARENT_SCOPE)
    set(${variable}_machine "${compile_stderr}" PARENT_SCOPE)
endfunction()

function(extract_function assembly symbol variable)
    string(FIND "${assembly}" "${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "could not find assembly body for ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    if(length EQUAL -1)
        string(FIND "${tail}" ".seh_endproc" length)
    endif()
    if(length EQUAL -1)
        message(FATAL_ERROR "could not find assembly end for ${symbol}")
    endif()
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${variable} "${body}" PARENT_SCOPE)
endfunction()

compile_assembly("-fno-unroll-loops" scalar scalar_assembly)
compile_assembly("-funroll-loops" unrolled unrolled_assembly
                 --print-machine-after=select-binary-immediates)
compile_assembly("-funroll-loops -funroll-factor=2" pair pair_assembly
                 --print-machine-after=select-binary-immediates)
compile_assembly("-funroll-loops -fno-cprop-registers" no-cprop no_cprop_assembly)
compile_assembly("-funroll-loops -fno-peephole2" no-peephole no_peephole_assembly)
extract_function("${scalar_assembly}" unroll_power scalar_power)
extract_function("${unrolled_assembly}" unroll_power unrolled_power)
extract_function("${unrolled_assembly}" unroll_rotate unrolled_rotate)
extract_function("${unrolled_assembly}" unroll_sequence unrolled_sequence)
extract_function("${unrolled_assembly}" unroll_read unrolled_read)
extract_function("${pair_assembly}" unroll_add_read unrolled_add_read)
extract_function("${unrolled_assembly}" unroll_masked_read
                 unrolled_masked_read)
extract_function("${unrolled_assembly}" unroll_store unrolled_store)
if(scalar_power MATCHES "(add|sub)q[\t ]+[$]4" OR
   NOT unrolled_power MATCHES "(add|sub)q[\t ]+[$]4" OR
   NOT unrolled_power MATCHES "andq[\t ]+[$]-4" OR
   NOT unrolled_sequence MATCHES "andq[\t ]+[$]-4")
    message(FATAL_ERROR
        "four-way unrolling or rounded scalar-tail guard is missing\n"
        "${unrolled_power}\n${unrolled_sequence}")
endif()
if(NOT unrolled_rotate MATCHES "addq[\t ]+[$]4" OR
   NOT unrolled_rotate MATCHES "andl[\t ]+[$]28" OR
   NOT unrolled_rotate MATCHES "[\t ]rolq[\t ]")
    message(FATAL_ERROR
        "masked variable rotate did not use a shared four-way induction "
        "group\n${unrolled_rotate}")
endif()
string(REGEX MATCHALL "movq[\t ]+[^,\n]+,[\t ]*[^\n]*\\(%r9"
       unrolled_store_writes "${unrolled_store}")
list(LENGTH unrolled_store_writes unrolled_store_write_count)
if(NOT unrolled_store MATCHES "andq[\t ]+[$]-4" OR
   unrolled_store_write_count LESS 5)
    message(FATAL_ERROR
        "ordered pointer-store loop was not unrolled four ways\n"
        "${unrolled_store}")
endif()
if(NOT unrolled_read MATCHES "andq[\t ]+[$]-4" OR
   NOT unrolled_read MATCHES "\\([^\n]*,8\\)")
    message(FATAL_ERROR
        "four-way memory-reading unroll or indexed memory fold is missing\n"
        "${unrolled_read}")
endif()
# The pair of iterations adds the bias twice to an independent sum, then
# feeds one addition into the loop-carried accumulator on the backedge.
string(REGEX MATCH "\nfunction unroll_add_read\n[^#]*" recurrence
       "${pair_assembly_machine}")
set(value "%[0-9]+:i64")
string(REGEX MATCH "(${value}) = x86\\.add (${value}), (${value})\n"
       doubled_bias "${recurrence}")
set(bias "${CMAKE_MATCH_1}")
if(NOT doubled_bias OR NOT CMAKE_MATCH_2 STREQUAL CMAKE_MATCH_3)
    message(FATAL_ERROR "unrolled addition is missing the doubled bias\n${recurrence}")
endif()
string(REGEX MATCH "(${value}) = x86\\.add ${bias}, ${value}\n"
       grouped_add "${recurrence}")
set(group "${CMAKE_MATCH_1}")
string(REGEX MATCH "(${value}) = x86\\.add (${value}), ${group}\n"
       recurrence_add "${recurrence}")
set(update "${CMAKE_MATCH_1}")
set(accumulator "${CMAKE_MATCH_2}")
if(NOT unrolled_add_read MATCHES "andq[\t ]+[$]-2" OR
   NOT grouped_add OR NOT recurrence_add OR
   NOT recurrence MATCHES "${accumulator} = x86\\.phi [^\n]*${update}\n")
    message(FATAL_ERROR
        "unsigned add recurrence was not grouped before its backedge update\n"
        "${recurrence}")
endif()
if(NOT unrolled_masked_read MATCHES "andq[\t ]+[$]-4" OR
   NOT unrolled_masked_read MATCHES "[\t ]cmov[a-z]+[\t ]" OR
   NOT unrolled_masked_read MATCHES "[\t ]testb[\t ]+[$]1" OR
   NOT unrolled_masked_read MATCHES "movq[\t ]+8\\(" OR
   NOT unrolled_masked_read MATCHES "movq[\t ]+16\\(" OR
   NOT unrolled_masked_read MATCHES "movq[\t ]+24\\(" OR
   NOT unrolled_masked_read MATCHES "addq[\t ]+[$]4")
    message(FATAL_ERROR
        "masked-memory unrolling did not fold offsets, narrow its test, "
        "or coalesce the backedge induction\n${unrolled_masked_read}")
endif()
if(NOT unrolled_power MATCHES "leaq?[\t ]+" OR
   unrolled_power MATCHES "imulq[\t ]+[$]3" OR
   NOT no_peephole_assembly MATCHES "imulq[\t ]+[$]3")
    message(FATAL_ERROR
        "-fpeephole2 did not strength-reduce multiplication by three\n"
        "${unrolled_power}")
endif()
string(REGEX MATCHALL "[\t ]mov[qwlb][\t ]" cprop_moves
       "${unrolled_assembly}")
string(REGEX MATCHALL "[\t ]mov[qwlb][\t ]" no_cprop_moves
       "${no_cprop_assembly}")
list(LENGTH cprop_moves cprop_move_count)
list(LENGTH no_cprop_moves no_cprop_move_count)
if(NOT cprop_move_count LESS no_cprop_move_count)
    message(FATAL_ERROR
        "-fcprop-registers did not remove machine copies "
        "(${cprop_move_count} versus ${no_cprop_move_count})")
endif()
