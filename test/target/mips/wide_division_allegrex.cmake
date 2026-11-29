# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")
function(run_checked)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${ARGN} failed (${status})\n${out}${err}")
    endif()
endfunction()
if(ENDIAN STREQUAL "b")
    # PSP emulation is little endian; still check the big-endian expansion.
    run_checked("${CC}" -target mips-unknown-elf -march=allegrex -mabi=o32 ${OPT_LEVEL}
                -fno-eval-calls ${CC_FLAGS} -c "${SOURCE}" -o "${OUTPUT}/program.o")
    return()
endif()
run_checked("${CC}" -mprofile=psp-allegrex ${OPT_LEVEL} -fno-eval-calls
            -c "${SOURCE}" -o "${OUTPUT}/program.o")
if(NOT PPSSPP OR NOT EXISTS "${PPSSPP}")
    find_program(PPSSPP_DISCOVERED NAMES PPSSPPHeadless PPSSPPHeadless.exe)
    set(PPSSPP "${PPSSPP_DISCOVERED}")
endif()
if(NOT PPSSPP OR NOT EXISTS "${PPSSPP}")
    message(STATUS "skipping PSP runtime test: PPSSPPHeadless is required")
    return()
endif()
find_program(LLVM_MC NAMES llvm-mc REQUIRED)
find_program(LLVM_OBJCOPY NAMES llvm-objcopy REQUIRED)
set(psp "${CMAKE_CURRENT_LIST_DIR}/psp")
run_checked("${CC}" -mprofile=psp-allegrex ${OPT_LEVEL} -c "${psp}/wide_division.x"
            -o "${OUTPUT}/start.o")
# Leave room for the O0 reference and its stack-based wide operations.
file(READ "${psp}/module_info.s" metadata)
file(READ "${psp}/link.ld" linker)
string(REPLACE "0x0881" "0x0884" metadata "${metadata}")
string(REPLACE "0x0881" "0x0884" linker "${linker}")
file(WRITE "${OUTPUT}/metadata.s" "${metadata}")
file(WRITE "${OUTPUT}/link.ld" "${linker}")
run_checked("${LLVM_MC}" --filetype=obj --triple=mipsel-unknown-elf --mcpu=mips2
            "${OUTPUT}/metadata.s" -o "${OUTPUT}/metadata.o")
run_checked("${LLVM_OBJCOPY}" --dump-section=.rodata.sceModuleInfo=${OUTPUT}/metadata.bin
            "${OUTPUT}/metadata.o")
run_checked("${LD}" -m elf32ltsmip -T "${OUTPUT}/link.ld" "${OUTPUT}/start.o"
            "${OUTPUT}/program.o" --format=binary "${OUTPUT}/metadata.bin" -o "${OUTPUT}/program.elf")
execute_process(COMMAND "${PPSSPP}" --graphics=software --timeout=10 -i -l
                        --root "${OUTPUT}" "${OUTPUT}/program.elf"
                TIMEOUT 60 RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
set(log "${out}\n${err}")
file(WRITE "${OUTPUT}/ppsspp.log" "${log}")
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Allegrex runtime failed (${status})\n${log}")
endif()
foreach(expect "Loadable Segment Copied to 08804000"
               "Importing Module LoadExecForUser"
               "sceKernel\\]?: ([^ \n]+ )?sceKernelExitGame")
    if(NOT log MATCHES "${expect}")
        message(FATAL_ERROR "Allegrex runtime did not report '${expect}'\n${log}")
    endif()
endforeach()
