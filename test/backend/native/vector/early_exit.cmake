# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

function(compile_assembly output)
    execute_process(
        COMMAND "${CC}" -S -funwind-tables ${ARGN} "${SOURCE}" -o "${output}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr
    )
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "early-exit compilation failed (${status})\n${stdout}\n${stderr}")
    endif()
endfunction()

function(extract_function source_assembly symbol variable)
    string(FIND "${source_assembly}" "${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "could not find assembly body for ${symbol}")
    endif()
    string(SUBSTRING "${source_assembly}" ${start} -1 tail)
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

compile_assembly("${OUTPUT}" -O3 -march=x86-64-v3)
file(READ "${OUTPUT}" optimized)
extract_function("${optimized}" early_exit_less less_body)
# The first nonempty comparison mask gives the stopping byte.
# An unsigned comparison uses the sign bias on AVX2.
foreach(opcode vpxor vpcmpgtq vpmovmskb tzcntl)
    if(NOT less_body MATCHES "[\t ]${opcode}[\t ]")
        message(FATAL_ERROR
            "early-exit loop did not select ${opcode}\n${less_body}")
    endif()
endforeach()
if(less_body MATCHES
   "vmovdqu[	 ]+[^\n]*%rsp|vmovdqu[	 ]+%ymm[0-9]+,[	 ]+[^\n]*%rsp")
    message(FATAL_ERROR
        "early-exit vector comparison retained a stack spill\n${less_body}")
endif()

extract_function("${optimized}" early_exit_not_equal not_equal_body)
extract_function("${optimized}" early_exit_reversed reversed_body)
extract_function("${optimized}" early_exit_signed signed_body)
foreach(body not_equal_body reversed_body signed_body)
    if(NOT ${body} MATCHES "[	 ]v?pmovmskb[	 ]")
        message(FATAL_ERROR
            "${body} did not use vector early-exit lowering\n${${body}}")
    endif()
endforeach()
# The bound never takes a chunk past the array of nine elements.
if(NOT less_body MATCHES "cmpq[\t ]+\\$9,[^\n]*\n[\t ]+cmovb")
    message(FATAL_ERROR
        "early-exit loop does not limit its chunks to the array\n${less_body}")
endif()
extract_function("${optimized}" early_exit_volatile scalar_body)
if(scalar_body MATCHES "[\t ]v?pmovmskb[\t ]|%ymm")
    message(FATAL_ERROR "volatile search was vectorized\n${scalar_body}")
endif()
extract_function("${optimized}" early_exit_pointer pointer_body)
if(NOT pointer_body MATCHES "[\t ]v?pmovmskb[\t ]")
    message(FATAL_ERROR "missing guarded pointer search\n${pointer_body}")
endif()
extract_function("${optimized}" early_exit_local local_body)
if(NOT local_body MATCHES "[	 ]v?pmovmskb[	 ]")
    message(FATAL_ERROR
        "a search of a local array was not vectorized\n${local_body}")
endif()

compile_assembly("${OUTPUT}.disabled.s" -O3 -march=x86-64-v3
                 -fno-tree-early-exit-vectorize)
file(READ "${OUTPUT}.disabled.s" disabled)
extract_function("${disabled}" early_exit_less disabled_less)
if(disabled_less MATCHES "[	 ]v?pmovmskb[	 ]")
    message(FATAL_ERROR
        "-fno-tree-early-exit-vectorize did not disable packed tests\n"
        "${disabled_less}")
endif()

compile_assembly("${OUTPUT}.independent.s" -O3 -march=x86-64-v3
                 -fno-tree-loop-vectorize)
file(READ "${OUTPUT}.independent.s" independent)
extract_function("${independent}" early_exit_less independent_less)
if(NOT independent_less MATCHES "[\t ]v?pmovmskb[\t ]")
    message(FATAL_ERROR
        "ordinary and early-exit loop plans are not independently selectable\n"
        "${independent_less}")
endif()

execute_process(
    COMMAND "${CC}" -c -O3 -funwind-tables -march=x86-64-v3
            "${SOURCE}" -o "${OUTPUT}.o"
    RESULT_VARIABLE object_status
    OUTPUT_VARIABLE object_stdout
    ERROR_VARIABLE object_stderr
)
if(NOT object_status EQUAL 0)
    message(FATAL_ERROR
        "early-exit object emission failed (${object_status})\n"
        "${object_stdout}\n${object_stderr}")
endif()

# The scalar entry reaches a return without setting up the loop frame.
# The count check still precedes a potentially invalid pointer read.
compile_assembly("${OUTPUT}.entry.s" -O3 -mabi=sysv_abi -march=x86-64-v3
                 -fno-unwind-tables -fno-asynchronous-unwind-tables)
file(READ "${OUTPUT}.entry.s" entry)
foreach(name early_exit_pair early_exit_dynamic)
    extract_function("${entry}" "${name}" body)
    string(FIND "${body}" "retq" ret)
    if(ret LESS 0 OR NOT body MATCHES "vpmovmskb")
        message(FATAL_ERROR "${name} lacks either a packed loop or a return")
    endif()
    string(SUBSTRING "${body}" 0 ${ret} first)
    if(first MATCHES "pushq|vpmovmskb" OR NOT first MATCHES "cmpb")
        message(FATAL_ERROR "${name} sets up the loop before testing the first byte")
    endif()
endforeach()
