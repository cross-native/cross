# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
find_program(OBJECT_SIZE NAMES llvm-size size REQUIRED)

foreach(required CC SOURCE OUTPUT LEVEL)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

function(emit name cpu source)
    foreach(form "-S;s" "-c;o")
        list(GET form 0 action)
        list(GET form 1 suffix)
        execute_process(COMMAND "${CC}" "${action}" -${LEVEL} -fno-eval-calls
                        -target x86_64-unknown-linux-gnu -march=${cpu} ${ARGN}
                        "${source}" -o "${OUTPUT}.${name}.${suffix}"
                        RESULT_VARIABLE status ERROR_VARIABLE error)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "${name} compilation failed\n${error}")
        endif()
    endforeach()
    file(READ "${OUTPUT}.${name}.s" ${name})
    set(${name} "${${name}}" PARENT_SCOPE)
endfunction()

function(combined_size output name)
    execute_process(COMMAND "${OBJECT_SIZE}" --format=sysv "${OUTPUT}.${name}.o"
                    OUTPUT_VARIABLE sections COMMAND_ERROR_IS_FATAL ANY)
    string(REGEX MATCHALL "\\.(text|rodata)[^ \t\n]*[ \t]+[0-9]+" entries "${sections}")
    set(total 0)
    foreach(entry IN LISTS entries)
        string(REGEX MATCH "[0-9]+$" bytes "${entry}")
        math(EXPR total "${total} + ${bytes}")
    endforeach()
    set(${output} "${total}" PARENT_SCOPE)
endfunction()

function(body output assembly name)
    string(FIND "${assembly}" "\n${name}:\n" start)
    string(SUBSTRING "${assembly}" ${start} -1 text)
    string(FIND "${text}" "\n.size ${name}," end)
    string(SUBSTRING "${text}" 0 ${end} text)
    set(${output} "${text}" PARENT_SCOPE)
endfunction()

# Measure packing in isolation. Sharing scalar stores between functions
# can make the unvectorized group cheaper after literal alignment.
emit(avx x86-64-v3 "${SOURCE}" -fno-merge-function-tails)
emit(sse x86-64 "${SOURCE}" -fno-merge-function-tails)
emit(scalar x86-64-v3 "${SOURCE}" -fno-merge-function-tails -fno-tree-slp-vectorize)
foreach(mode avx sse)
    if(mode STREQUAL "sse")
        set(move "movups")
    else()
        set(move "movdqu")
    endif()
    foreach(function existing_vector reuse_existing_vector share_new_vector reuse_new_vector)
        body(text "${${mode}}" ${function})
        string(REGEX MATCH "\\.Lcross\\.machine\\.[0-9_]+\\.vector\\.[0-9]+" ${function} "${text}")
        if(NOT ${function} OR
           (NOT function STREQUAL "existing_vector" AND NOT text MATCHES "${move}\t%xmm[0-9]+,"))
            message(FATAL_ERROR "${mode} ${function} lacks its literal or packed store\n${text}")
        endif()
    endforeach()
    if(NOT existing_vector STREQUAL reuse_existing_vector OR
       NOT share_new_vector STREQUAL reuse_new_vector OR existing_vector STREQUAL share_new_vector)
        message(FATAL_ERROR "${mode} did not share existing and newly packed literals")
    endif()
endforeach()
combined_size(avx_bytes avx)
combined_size(scalar_bytes scalar)
if(NOT avx_bytes LESS scalar_bytes)
    message(FATAL_ERROR "pack grows text and literals from ${scalar_bytes} to ${avx_bytes}")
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

function(check_scalar name source)
    emit(packed x86-64-v3 "${source}")
    emit(unpacked x86-64-v3 "${source}" -fno-tree-slp-vectorize)
    combined_size(packed_bytes packed)
    combined_size(unpacked_bytes unpacked)
    if(NOT packed_bytes EQUAL unpacked_bytes OR packed MATCHES "movdqu")
        message(FATAL_ERROR "${name} should keep the scalar initializer\n${packed}")
    endif()
endfunction()

get_filename_component(directory "${SOURCE}" DIRECTORY)
check_scalar(payload "${directory}/size_constant_store_growth.x")

# The pack saves nine bytes before leading alignment. The 16-byte
# literal section reserves twelve more leading bytes than the scalar
# literal section with four-byte alignment.
set(alignment_source "${OUTPUT}.alignment.x")
file(WRITE "${alignment_source}" [=[
global void initialize(in f32* dst) {
    dst[0] = 0.0f32;
    dst[1] = 0.0f32;
    dst[2] = 0.0f32;
    dst[3] = 1.0f32;
}
]=])
check_scalar(alignment "${alignment_source}")
