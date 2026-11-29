# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# At -O2, walk of goto_promotion.x, whose loop leaves through a direct goto,
# keeps its locals in registers on x86-64, AArch64, and the VR4300, and
# accesses no stack slot; at -O0 its locals stay in their slots.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(walk_body name result)
    execute_process(
        COMMAND "${CC}" -S ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}.${name}.s" assembly)
    string(FIND "${assembly}" "\nwalk:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name} does not define walk")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size walk," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

set(stack "\\(%rsp\\)|\\[sp[],]|\\(\\$(sp|29)\\)")
foreach(config
        "x86_64|-target;x86_64-unknown-linux-gnu"
        "aarch64|-target;aarch64-none-elf"
        "mips|-mprofile=vr4300-o32")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    walk_body(${name} body -O2 ${fields})
    if(body MATCHES "${stack}")
        message(FATAL_ERROR "${name} walk accesses a stack slot at -O2\n${body}")
    endif()
    walk_body(${name}_O0 body -O0 ${fields})
    if(NOT body MATCHES "${stack}")
        message(FATAL_ERROR "${name} walk keeps its locals out of their slots at -O0\n${body}")
    endif()
endforeach()
