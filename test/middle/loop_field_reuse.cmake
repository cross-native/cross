# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
if("${TARGET}" MATCHES "^mips")
    set(arch_flags -march=vr4300 -mabi=o32)
endif()

function(compile mode)
    execute_process(
        COMMAND "${CC}" -target "${TARGET}" -${LEVEL} ${arch_flags} ${ARGN}
                -fno-unroll-loops -fno-peel-loops -fno-tree-loop-vectorize
                -fno-tree-slp-vectorize -S -emit-llvm "${SOURCE}"
                -o "${OUTPUT}/${mode}.ll"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${mode}: ${errors}")
    endif()
    file(READ "${OUTPUT}/${mode}.ll" ir)
    set(${mode} "${ir}" PARENT_SCOPE)
endfunction()

function(check_load mode name hoisted)
    string(FIND "${${mode}}" " @\"${name}\"(" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${mode}: missing ${name}")
    endif()
    string(SUBSTRING "${${mode}}" ${start} -1 rest)
    string(FIND "${rest}" "\n}" end)
    string(SUBSTRING "${rest}" 0 ${end} body)
    string(FIND "${body}" "entry:" entry_start)
    string(FIND "${body}" "\nmir.bb" entry_end)
    if(entry_start EQUAL -1 OR entry_end LESS entry_start)
        message(FATAL_ERROR "${mode} ${name}: missing entry or loop\n${body}")
    endif()
    string(SUBSTRING "${body}" 0 ${entry_end} entry)
    set(load "load (volatile |atomic )?i32")
    if(NOT body MATCHES "${load}" OR
       (hoisted AND NOT entry MATCHES "${load}") OR
       (NOT hoisted AND entry MATCHES "${load}"))
        message(FATAL_ERROR "${mode} ${name}: expected entry load=${hoisted}\n${body}")
    endif()
    if(name STREQUAL "exact_store")
        string(REGEX MATCHALL "store i32" stores "${body}")
        list(LENGTH stores count)
        if(NOT count EQUAL 1 OR entry MATCHES "store i32")
            message(FATAL_ERROR "${mode} ${name}: store must stay in the loop\n${body}")
        endif()
    endif()
endfunction()

compile(optimized)
compile(no_motion -fno-move-loop-invariants)
compile(no_pre -fno-tree-pre)
check_load(optimized bounded_field TRUE)
check_load(optimized different_element TRUE)
check_load(optimized exact_store TRUE)
check_load(no_motion bounded_field FALSE)
check_load(no_pre exact_store FALSE)
foreach(name unbounded_field unaligned_field possibly_same_element pointer_clobber
             call_clobber observe_volatile observe_atomic)
    check_load(optimized ${name} FALSE)
endforeach()
