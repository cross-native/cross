# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

execute_process(COMMAND "${CC}" -S -mprofile=vr4300-o32 -Os -fno-eval-calls
    "${SOURCE}" -o "${OUTPUT}.s" RESULT_VARIABLE status)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Private callee-save compile failed")
endif()
function(function_body name)
    string(REGEX MATCH "\n(__cross_static_[0-9]+_)?${name}:\n" label "${assembly}")
    if(NOT label)
        message(FATAL_ERROR "Missing ${name}")
    endif()
    string(STRIP "${label}" symbol)
    string(REPLACE ":" "" symbol "${symbol}")
    string(FIND "${assembly}" "${label}" begin)
    string(FIND "${assembly}" "\n.end ${symbol}" end)
    math(EXPR length "${end} - ${begin}")
    string(SUBSTRING "${assembly}" "${begin}" "${length}" body)
    set(body "${body}" PARENT_SCOPE)
endfunction()

# The recursive pair keeps the fixed ABI. Its shared relay absorbs the
# saves. With two calls from just one fixed definition, the transitive
# worker keeps the register through the other relay instead.
file(READ "${OUTPUT}.s" assembly)
foreach(name cycle_left cycle_right via_relay transitive)
    function_body("${name}")
    if(body MATCHES "\t(sw|sd|lw|ld)\t[$]s[67],")
        message(FATAL_ERROR "${name} saves a register freed by a private callee")
    endif()
endforeach()

# The busy caller has eight live values. The worker remains free to use
# s6 and s7 when the speed estimate ties.
execute_process(COMMAND "${CC}" -S -mprofile=vr4300-o32 -O2 -fno-eval-calls
    "${SOURCE}" -o "${OUTPUT}-speed.s" RESULT_VARIABLE status)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Private callee-save speed compile failed")
endif()
file(READ "${OUTPUT}-speed.s" assembly)
function_body(held_work)
if(NOT body MATCHES "[$]s[67]" OR body MATCHES "\t(sw|sd|lw|ld)\t[$]s[0-7],")
    message(FATAL_ERROR "held_work preserves registers for a caller with no spare capacity")
endif()
