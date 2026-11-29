# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(order scheduled original)
    set(flags -O2 -fno-eval-calls)
    if(order STREQUAL original)
        list(APPEND flags -fno-schedule-insns)
    endif()
    execute_process(
        COMMAND "${CC}" -S ${flags} -target x86_64-unknown-linux-gnu
                "${SOURCE}" -o "${OUTPUT}-${order}.s"
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "pressure test compilation failed\n${stderr}")
    endif()
    file(READ "${OUTPUT}-${order}.s" assembly)
    string(FIND "${assembly}" "\nupdate_streams:\n" start)
    string(FIND "${assembly}" "\n.size update_streams," end)
    if(start LESS 0 OR end LESS start)
        message(FATAL_ERROR "missing update_streams body")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} body)
    if(body MATCHES "[(]%r(sp|bp)[)]")
        message(FATAL_ERROR "${order} update_streams uses frame homes\n${body}")
    endif()
endforeach()
