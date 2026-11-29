# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Vectors of constant lanes, set lane by lane or computed from such vectors,
# load from one literal instead of being assembled lane by lane.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

execute_process(
    COMMAND "${CC}" -S -O2 -fno-eval-calls -target x86_64-unknown-linux-gnu
            -march=x86-64-v3 "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "constant-lane compilation failed\n${stdout}\n${stderr}")
endif()
file(READ "${OUTPUT}.s" assembly)

foreach(function bytes byte_product halves words quads singles doubles octets)
    string(FIND "${assembly}" "\n${function}:\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "no assembly for ${function}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 text)
    string(FIND "${text}" "\n.size ${function}," end)
    string(SUBSTRING "${text}" 0 ${end} text)
    if(NOT text MATCHES "[.]vector[.][0-9]+[(]%rip[)]" OR
       text MATCHES "\t(v?pinsr|v?insertps|v?unpcklpd|vpaddd|vpbroadcast)")
        message(FATAL_ERROR "${function} does not load its lanes as one literal\n${text}")
    endif()
endforeach()

# Byte arithmetic must also stay packed on the SSE2 baseline.
execute_process(
    COMMAND "${CC}" -S -O2 -fno-eval-calls -target x86_64-unknown-linux-gnu
            -march=x86-64 "${SOURCE}" -o "${OUTPUT}.sse2.s"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "SSE2 byte arithmetic compilation failed\n${error}")
endif()
file(READ "${OUTPUT}.sse2.s" assembly)
string(FIND "${assembly}" "\nbyte_math:\n" start)
string(SUBSTRING "${assembly}" ${start} -1 text)
string(FIND "${text}" "\n.size byte_math," end)
string(SUBSTRING "${text}" 0 ${end} text)
if(NOT text MATCHES "\tpaddb\t" OR NOT text MATCHES "\tpmullw\t" OR
   NOT text MATCHES "\tpsubb\t" OR text MATCHES "\tmovslq\t")
    message(FATAL_ERROR "byte arithmetic lost its packed lanes\n${text}")
endif()
