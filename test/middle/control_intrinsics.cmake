# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE ERROR_SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

if(TEST_ARCH STREQUAL "mips")
    execute_process(
        COMMAND "${CC}" -S -target mips-unknown-elf "${SOURCE}"
                -o "${OUTPUT}-mips.s"
        RESULT_VARIABLE mips_status
        OUTPUT_VARIABLE mips_stdout
        ERROR_VARIABLE mips_stderr
    )
    if(NOT mips_status EQUAL 0)
        message(FATAL_ERROR "MIPS rejected the managed $::_nop\n${mips_stderr}")
    endif()
    file(READ "${OUTPUT}-mips.s" mips_assembly)
    if(NOT mips_assembly MATCHES
       "\ncontrol_machine_nop:\n[^\n]*\n[^\n]*\n\tnop\n\tjr\t[$]ra\n")
        message(FATAL_ERROR "MIPS did not keep the managed $::_nop\n${mips_assembly}")
    endif()
    return()
endif()

execute_process(
    COMMAND "${CC}" -S -O2 "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE assembly_status
    OUTPUT_VARIABLE assembly_stdout
    ERROR_VARIABLE assembly_stderr
)
if(NOT assembly_status EQUAL 0)
    message(FATAL_ERROR
        "native control-intrinsic compilation failed (${assembly_status})\n"
        "${assembly_stdout}\n${assembly_stderr}")
endif()

set(error_patterns
    "assume condition must be side-effect-free"
    "runtime local or parameter is not a translation-time value"
    "unreachable takes no arguments"
    "$::_nop takes no arguments")
# Source checks now precede target lowering. Test independent errors separately
# so a valid early rejection does not hide the target-owned instruction case.
foreach(case RANGE 0 3)
    execute_process(
        COMMAND "${CC}" -S "-DCONTROL_ERROR=${case}" "${ERROR_SOURCE}" -o "${OUTPUT}.errors-${case}.s"
        RESULT_VARIABLE error_status OUTPUT_VARIABLE error_stdout ERROR_VARIABLE error_stderr)
    if(NOT error_status EQUAL 1)
        message(FATAL_ERROR "control error ${case}: expected rejection\n${error_stdout}\n${error_stderr}")
    endif()
    list(GET error_patterns ${case} pattern)
    string(FIND "${error_stderr}" "${pattern}" error_position)
    if(error_position EQUAL -1)
        message(FATAL_ERROR
            "control-intrinsic diagnostic lacks '${pattern}'\n${error_stderr}")
    endif()
endforeach()

file(READ "${OUTPUT}.s" assembly)
string(REGEX MATCHALL "[\t ]ud2([\t\r\n ]|$)" traps "${assembly}")
list(LENGTH traps trap_count)
if(NOT trap_count EQUAL 2)
    message(FATAL_ERROR
        "trap and the otherwise empty unreachable function must each emit one ud2\n${assembly}")
endif()

if(GIMPLE_TEXT)
    execute_process(
        COMMAND "${CC}" -emit-gimple "${SOURCE}" -o "${OUTPUT}.gimple.c"
        RESULT_VARIABLE gimple_status
        OUTPUT_VARIABLE gimple_stdout
        ERROR_VARIABLE gimple_stderr
    )
    if(gimple_status EQUAL 0 OR NOT gimple_stderr MATCHES
       "GCC GIMPLE serialization cannot preserve managed \\$::_nop")
        message(FATAL_ERROR
            "GIMPLE accepted managed $::_nop\n${gimple_stdout}\n${gimple_stderr}")
    endif()
endif()
if(assembly MATCHES "call[a-z]*[\t ]+[^\n]*(expect|assume|trap|unreachable)")
    message(FATAL_ERROR
        "control intrinsic introduced a runtime call\n${assembly}")
endif()
if(NOT assembly MATCHES "[\t ]nop([\t\r\n ]|$)")
    message(FATAL_ERROR "managed $::_nop was not emitted\n${assembly}")
endif()

if(LLVM_TEXT)
    execute_process(
        COMMAND "${CC}" -emit-llvm -O2 "${SOURCE}" -o "${OUTPUT}.ll"
        RESULT_VARIABLE llvm_status
        OUTPUT_VARIABLE llvm_stdout
        ERROR_VARIABLE llvm_stderr
    )
    if(NOT llvm_status EQUAL 0)
        message(FATAL_ERROR
            "LLVM debug serialization failed (${llvm_status})\n"
            "${llvm_stdout}\n${llvm_stderr}")
    endif()
    file(READ "${OUTPUT}.ll" llvm)
    foreach(pattern
            "call i32 @llvm.expect.i32"
            "cross.assume (unevaluated)"
            "call void @llvm.trap()"
            "call void asm sideeffect \"nop\", \"\"()"
            "declare i32 @llvm.expect.i32(i32, i32)"
            "declare void @llvm.trap()")
        string(FIND "${llvm}" "${pattern}" pattern_position)
        if(pattern_position EQUAL -1)
            message(FATAL_ERROR
                "LLVM debug form lacks '${pattern}'\n${llvm}")
        endif()
    endforeach()
    execute_process(
        COMMAND llvm-as "${OUTPUT}.ll" -o "${OUTPUT}.bc"
        RESULT_VARIABLE verify_status
        OUTPUT_VARIABLE verify_stdout
        ERROR_VARIABLE verify_stderr
    )
    if(NOT verify_status EQUAL 0)
        message(FATAL_ERROR
            "LLVM rejected control-intrinsic debug IR (${verify_status})\n"
            "${verify_stdout}\n${verify_stderr}")
    endif()
endif()
