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

# The inner guarded update in the control benchmark must not execute on
# both earlier exits. Check its position relative to the first guard.
get_filename_component(root "${SOURCE}/../../../.." ABSOLUTE)
file(READ "${root}/benchmark/x86_64/kernels/control.x.in" template)
set(ABI sysv_abi)
set(PREFIX pressure_)
string(CONFIGURE "${template}" input @ONLY)
file(WRITE "${OUTPUT}-guards.x" "${input}")
execute_process(COMMAND "${CC}" -S -O3 -target x86_64-unknown-linux-gnu
    -march=x86-64-v3 -mabi=sysv_abi "${OUTPUT}-guards.x" -o "${OUTPUT}-guards.s"
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "guard scheduling compilation failed\n${stderr}")
endif()
file(READ "${OUTPUT}-guards.s" assembly)
string(REGEX MATCH "pressure_classify4:\n[^;]+\\.size pressure_classify4," body "${assembly}")
string(FIND "${body}" "andl\t$3" guard)
string(FIND "${body}" "xorq\t" update)
if(guard LESS 0 OR update LESS guard)
    message(FATAL_ERROR "the guarded XOR moved above both predicates\n${body}")
endif()
