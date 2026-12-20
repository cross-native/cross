# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE PARSER_ERRORS LOWERING_ERRORS STACK_SOURCE HOME_ERROR
                 REUSE_HOME_SOURCE CUSTOM_RESULT_ERROR CUSTOM_RESULT_SOURCE
                 CUSTOM_MODEL CLOBBER_ERROR OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

function(compile_tail kind target)
    execute_process(
        COMMAND "${CC}" -S -O0 -fno-optimize-sibling-calls
                -fno-eval-calls -target "${target}" ${ARGN} "${SOURCE}"
                -o "${OUTPUT}-${kind}.s"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr
    )
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "musttail compilation failed for ${target}\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}-${kind}.s" assembly)
    if(kind MATCHES "^x86")
        if(NOT assembly MATCHES "jmp[q]?[	 ]+[^\r\n]*musttail_callee" OR
           NOT assembly MATCHES "jmp[q]?[	 ]+[^\r\n]*musttail_void_callee" OR
           assembly MATCHES "call[q]?[	 ]+[^\r\n]*musttail_callee" OR
           assembly MATCHES "call[q]?[	 ]+[^\r\n]*musttail_void_callee")
            message(FATAL_ERROR
                "${target} did not preserve mandatory x86 tail transfers\n${assembly}")
        endif()
    else()
        if(NOT assembly MATCHES "[	 ]j[	 ]+musttail_callee" OR
           NOT assembly MATCHES "[	 ]j[	 ]+musttail_void_callee" OR
           assembly MATCHES "[	 ]jal[	 ]+musttail_callee" OR
           assembly MATCHES "[	 ]jal[	 ]+musttail_void_callee")
            message(FATAL_ERROR
                "${target} did not preserve mandatory MIPS tail transfers\n${assembly}")
        endif()
    endif()
    execute_process(
        COMMAND "${CC}" -c -O0 -fno-optimize-sibling-calls
                -fno-eval-calls -target "${target}" ${ARGN} "${SOURCE}"
                -o "${OUTPUT}-${kind}.o"
        RESULT_VARIABLE object_status
        OUTPUT_VARIABLE object_stdout
        ERROR_VARIABLE object_stderr
    )
    if(NOT object_status EQUAL 0)
        message(FATAL_ERROR
            "musttail object assembly failed for ${target} ${ARGN}\n"
            "${object_stdout}\n${object_stderr}")
    endif()
endfunction()

if(TEST_ARCH STREQUAL "x86_64")
    compile_tail(x86-elf x86_64-unknown-linux-gnu)
    compile_tail(x86-coff x86_64-w64-windows-gnu)
    execute_process(
        COMMAND "${CC}" -emit-llvm -O0 -fno-optimize-sibling-calls
                -fno-eval-calls -target x86_64-unknown-linux-gnu "${SOURCE}"
                -o "${OUTPUT}.ll"
        RESULT_VARIABLE llvm_status
        OUTPUT_VARIABLE llvm_stdout
        ERROR_VARIABLE llvm_stderr
    )
    if(NOT llvm_status EQUAL 0)
        message(FATAL_ERROR
            "musttail LLVM serialization failed\n${llvm_stdout}\n${llvm_stderr}")
    endif()
elseif(TEST_ARCH STREQUAL "mips")
    compile_tail(mips-be mips-unknown-elf)
    compile_tail(mips-le mipsel-unknown-elf)
    compile_tail(vr4300-be mips-unknown-elf -mabi=o32 -march=vr4300)
    compile_tail(vr4300-le mipsel-unknown-elf -mabi=o32 -march=vr4300)
    compile_tail(allegrex mipsallegrexel-sony-psp-elf)
    compile_tail(mips64-be mips64-unknown-elf)
    compile_tail(mips64-le mips64el-unknown-elf)
    execute_process(
        COMMAND "${CC}" -S -O0 -fno-optimize-sibling-calls
                -target mips-unknown-elf "${CLOBBER_ERROR}"
                -o "${OUTPUT}-clobber-error.s"
        RESULT_VARIABLE clobber_status
        OUTPUT_VARIABLE clobber_stdout
        ERROR_VARIABLE clobber_stderr
    )
    if(clobber_status EQUAL 0 OR NOT clobber_stderr MATCHES
       "MIPS cannot satisfy musttail: the callee clobber contract exceeds the caller contract")
        message(FATAL_ERROR
            "MIPS musttail accepted a callee clobber outside the caller contract\n"
            "${clobber_stdout}\n${clobber_stderr}")
    endif()
