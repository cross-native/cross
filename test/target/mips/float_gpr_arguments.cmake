# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A floating argument that o32 passes in an integer register moves there
# from its FPR with one MFC1, not through $at, on MIPS I and III.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

foreach(cpu vr4300 r3000)
    execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls -target mips-unknown-elf
                            -march=${cpu} -mabi=o32 "${SOURCE}" -o "${OUTPUT}-${cpu}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${cpu} failed\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}-${cpu}.s" text)
    string(FIND "${text}" "\ncall_pair:" start)
    string(FIND "${text}" "\n.end call_pair" end)
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${text}" ${start} ${length} body)
    if(NOT body MATCHES "\n\tmfc1\t[$]a1,[$]f[0-9]+\n" OR
       NOT body MATCHES "\n\tmfc1\t[$]a2,[$]f[0-9]+\n" OR body MATCHES "mfc1\t[$]at,")
        message(FATAL_ERROR "${cpu}: call_pair does not move its floating arguments directly\n${body}")
    endif()
endforeach()
