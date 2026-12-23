# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The registers that expansions stage floating values through are ordinary
# volatile registers in the rest of a function: a leaf with ten values saves
# nothing, and a call's result is used where it arrives.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must be defined")
    endif()
endforeach()
get_filename_component(directory "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${directory}")

function(compile label)
    execute_process(COMMAND "${CC}" -S -O2 ${ARGN} "${SOURCE}" -o "${OUTPUT}-${label}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} compilation failed\n${errors}")
    endif()
    file(READ "${OUTPUT}-${label}.s" assembly)
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

function(body name)
    string(FIND "${assembly}" "\n${name}:\n" begin)
    string(FIND "${assembly}" "\n.end ${name}\n" end)
    if(begin EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "no assembly for ${name}\n${assembly}")
    endif()
    math(EXPR length "${end} - ${begin}")
    string(SUBSTRING "${assembly}" ${begin} ${length} text)
    set(text "${text}\n" PARENT_SCOPE)
endfunction()

foreach(target "vr4300;-mprofile=vr4300-o32" "r3000;-mprofile=r3000-o32" "n64;-mprofile=mips64-n64")
    list(POP_FRONT target label)
    compile(${label} ${target})
    # The n64 profile's single values also have the odd registers.
    body(ten_values)
    if(NOT label STREQUAL "n64" AND NOT text MATCHES "\tmul[.]s\t[^\n]*[$]f[024][,\n]" OR
       text MATCHES "\t[sl][dw]c1\t[^\n]*[(][$](sp|29)[)]")
        message(FATAL_ERROR "${label}: ten values need saves\n${text}")
    endif()
    body(use_result)
    if(text MATCHES "\tmov[.]s\t[$]f[0-9]+,[$]f0\n")
        message(FATAL_ERROR "${label}: a result is moved before its use\n${text}")
    endif()
endforeach()
