# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# VR4300 code of test/backend/machine/loop_constants.x: a constant leaves a
# loop whose call is rare. Each control turns its rule off.

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile_variant name)
    execute_process(
        COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 -fno-unroll-loops ${ARGN}
                "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body output symbol result)
    file(READ "${output}" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${output} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    if(length EQUAL -1)
        message(FATAL_ERROR "${output} does not terminate ${symbol}")
    endif()
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

# Whether `first` occurs in `body` before `second`.
function(precedes body first second result)
    string(FIND "${body}" "${first}" a)
    string(FIND "${body}" "${second}" b)
    if(NOT a EQUAL -1 AND NOT b EQUAL -1 AND a LESS b)
        set(${result} TRUE PARENT_SCOPE)
    else()
        set(${result} FALSE PARENT_SCOPE)
    endif()
endfunction()

compile_variant(enabled)
compile_variant(no_licm -fno-move-loop-invariants)

# The -1 that each pass compares with is formed before the loop's load,
# although the loop calls.
function_body("${OUTPUT}.enabled.s" cold_calls cold)
function_body("${OUTPUT}.no_licm.s" cold_calls cold_inside)
precedes("${cold}" ",-1\n" "\tlw\t" cold_hoisted)
precedes("${cold_inside}" ",-1\n" "\tlw\t" cold_inside_hoisted)
if(NOT cold_hoisted OR cold_inside_hoisted OR NOT cold MATCHES "\tjal\trare\n")
    message(FATAL_ERROR "the constant did not leave the loop with a rare call, "
        "or -fno-move-loop-invariants was ignored\n"
        "enabled:\n${cold}\nwithout:\n${cold_inside}")
endif()
