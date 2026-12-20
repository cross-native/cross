# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

set(count 192)
math(EXPR last "${count} - 1")
foreach(op RANGE 0 ${last})
    string(APPEND helpers "static u32 handle_${op}(in u32 input) {\n    u32 value = input;\n")
    foreach(i RANGE 0 7)
        math(EXPR salt "${op} + ${i}")
        string(APPEND helpers "    value = (value * 33u32) ^ ${salt}u32;\n")
    endforeach()
    string(APPEND helpers "    return value;\n}\n")
    string(APPEND cases "    case ${op}u32: return handle_${op}(input + operand_bias) + (input ^ operand_bias) + operand_bias * ${op}u32;\n")
endforeach()
configure_file("${CMAKE_CURRENT_LIST_DIR}/inline_interpreter.x.in" "${OUTPUT}.x" @ONLY)
if(GENERATE_ONLY)
    return()
endif()

if(TEST_ARCH STREQUAL "x86_64")
    set(SOURCE "${OUTPUT}.x")
    set(ENTRY test_entry)
    set(EXPECTED 0)
    set(CC_FLAGS -O2)
    include("${CMAKE_CURRENT_LIST_DIR}/../support/run_native.cmake")
    return()
endif()

# Exercise the percentage and size independently on the same source.
function(remaining name)
    execute_process(COMMAND "${CC}" -mprofile=n64 -O2 -fno-inline-functions
        ${ARGN} -S "${OUTPUT}.x" -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} failed: ${errors}")
    endif()
    file(STRINGS "${OUTPUT}-${name}.s" symbols REGEX "^[.]ent .*handle_[0-9]+$")
    list(LENGTH symbols result)
    set(${name} ${result} PARENT_SCOPE)
endfunction()
remaining(default)
remaining(relaxed -finline-once-growth=100)
remaining(large -finline-once-insns=1048576)
if(NOT default GREATER relaxed OR NOT relaxed GREATER large OR NOT large EQUAL 0)
    message(FATAL_ERROR "remaining handlers with default/relaxed/high threshold: ${default}/${relaxed}/${large}")
endif()
