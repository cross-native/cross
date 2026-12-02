# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
foreach(name join_fields packed_arithmetic record_frame)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 -ffp-contract=off
                    -fno-eval-calls -fcheck-machine-writes -S "${CMAKE_CURRENT_LIST_DIR}/${name}.x"
                    -o "${OUTPUT}/${name}.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/${name}.s" assembly)
    if(name STREQUAL join_fields AND
       (NOT assembly MATCHES "\tbfi w[0-9]+, w[0-9]+, #13, #10" OR
        NOT assembly MATCHES "\tubfx w[0-9]+, w[0-9]+, #11, #8" OR
        NOT assembly MATCHES "\tmsub w"))
        message(FATAL_ERROR "missing selected field or remainder in ${name}")
    elseif(name STREQUAL packed_arithmetic AND
           (NOT assembly MATCHES "\tfdiv v" OR NOT assembly MATCHES "\tfmul v" OR
            NOT assembly MATCHES "\tldp q" OR assembly MATCHES "\tfaddp "))
        message(FATAL_ERROR "expected packed arithmetic and ordered scalar accumulation")
    elseif(name STREQUAL record_frame AND assembly MATCHES "\tmov x1[67], sp\n\tadd x1[67], x1[67], #[0-9]+")
        message(FATAL_ERROR "redundant stack pointer copy in a frame address")
    endif()
endforeach()
