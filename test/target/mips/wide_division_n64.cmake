# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

find_program(QEMU NAMES qemu-system-mips64${ENDIAN_SUFFIX})
if(NOT QEMU)
    message(STATUS "skipping MIPS: QEMU is required")
    return()
endif()
function(run_checked)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${ARGN} failed (${status})\n${out}${err}")
    endif()
endfunction()
file(MAKE_DIRECTORY "${OUTPUT}")
run_checked("${CC}" -target mips64${ENDIAN_SUFFIX}-unknown-elf -march=mips64 -mabi=n64
            ${OPT_LEVEL} -fno-eval-calls -c "${SOURCE}" -o "${OUTPUT}/program.o")
run_checked("${AS}" -target mips64${ENDIAN_SUFFIX}-unknown-elf -march=mips64 -mabi=n64
            "${STARTUP}" -o "${OUTPUT}/start.o")
run_checked("${LD}" -m elf64${ENDIAN_CODE}tsmip -T "${LINKER}"
            "${OUTPUT}/start.o" "${OUTPUT}/program.o" -o "${OUTPUT}/program.elf")
execute_process(COMMAND "${QEMU}" -M malta -cpu MIPS64R2-generic -m 64M -bios none
                        -kernel "${OUTPUT}/program.elf" -display none -serial none
                        -serial none -serial stdio -monitor none -no-reboot -semihosting
                TIMEOUT 60 RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 0 OR NOT out MATCHES "(^|[\r\n])P[\r\n]")
    message(FATAL_ERROR "n64 division failed (${status})\n${out}${err}")
endif()
