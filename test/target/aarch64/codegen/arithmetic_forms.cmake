# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
foreach(name join_fields packed_arithmetic record_frame)
    set(dump)
    if(name STREQUAL record_frame)
        set(dump --print-machine-after=final)
    endif()
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 -ffp-contract=off
                    -fno-eval-calls -fcheck-machine-writes ${dump} -S "${CMAKE_CURRENT_LIST_DIR}/${name}.x"
                    -o "${OUTPUT}/${name}.s" ERROR_VARIABLE machine COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/${name}.s" assembly)
    if(name STREQUAL join_fields)
        string(FIND "${assembly}" "\nsum_limited:\n" begin)
        string(FIND "${assembly}" "\n.size sum_limited," end)
        math(EXPR length "${end} - ${begin}")
        string(SUBSTRING "${assembly}" ${begin} ${length} clamp)
        if(NOT clamp MATCHES "\tcsel w" OR clamp MATCHES "\tb\\.(le|lt|gt|ge) ")
            message(FATAL_ERROR "expected branchless saturation\n${clamp}")
        endif()
    endif()
    if(name STREQUAL packed_arithmetic)
        foreach(op "ext v" "trn2 v" "zip2 v" "ld1 [{]v[0-9]+[.]s[}]" "ld2 [{]v" "ld3 [{]v" "ld4 [{]v"
                   "scvtf s[0-9]+, w[0-9]+, #16" "ucvtf d[0-9]+, x[0-9]+, #4")
            if(NOT assembly MATCHES "\t${op}")
                message(FATAL_ERROR "missing ${op} in packed arithmetic")
            endif()
        endforeach()
    endif()
    if(name STREQUAL join_fields AND
       (NOT assembly MATCHES "\tbfi w[0-9]+, w[0-9]+, #13, #10" OR
        NOT assembly MATCHES "\tubfx w[0-9]+, w[0-9]+, #11, #8" OR
        NOT assembly MATCHES "\tmsub w" OR NOT assembly MATCHES "\tmadd w"))
        message(FATAL_ERROR "missing selected field or remainder in ${name}")
    elseif(name STREQUAL packed_arithmetic AND
           (NOT assembly MATCHES "\tfdiv v" OR NOT assembly MATCHES "\tfmul v" OR
            NOT assembly MATCHES "\tldp q" OR assembly MATCHES "\tfaddp "))
        message(FATAL_ERROR "expected packed arithmetic and ordered scalar accumulation")
    elseif(name STREQUAL record_frame AND NOT machine MATCHES "local size 64 align 16 offset [0-9]+ \"c\"")
        message(FATAL_ERROR "expected the word-aligned record c to be aligned for its Q accesses")
    elseif(name STREQUAL record_frame AND assembly MATCHES "\tmov x1[67], sp\n\tadd x1[67], x1[67], #[0-9]+")
        message(FATAL_ERROR "redundant stack pointer copy in a frame address")
    endif()
endforeach()
