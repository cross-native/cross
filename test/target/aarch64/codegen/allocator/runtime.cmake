# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/generate.py" "${OUTPUT}"
                RESULT_VARIABLE generated)
if(NOT generated EQUAL 0)
    message(FATAL_ERROR "allocator fixture generation failed")
endif()
set(SOURCE "${OUTPUT}/pressure.x")
set(C_SOURCE "${OUTPUT}/reference.c")
set(EXTRA_ASSEMBLY "${CMAKE_CURRENT_LIST_DIR}/probe.s")
set(FLAGS "-fcheck-machine-writes --model=${CMAKE_CURRENT_LIST_DIR}/models.xm -ffixed-x18 ${FLAGS}")
include("${CMAKE_CURRENT_LIST_DIR}/../runtime.cmake")
if(OPT_LEVEL STREQUAL "-O2")
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 ${flags} -S "${SOURCE}" -o "${OUTPUT}/pressure.s"
                    RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "allocator assembly failed: ${errors}")
    endif()
    file(READ "${OUTPUT}/pressure.s" assembly)
    if(NOT assembly MATCHES "stp w19, w20" OR NOT assembly MATCHES "stp d8, d9" OR assembly MATCHES "[wx]18[, \\n]")
        message(FATAL_ERROR "narrow saves or fixed x18 violated\n${assembly}")
    endif()
endif()
