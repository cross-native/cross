# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

set(prefix "${OUTPUT}")
foreach(mode O2 O3 Os Oz no-vector-combine no-combine-addresses no-machine-combine
             no-machine-dce no-compare-select-fusion)
    set(OUTPUT "${prefix}-${mode}")
    set(CC_FLAGS -fcheck-machine-writes -fno-eval-calls)
    if(mode MATCHES "^O")
        list(APPEND CC_FLAGS -${mode})
    else()
        list(APPEND CC_FLAGS -O2 -f${mode})
    endif()
    include("${CMAKE_CURRENT_LIST_DIR}/../../support/run_native.cmake")
    foreach(abi x sysv_abi ms_abi)
        execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu
                -mabi=${abi} ${CC_FLAGS} -S "${SOURCE}" -o -
                OUTPUT_VARIABLE assembly COMMAND_ERROR_IS_FATAL ANY)
        foreach(name four tagged separate observe gap)
            string(FIND "${assembly}" "\n${name}:\n" start)
            string(FIND "${assembly}" "\n.size ${name}," end)
            if(start LESS 0 OR end LESS start)
                message(FATAL_ERROR "missing ${name}")
            endif()
            math(EXPR length "${end} - ${start}")
            string(SUBSTRING "${assembly}" ${start} ${length} body)
            if(mode MATCHES "^O[23]$" AND name MATCHES "^(four|tagged)$")
                if(NOT body MATCHES "packssdw" OR NOT body MATCHES "packuswb")
                    message(FATAL_ERROR "${mode} ${abi} missing saturation\n${body}")
                endif()
            elseif(body MATCHES "packuswb")
                message(FATAL_ERROR "${mode} ${abi} unexpected saturation\n${body}")
            endif()
        endforeach()
    endforeach()
endforeach()
