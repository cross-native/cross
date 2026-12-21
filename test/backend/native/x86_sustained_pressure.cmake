# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(count_homes result abi level)
    set(path "${OUTPUT}-${abi}-${result}.s")
    execute_process(
        COMMAND "${CC}" -target x86_64-unknown-linux-gnu -mabi=${abi} -${level}
                -fno-eval-calls ${ARGN} -S "${SOURCE}" -o "${path}"
        RESULT_VARIABLE status ERROR_VARIABLE error)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "pressure test compilation failed\n${error}")
    endif()
    file(READ "${path}" assembly)
    string(FIND "${assembly}" "\nfold_triples:\n" start)
    string(FIND "${assembly}" "\n.size fold_triples," end)
    if(start LESS 0 OR end LESS start)
        message(FATAL_ERROR "missing fold_triples")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} body)
    string(REGEX MATCHALL "[(]%r(sp|bp)[)]" homes "${body}")
    list(LENGTH homes count)
    set(${result} ${count} PARENT_SCOPE)
endfunction()

set(prefix "${OUTPUT}")
foreach(level O2 O3)
    set(OUTPUT "${prefix}-${level}")
    set(CC_FLAGS -${level} -fno-eval-calls)
    include("${CMAKE_CURRENT_LIST_DIR}/../../support/run_native.cmake")
    foreach(abi x sysv_abi ms_abi)
        count_homes(original ${abi} ${level} -fno-schedule-insns)
        count_homes(scheduled ${abi} ${level})
        if(scheduled GREATER original)
            message(FATAL_ERROR "${abi} ${level} scheduling increased frame accesses from ${original} to ${scheduled}")
        endif()
    endforeach()
endforeach()
