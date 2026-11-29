# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE MEMORY_SOURCE PAIR_SOURCE MIPS1_FLOAT_SOURCE STARTUP
                 LINKER WRAPPER_TEMPLATE WRAPPER_LINKER OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

# AS names the Cross assembler for the startup and wrapper assembly;
# otherwise llvm-mc assembles them.
if(DEFINED AS AND NOT "${AS}" STREQUAL "")
    set(LLVM_MC "${AS}")
else()
    find_program(LLVM_MC NAMES llvm-mc)
endif()
find_program(LLVM_OBJCOPY NAMES llvm-objcopy)
include("${CMAKE_CURRENT_LIST_DIR}/../../support/mips_linker.cmake")
find_program(QEMU NAMES qemu-system-mips64)
if(NOT LLVM_MC OR NOT LLVM_OBJCOPY OR NOT LLD OR NOT QEMU)
    message(STATUS
        "skipping MIPS runtime test: llvm-mc, llvm-objcopy, ld.lld, and qemu-system-mips64 are required")
    return()
endif()
if(DEFINED AS AND NOT "${AS}" STREQUAL "")
    set(startup_assembler "${AS}" -target mips-unknown-elf -march=mips3 -mfp32)
    set(wrapper_assembler "${AS}" -target mips64-unknown-elf -march=mips3)
else()
    set(startup_assembler "${LLVM_MC}" --filetype=obj --triple=mips-unknown-elf --mcpu=mips3
        --mattr=+noabicalls,-fp64)
    set(wrapper_assembler "${LLVM_MC}" --filetype=obj --triple=mips64-unknown-elf --mcpu=mips3)
endif()

function(run_checked label)
    execute_process(
        COMMAND ${ARGN}
        RESULT_VARIABLE status
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed\n${stdout}\n${stderr}")
    endif()
endfunction()

set(functions "${OUTPUT}.functions.o")
set(memory "${OUTPUT}.memory.o")
set(pairs "${OUTPUT}.pairs.o")
set(mips1_float "${OUTPUT}.mips1-float.o")
set(start "${OUTPUT}.start.o")
set(elf32 "${OUTPUT}.elf32")
set(image "${OUTPUT}.bin")
set(wrapper_source "${OUTPUT}.wrapper.s")
set(wrapper_object "${OUTPUT}.wrapper.o")
set(elf64 "${OUTPUT}.elf64")

run_checked(cross-functions "${CC}" -c -O2 -mprofile=vr4300-o32
            "${SOURCE}" -o "${functions}")
run_checked(cross-memory "${CC}" -c -O2 -mprofile=vr4300-o32
            "${MEMORY_SOURCE}" -o "${memory}")
run_checked(cross-mips1-pairs "${CC}" -c -O2 -mprofile=r3000-o32
            "${PAIR_SOURCE}" -o "${pairs}")
run_checked(cross-mips1-float "${CC}" -c -O2 -mprofile=r3000-o32
            "${MIPS1_FLOAT_SOURCE}" -o "${mips1_float}")
# MIPS I objects are FP32 with odd single-precision registers; the MIPS III
# startup must carry a 32-bit FPU tag to link with them and with the FPXX
# VR4300 objects alike.
run_checked(startup ${startup_assembler} "${STARTUP}" -o "${start}")
run_checked(link-elf32 "${LLD}" -m elf32btsmip -T "${LINKER}"
            "${start}" "${functions}" "${memory}" "${pairs}"
            "${mips1_float}" -o "${elf32}")
run_checked(flatten-image "${LLVM_OBJCOPY}" -O binary "${elf32}" "${image}")

# Malta's 64-bit firmware preserves a 64-bit ELF entry address. The wrapper
# only transports the already-relocated ELF32 image into sign-extended KSEG0;
# every instruction under test remains the exact Cross o32 output.
file(TO_CMAKE_PATH "${image}" IMAGE)
configure_file("${WRAPPER_TEMPLATE}" "${wrapper_source}" @ONLY)
run_checked(wrapper ${wrapper_assembler} "${wrapper_source}" -o "${wrapper_object}")
run_checked(link-wrapper "${LLD}" -m elf64btsmip -T "${WRAPPER_LINKER}"
            "${wrapper_object}" -o "${elf64}")

execute_process(
    COMMAND "${QEMU}" -M malta -cpu R4000 -m 64M -bios none
            -kernel "${elf64}" -display none
            -serial none -serial none -serial stdio -monitor none
            -no-reboot -semihosting
    RESULT_VARIABLE qemu_status
    OUTPUT_VARIABLE qemu_stdout
    ERROR_VARIABLE qemu_stderr
    TIMEOUT 15)
if(NOT qemu_status EQUAL 0 OR NOT qemu_stdout MATCHES "(^|[\r\n])P[\r\n]")
    message(FATAL_ERROR
        "R4000 execution did not report success (status ${qemu_status})\n${qemu_stdout}\n${qemu_stderr}")
endif()