endif()
if(NOT TEST_ARCH STREQUAL "x86_64")
    return()
endif()

file(READ "${OUTPUT}.ll" llvm)
foreach(callee musttail_callee musttail_void_callee)
    if(NOT llvm MATCHES "musttail call [^\r\n]*${callee}")
        message(FATAL_ERROR "LLVM output lacks musttail call to ${callee}\n${llvm}")
    endif()
endforeach()
find_program(LLVM_AS NAMES llvm-as)
if(LLVM_AS)
    execute_process(
        COMMAND "${LLVM_AS}" "${OUTPUT}.ll" -o "${OUTPUT}.bc"
        RESULT_VARIABLE verify_status
        OUTPUT_VARIABLE verify_stdout
        ERROR_VARIABLE verify_stderr
    )
    if(NOT verify_status EQUAL 0)
        message(FATAL_ERROR
            "LLVM rejected musttail debug IR\n${verify_stdout}\n${verify_stderr}")
    endif()
else()
    message(STATUS "skipping optional musttail LLVM verification: llvm-as unavailable")
endif()

execute_process(
    COMMAND "${CC}" -emit-gimple -O0 -fno-eval-calls "${SOURCE}"
            -o "${OUTPUT}.gimple.c"
    RESULT_VARIABLE gimple_status
    OUTPUT_VARIABLE gimple_stdout
    ERROR_VARIABLE gimple_stderr
)
if(gimple_status EQUAL 0 OR NOT gimple_stderr MATCHES
   "GCC GIMPLE serialization cannot guarantee a Cross musttail transfer")
    message(FATAL_ERROR
        "GIMPLE musttail boundary was not diagnosed\n${gimple_stdout}\n${gimple_stderr}")
endif()

execute_process(
    COMMAND "${CC}" -S "${PARSER_ERRORS}" -o "${OUTPUT}-parser-errors.s"
    RESULT_VARIABLE parser_status
    OUTPUT_VARIABLE parser_stdout
    ERROR_VARIABLE parser_stderr
)
if(parser_status EQUAL 0)
    message(FATAL_ERROR "invalid musttail syntax unexpectedly compiled")
endif()
foreach(pattern
        "musttail does not take arguments"
        "attribute 'musttail' is not valid on this statement"
        "a return statement has at most one musttail attribute")
    string(FIND "${parser_stderr}" "${pattern}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR
            "musttail parser diagnostics lack '${pattern}'\n${parser_stderr}")
    endif()
endforeach()

# Source-type checks can diagnose an invalid return before target lowering.
# Isolate the cases so an early failure cannot hide any later tail constraint.
foreach(case NONCALL EMPTY OUTPUT OUTPUT_TWICE OUTPUT_MANUAL CONVERSION)
    if(case STREQUAL "NONCALL" OR case STREQUAL "EMPTY")
        set(pattern "musttail requires returning a call expression directly")
    elseif(case STREQUAL "OUTPUT" OR case STREQUAL "OUTPUT_TWICE")
        set(pattern "musttail requires each output argument to be a distinct caller output parameter of the same type")
    elseif(case STREQUAL "OUTPUT_MANUAL")
        set(pattern "caller and callee parameter output channels are incompatible")
    else()
        set(pattern "musttail requires the returned value to be the direct result of the call")
    endif()
    execute_process(
        COMMAND "${CC}" -S "-DBAD_${case}" "${LOWERING_ERRORS}"
                -o "${OUTPUT}-lowering-errors-${case}.s"
        RESULT_VARIABLE lowering_status
        OUTPUT_VARIABLE lowering_stdout
        ERROR_VARIABLE lowering_stderr
    )
    if(lowering_status EQUAL 0)
        message(FATAL_ERROR "invalid musttail return ${case} unexpectedly compiled")
    endif()
    string(FIND "${lowering_stderr}" "${pattern}" position)
    if(position EQUAL -1 OR NOT lowering_stderr MATCHES "musttail_lowering_errors.x:[0-9]+:[0-9]+: error:")
        message(FATAL_ERROR
            "musttail lowering diagnostics lack '${pattern}'\n${lowering_stderr}")
    endif()
endforeach()

