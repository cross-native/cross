# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
set(targets_x86_64 x86_64-unknown-linux-gnu)
set(targets_aarch64 aarch64-none-elf)
set(targets_mips mips-unknown-elf)
foreach(target IN LISTS targets_${TEST_ARCH})
    foreach(mode valid INACTIVE INACTIVE_RECORD INACTIVE_COPY INACTIVE_COPYOUT)
        foreach(flag -fstrict-aliasing -fno-strict-aliasing)
            execute_process(COMMAND "${CC}" -target "${target}" -O2 "${flag}"
                -D${mode} -S "${SOURCE}" -o "${OUTPUT}/check.s"
                RESULT_VARIABLE status ERROR_VARIABLE err)
            if(mode STREQUAL "valid")
                if(NOT status EQUAL 0)
                    message(FATAL_ERROR "${target} ${flag} valid member read failed\n${err}")
                endif()
            elseif(NOT status EQUAL 1 OR NOT err MATCHES ":[0-9]+:[0-9]+: error: pointer read of an inactive union member violates effective type")
                message(FATAL_ERROR "${target} ${flag} ${mode} missing diagnostic\n${err}")
            endif()
        endforeach()
    endforeach()
endforeach()
