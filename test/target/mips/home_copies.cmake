# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# In home_copies.x, the scan loads each byte key at the record's constant
# offset after adding the index to the record's address, and branches on a
# level that is not positive with BLEZ, or on one that is with BGTZ, under
# o32 on the VR4300 and R3000 and under n64; and at -O0, where every value
# has a home, a value stored into its home is not loaded back right after
# the store, with or without -g.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -fno-eval-calls ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body name symbol result)
    file(READ "${OUTPUT}.${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

# The instruction lines of an assembly file, before its debugging sections.
function(code_lines output path)
    file(READ "${path}" text)
    string(FIND "${text}" "\n.section .debug_" cut)
    if(NOT cut EQUAL -1)
        string(SUBSTRING "${text}" 0 ${cut} text)
    endif()
    string(REGEX MATCHALL "\n\t[^\n]*" lines "${text}")
    set(${output} "${lines}" PARENT_SCOPE)
endfunction()

foreach(config
        "o32|-O2;-mprofile=vr4300-o32;-mfix4300"
        "r3000|-O2;-mprofile=r3000-o32"
        "n64|-O2;-target;mips64-unknown-elf;-mabi=n64;-march=mips64")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    compile(${name} ${fields})
    function_body(${name} scanned body)
    if(NOT body MATCHES "\n\tlbu\t\\$[a-z0-9]+,36\\(\\$[a-z0-9]+\\)\n")
        message(FATAL_ERROR "${name} scanned does not load its keys at offset 36\n${body}")
    endif()
    if(NOT body MATCHES "\n\t(blez|bgtz)l?\t" OR body MATCHES "\n\txori\t")
        message(FATAL_ERROR "${name} scanned does not branch on its level with BLEZ or BGTZ\n${body}")
    endif()
endforeach()

compile(O0 -O0 -mprofile=vr4300-o32)
compile(O0-g -O0 -g -mprofile=vr4300-o32)
# A store into a frame slot followed by a load of the same slot.
function(reloads body result)
    string(REGEX MATCHALL "[^\n]*\n" lines "${body}")
    set(stored "")
    set(found FALSE)
    foreach(line IN LISTS lines)
        if(stored AND line MATCHES "^\tl[wd]\t\\$[a-z0-9]+,(-?[0-9]+\\(\\$(sp|fp)\\))\n$"
           AND CMAKE_MATCH_1 STREQUAL stored)
            set(found TRUE)
        endif()
        set(stored "")
        if(line MATCHES "^\ts[wd]\t\\$[a-z0-9]+,(-?[0-9]+\\(\\$(sp|fp)\\))\n$")
            set(stored "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    set(${result} ${found} PARENT_SCOPE)
endfunction()

foreach(symbol weighed home_copies_failures)
    function_body(O0 ${symbol} body)
    reloads("${body}" found)
    if(found)
        message(FATAL_ERROR "-O0 ${symbol} reloads a home right after storing it\n${body}")
    endif()
endforeach()
code_lines(plain "${OUTPUT}.O0.s")
code_lines(described "${OUTPUT}.O0-g.s")
if(NOT plain STREQUAL described)
    message(FATAL_ERROR "-g changed the -O0 code")
endif()
