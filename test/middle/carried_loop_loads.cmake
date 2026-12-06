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

function(check_carry mode name carried)
    string(FIND "${${mode}}" " @\"${name}\"(" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${mode}: missing ${name}")
    endif()
    string(SUBSTRING "${${mode}}" ${start} -1 rest)
    string(FIND "${rest}" "\n}" end)
    string(SUBSTRING "${rest}" 0 ${end} body)
    if((carried AND NOT body MATCHES " = phi i8 ") OR
       (NOT carried AND body MATCHES " = phi i8 "))
        message(FATAL_ERROR "${mode} ${name}: expected a carried byte=${carried}\n${body}")
    endif()
endfunction()

compile(optimized)
compile(disabled -fno-tree-pre)
foreach(name carried_one carried_pointer carried_several carried_backedge carried_nested)
    check_carry(optimized ${name} TRUE)
    check_carry(disabled ${name} FALSE)
endforeach()
foreach(name carried_store carried_call carried_may_fault)
    check_carry(optimized ${name} FALSE)
endforeach()
