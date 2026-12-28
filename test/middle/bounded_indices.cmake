# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A bounded index plus a constant reads the element at a displacement from
# the extended index; one that may wrap computes the wrapped index. In loops
# under 64-bit addresses (n64 and AArch64), an index plus up to one step
# reads at a displacement from the loop's pointer, and two steps past an
# index that may reach 0xffffffff keep computing the index.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls -fno-tree-loop-vectorize ${ARGN} "${SOURCE}"
                -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "${name} bounded-index compilation failed\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}.${name}.s" text)
    set(assembly "${text}" PARENT_SCOPE)
endfunction()

function(body function variable)
    string(FIND "${assembly}" "\n${function}:\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "no assembly for ${function}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 text)
    string(FIND "${text}" "\n.size ${function}," end)
    string(SUBSTRING "${text}" 0 ${end} text)
    set(${variable} "${text}" PARENT_SCOPE)
endfunction()

if(TEST_ARCH STREQUAL "x86_64")
    compile(x86_64 -target x86_64-unknown-linux-gnu)
    foreach(function next_after masked_next)
        body(${function} text)
        if(NOT text MATCHES "[\t+][0-9]+[(](%r[a-z0-9]+)?,%r[a-z0-9]+,4[)]")
            message(FATAL_ERROR "${function} does not read at a displacement\n${text}")
        endif()
    endforeach()
    body(advance_row text)
    string(REGEX MATCHALL "[(]%r[a-z0-9]+,%r[a-z0-9]+[)]" rows "${text}")
    list(LENGTH rows count)
    list(TRANSFORM rows REPLACE "^[^,]+," "")
    list(REMOVE_DUPLICATES rows)
    list(LENGTH rows indices)
    if(NOT count EQUAL 3 OR NOT indices EQUAL 1)
        message(FATAL_ERROR "advance_row should share one index across the three accesses\n${text}")
    endif()
    body(byte_wrapping text)
    if(text MATCHES "[\t+][1-9][0-9]*[(](%r[a-z0-9]+)?,%r[a-z0-9]+,4[)]")
        message(FATAL_ERROR "byte_wrapping lost its wrap\n${text}")
    endif()

    # Each safe neighbor uses a displacement from the very same index, including
    # in the unrolled loop. A possibly wrapping sum stays in the narrow domain.
    # The unrolled displacement checks below refer to a two-iteration group.
    foreach(flags "-funroll-factor=2" "-funroll-factor=2;-fno-tree-pre" "-fno-unroll-loops")
        compile(x86_64-induction -target x86_64-unknown-linux-gnu -mabi=sysv_abi ${flags})
        foreach(function pair_sum pair_differences stride_pairs unmasked_stride_pairs)
            body(${function} text)
            set(offset 4)
            if(function STREQUAL "stride_pairs")
                set(offset 8)
            endif()
            if(NOT text MATCHES "${offset}[(](%r[a-z0-9]+),(%r[a-z0-9]+),4[)]")
                message(FATAL_ERROR "${function} does not use a scaled displacement\n${text}")
            endif()
            set(address "[(]${CMAKE_MATCH_1},${CMAKE_MATCH_2},4[)]")
            # PRE carries the last word of the previous pair into the
            # unrolled sum. Its two remaining reads are at +4 and +8.
            set(other "")
            if(function STREQUAL "pair_sum" AND flags STREQUAL "-funroll-factor=2")
                set(other 8)
            endif()
            if(NOT text MATCHES "[\t ,]${other}${address}")
                message(FATAL_ERROR "${function} does not share its extended index\n${text}")
            endif()
        endforeach()
        body(wrapping_pair_tail text)
        if(text MATCHES "8[(]%r[a-z0-9]+,%r[a-z0-9]+,4[)]")
            message(FATAL_ERROR "wrapping_pair_tail lost its wrap\n${text}")
        endif()
        body(unrelated_guard text)
        if(text MATCHES "4[(]%r[a-z0-9]+,%r[a-z0-9]+,4[)]")
            message(FATAL_ERROR "unrelated_guard lost its wrap\n${text}")
        endif()
        body(skip_pairs text)
        if(flags STREQUAL "-fno-unroll-loops")
            if(text MATCHES "8[(]%r[a-z0-9]+,%r[a-z0-9]+,4[)]")
                message(FATAL_ERROR "skip_pairs lost its wrap\n${text}")
            endif()
        elseif(text MATCHES "12[(]%r[a-z0-9]+,%r[a-z0-9]+,4[)]")
            message(FATAL_ERROR "skip_pairs lost its unrolled wrap\n${text}")
        endif()
    endforeach()
    return()
endif()

# Without unrolling, each loop steps once per element, or twice in
# stride_pairs.
set(configs_mips "n64|-target\;mips64-unknown-elf\;-mabi=n64")
set(configs_aarch64 "aarch64|-target\;aarch64-none-elf")
foreach(config IN LISTS configs_${TEST_ARCH})
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    compile(${name} -fno-unroll-loops ${fields})
    if(name STREQUAL "n64")
        set(next "\n\tlw\t\\$[0-9]+,4[(]\\$[0-9]+[)]")
        set(skip "\n\tlw\t\\$[0-9]+,8[(]\\$[0-9]+[)]")
    else()
        # A pair load of the element and the next reads the next at a
        # displacement too.
        set(next "\n\t(ldr w[0-9]+, \\[x[0-9]+, #4\\]|ldp w[0-9]+, w[0-9]+, \\[x[0-9]+)")
        set(skip "\n\tldr w[0-9]+, \\[x[0-9]+, #8\\]")
    endif()
    foreach(function pair_sum pair_differences)
        body(${function} text)
        if(NOT text MATCHES "${next}")
            message(FATAL_ERROR
                "${name} ${function} does not read the next element at a displacement\n${text}")
        endif()
    endforeach()
    body(stride_pairs text)
    if(NOT text MATCHES "${skip}")
        message(FATAL_ERROR
            "${name} stride_pairs does not read the next pass's element at a displacement\n${text}")
    endif()
    body(skip_pairs text)
    if(text MATCHES "${skip}")
        message(FATAL_ERROR "${name} skip_pairs lost its wrap\n${text}")
    endif()
endforeach()
