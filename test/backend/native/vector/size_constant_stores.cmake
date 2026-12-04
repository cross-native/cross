# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT LEVEL)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

function(emit name cpu)
    execute_process(COMMAND "${CC}" -S -${LEVEL} -fno-eval-calls -target x86_64-unknown-linux-gnu
                    -march=${cpu} ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
                    RESULT_VARIABLE status ERROR_VARIABLE error)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${error}")
    endif()
    file(READ "${OUTPUT}.${name}.s" ${name})
    set(${name} "${${name}}" PARENT_SCOPE)
endfunction()

function(body output assembly name)
    string(FIND "${assembly}" "\n${name}:\n" start)
    string(SUBSTRING "${assembly}" ${start} -1 text)
    string(FIND "${text}" "\n.size ${name}," end)
    string(SUBSTRING "${text}" 0 ${end} text)
    set(${output} "${text}" PARENT_SCOPE)
endfunction()

emit(avx x86-64-v3)
emit(sse x86-64)
emit(scalar x86-64-v3 -fno-tree-slp-vectorize)
body(initialized "${avx}" initialize)
if(NOT initialized MATCHES "vmovdqu\t%ymm[0-9]+," OR
   NOT initialized MATCHES "vmovdqu\t%xmm[0-9]+,")
    message(FATAL_ERROR "expected two packed stores\n${initialized}")
endif()
body(initialized "${sse}" initialize)
if(NOT initialized MATCHES "movdqu\t%xmm[0-9]+,")
    message(FATAL_ERROR "expected a baseline packed store\n${initialized}")
endif()
foreach(function write_interleaved write_volatile write_pair)
    body(text "${avx}" ${function})
    if(text MATCHES "movdqu")
        message(FATAL_ERROR "${function} unexpectedly packs stores\n${text}")
    endif()
endforeach()
body(text "${scalar}" initialize)
if(text MATCHES "movdqu")
    message(FATAL_ERROR "disabled SLP unexpectedly packs stores\n${text}")
endif()