execute_process(
    COMMAND "${CC}" -S -O0 -fno-optimize-sibling-calls
            -target x86_64-unknown-linux-gnu "${STACK_SOURCE}"
            -o "${OUTPUT}-stack.s"
    RESULT_VARIABLE stack_status
    OUTPUT_VARIABLE stack_stdout
    ERROR_VARIABLE stack_stderr
)
if(NOT stack_status EQUAL 0)
    message(FATAL_ERROR "x86 stack musttail failed\n${stack_stdout}\n${stack_stderr}")
endif()
file(READ "${OUTPUT}-stack.s" stack_assembly)
if(NOT stack_assembly MATCHES "[\t ]jmp[\t ]+musttail_stack_callee")
    message(FATAL_ERROR "x86 stack musttail did not select a sibling jump")
endif()

execute_process(
    COMMAND "${CC}" -S -O0 -fno-optimize-sibling-calls
            -target x86_64-unknown-linux-gnu "${HOME_ERROR}"
            -o "${OUTPUT}-home-error.s"
    RESULT_VARIABLE home_status
    OUTPUT_VARIABLE home_stdout
    ERROR_VARIABLE home_stderr
)
if(home_status EQUAL 0 OR NOT home_stderr MATCHES
   "x86-64 cannot satisfy musttail: the callee requires more incoming stack space than the caller provides")
    message(FATAL_ERROR
        "x86 cross-ABI home-space boundary was not diagnosed\n${home_stdout}\n${home_stderr}")
endif()

execute_process(
    COMMAND "${CC}" -S -O0 -fno-optimize-sibling-calls
            -target x86_64-unknown-linux-gnu "${REUSE_HOME_SOURCE}"
            -o "${OUTPUT}-reuse-home.s"
    RESULT_VARIABLE reuse_home_status
    OUTPUT_VARIABLE reuse_home_stdout
    ERROR_VARIABLE reuse_home_stderr
)
if(NOT reuse_home_status EQUAL 0)
    message(FATAL_ERROR
        "x86 tail transfer with reusable incoming home space failed\n"
        "${reuse_home_stdout}\n${reuse_home_stderr}")
endif()
file(READ "${OUTPUT}-reuse-home.s" reuse_home_assembly)
if(NOT reuse_home_assembly MATCHES
       "jmp[\t ]+[^\r\n]*musttail_reuse_home_callee" OR
   reuse_home_assembly MATCHES
       "call[\t ]+[^\r\n]*musttail_reuse_home_callee")
    message(FATAL_ERROR
        "x86 did not reuse caller incoming space for a cross-ABI tail jump\n"
        "${reuse_home_assembly}")
endif()

execute_process(
    COMMAND "${CC}" -S -O0 -fno-optimize-sibling-calls
            "--model=${CUSTOM_MODEL}" -target x86_64-unknown-linux-gnu
            "${CUSTOM_RESULT_ERROR}" -o "${OUTPUT}-custom-result-error.s"
    RESULT_VARIABLE custom_result_status
    OUTPUT_VARIABLE custom_result_stdout
    ERROR_VARIABLE custom_result_stderr
)
if(custom_result_status EQUAL 0 OR NOT custom_result_stderr MATCHES
   "x86-64 cannot satisfy musttail: caller and callee result registers are incompatible")
    message(FATAL_ERROR
        "model-defined result-register boundary was not diagnosed\n"
        "${custom_result_stdout}\n${custom_result_stderr}")
endif()

execute_process(
    COMMAND "${CC}" -S -O0 -fno-optimize-sibling-calls
            "--model=${CUSTOM_MODEL}" -target x86_64-unknown-linux-gnu
            "${CUSTOM_RESULT_SOURCE}" -o "${OUTPUT}-custom-result.s"
    RESULT_VARIABLE custom_tail_status
    OUTPUT_VARIABLE custom_tail_stdout
    ERROR_VARIABLE custom_tail_stderr
)
if(NOT custom_tail_status EQUAL 0)
    message(FATAL_ERROR
        "model-defined result-register tail call failed to compile\n"
        "${custom_tail_stdout}\n${custom_tail_stderr}")
endif()
file(READ "${OUTPUT}-custom-result.s" custom_tail_assembly)
if(NOT custom_tail_assembly MATCHES "jmp[\t ]+[^\r\n]*musttail_odd_callee" OR
   custom_tail_assembly MATCHES "call[\t ]+[^\r\n]*musttail_odd_callee")
    message(FATAL_ERROR
        "model-defined result-register tail call was not a jump\n"
        "${custom_tail_assembly}")
endif()
