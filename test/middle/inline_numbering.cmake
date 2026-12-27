# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The size estimate counts what value numbering finds computed once: probe
# inlines into probe_all's loop within -finline-limit=20 but not 15, on
# x86-64, MIPS o32, and AArch64.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

set(configs_x86_64 "x86_64|call|-target\;x86_64-unknown-linux-gnu")
set(configs_mips "mips|jal|-mprofile=vr4300-o32")
set(configs_aarch64 "aarch64|bl|-target\;aarch64-unknown-linux-gnu")
foreach(config IN LISTS configs_${TEST_ARCH})
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(GET fields 1 call)
    list(REMOVE_AT fields 0 1)
    foreach(limit 15 20)
        set(assembly "${OUTPUT}.${name}.${limit}.s")
        execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls -finline-limit=${limit}
                                ${fields} "${SOURCE}" -o "${assembly}"
            RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "${name} ${limit} failed\n${stdout}\n${stderr}")
        endif()
        file(READ "${assembly}" text)
        string(FIND "${text}" "\nprobe_all:" start)
        if(start EQUAL -1)
            message(FATAL_ERROR "${name} ${limit}: no probe_all\n${text}")
        endif()
        string(SUBSTRING "${text}" ${start} -1 tail)
        string(FIND "${tail}" ".size probe_all," length)
        string(SUBSTRING "${tail}" 0 ${length} body)
        set(calls FALSE)
        if(body MATCHES "\n\t${call}[ \t]+probe(@[A-Za-z]+)?\n")
            set(calls TRUE)
        endif()
        if(limit EQUAL 20 AND calls)
            message(FATAL_ERROR "${name}: probe_all calls probe within -finline-limit=20\n${body}")
        elseif(limit EQUAL 15 AND NOT calls)
            message(FATAL_ERROR "${name}: probe_all inlined probe within -finline-limit=15\n${body}")
        endif()
    endforeach()
    foreach(sra -ftree-sra -fno-tree-sra)
        execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls -finline-limit=4
                        ${sra} --print-inlining ${fields} "${SOURCE}" -o "${OUTPUT}.${name}.quad.s"
            RESULT_VARIABLE status ERROR_VARIABLE decisions)
        if(sra STREQUAL "-ftree-sra")
            set(expected taken)
        else()
            set(expected limit)
        endif()
        if(NOT status EQUAL 0 OR NOT decisions MATCHES "inline-call\tdot\tproducts\t[^\n]*\t${expected}\t")
            message(FATAL_ERROR "${name} ${sra}: expected ${expected} for products\n${decisions}")
        endif()
    endforeach()
endforeach()
