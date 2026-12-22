# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(check_frame name save restore)
    string(FIND "${code}" "\n${name}:" begin)
    string(FIND "${code}" ".size ${name}," end)
    math(EXPR length "${end} - ${begin}")
    string(SUBSTRING "${code}" ${begin} ${length} body)
    string(FIND "${body}" "${save}" prologue)
    string(FIND "${body}" "${restore}" epilogue)
    if(prologue LESS 0 OR epilogue LESS 0 OR
       (NOT name STREQUAL "outside" AND body MATCHES "(sub|add) sp, sp,"))
        message(FATAL_ERROR "${OPT_LEVEL} unexpected frame for ${name}\n${body}")
    endif()
endfunction()

function(check_level level base)
    set(OUTPUT "${base}-${level}")
    set(FLAGS "-fno-ipa-ra -fcheck-machine-writes -g")
    set(OPT_LEVEL "-${level}")
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
    execute_process(COMMAND "${CC}" -target aarch64-none-elf ${OPT_LEVEL} -fno-ipa-ra
                            -S "${SOURCE}" -o -
                    OUTPUT_VARIABLE code COMMAND_ERROR_IS_FATAL ANY)
    check_frame(local "str x30, [sp, #-48]!" "ldr x30, [sp], #48")
    check_frame(large "stp x19, x30, [sp, #-496]!" "ldp x19, x30, [sp], #496")
    check_frame(bank "stp d8, d9, [sp, #-448]!" "ldp d8, d9, [sp], #448")
    check_frame(outside "sub sp, sp, #496" "add sp, sp, #496")
endfunction()

foreach(level O2 Os Oz)
    check_level(${level} "${OUTPUT}")
endforeach()
