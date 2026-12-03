# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE STARTUP OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
if(NOT DEFINED EXPECTED)
    set(EXPECTED "111")
endif()
if(NOT DEFINED RUNTIME_TIMEOUT)
    set(RUNTIME_TIMEOUT 15)
endif()
find_program(LLVM_MC NAMES llvm-mc)
find_program(LLVM_OBJCOPY NAMES llvm-objcopy)
include("${CMAKE_CURRENT_LIST_DIR}/../../support/mips_linker.cmake")
find_program(QEMU_B NAMES qemu-system-mips64)
find_program(QEMU_L NAMES qemu-system-mips64el)
if(NOT LLVM_MC OR NOT LLVM_OBJCOPY OR NOT LLD)
    message(STATUS "skipping MIPS semantic test: LLVM/QEMU tools are required")
    return()
endif()
# An optional C unit, compiled by Clang, is the independent reference of an
# interoperation test.
if(DEFINED REFERENCE_C AND NOT "${REFERENCE_C}" STREQUAL "")
    find_program(CLANG NAMES clang)
    if(CLANG)
        execute_process(COMMAND "${CLANG}" --print-targets
            OUTPUT_VARIABLE clang_targets ERROR_QUIET)
    endif()
    if(NOT CLANG OR NOT clang_targets MATCHES "mips")
        message(STATUS "skipping MIPS semantic test: Clang with the MIPS target is required")
        return()
    endif()
endif()
# An optional C unit, compiled by GNU GCC with GCC_FLAGS, checks that its
# objects and Cross objects link and run together. In the o32 symbol table
# that GNU as writes for GCC output, sh_info counts the local FILE symbol as
# global, which LLD rejects, so unless LD names the Cross ld, such a link
# uses GNU ld.
set(gcc_unit OFF)
if(DEFINED GCC_SOURCE AND NOT "${GCC_SOURCE}" STREQUAL "")
    set(gcc_unit ON)
    find_program(GNU_GCC NAMES mips64-elf-gcc)
    if(LD)
        set(GNU_LD "${LD}")
    else()
        find_program(GNU_LD NAMES mips64-elf-ld)
    endif()
    if(NOT GNU_GCC OR NOT GNU_LD)
        message(STATUS "skipping MIPS semantic test: mips64-elf-gcc and mips64-elf-ld are required")
        return()
    endif()
endif()
get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(link_script "${ROOT}/test/target/mips/bare.ld")
if(DEFINED MIPS_LINKER AND NOT "${MIPS_LINKER}" STREQUAL "")
    set(link_script "${MIPS_LINKER}")
endif()
if(NOT DEFINED MIPS_CPUS)
    set(MIPS_CPUS vr4300 r3000)
endif()
if(NOT DEFINED MIPS_ENDIANS)
    set(MIPS_ENDIANS b l)
endif()
# The emulated CPU runs the MIPS III transport wrapper; a MIPS32 or MIPS64
# object needs a Release 2 CPU.
if(NOT DEFINED QEMU_CPU)
    set(QEMU_CPU R4000)
endif()
# CPUs whose decoder lacks the semihosting SDBBP (R5900) exit through the
# Malta reset register instead; QEMU runs with -no-reboot.
if(MIPS_RESET_EXIT)
    file(READ "${STARTUP}" startup_text)
    string(REGEX REPLACE "\\.word([ \t]+)0x7000007f"
           "lui $8,0xbf00\n        addiu $9,$0,0x42\n        sw $9,0x500($8)"
           startup_text "${startup_text}")
    file(WRITE "${OUTPUT}-reset-start.s" "${startup_text}")
    set(STARTUP "${OUTPUT}-reset-start.s")
endif()
if(MIPS_SINGLE_CASE)
    list(LENGTH MIPS_CPUS cpu_count)
    list(LENGTH MIPS_ENDIANS endian_count)
    if(NOT cpu_count EQUAL 1 OR NOT endian_count EQUAL 1)
        message(FATAL_ERROR "a partitioned MIPS test requires exactly one CPU and byte order")
    endif()
endif()
foreach(endian IN LISTS MIPS_ENDIANS)
    if(NOT endian STREQUAL b AND NOT endian STREQUAL l)
        message(FATAL_ERROR "unknown MIPS endian '${endian}' (expected b or l)")
    endif()
    if(endian STREQUAL "b")
        set(arch mips)
        set(wrapper_arch mips64)
        set(qemu ${QEMU_B})
    else()
        set(arch mipsel)
        set(wrapper_arch mips64el)
        set(qemu ${QEMU_L})
    endif()
    foreach(cpu IN LISTS MIPS_CPUS)
        set(out "${OUTPUT}-${cpu}-${endian}")
        execute_process(COMMAND "${CC}" -target ${arch}-unknown-elf -march=${cpu} -mabi=o32
            -O2 ${CC_FLAGS} -c "${SOURCE}" -o "${out}.o" RESULT_VARIABLE s)
        if(NOT s EQUAL 0)
            message(FATAL_ERROR "MIPS compile failed")
        endif()
        set(objects "${out}.o")
        # An optional second unit, compiled by its own cc invocation.
        if(DEFINED CALLEE_SOURCE AND NOT "${CALLEE_SOURCE}" STREQUAL "")
            execute_process(COMMAND "${CC}" -target ${arch}-unknown-elf -march=${cpu} -mabi=o32
                -O2 ${CC_FLAGS} ${CALLEE_FLAGS} -c "${CALLEE_SOURCE}" -o "${out}.callee.o"
                RESULT_VARIABLE s)
            if(NOT s EQUAL 0)
                message(FATAL_ERROR "MIPS callee compile failed")
            endif()
            list(APPEND objects "${out}.callee.o")
        endif()
        if(DEFINED REFERENCE_C AND NOT "${REFERENCE_C}" STREQUAL "")
            # MIPS II is the oldest ISA whose f64 accesses Clang lowers; -G0
            # keeps data out of the $gp area, which the startups do not set.
            execute_process(COMMAND "${CLANG}" --target=${arch}-unknown-elf -march=mips2
                -mabi=32 -mno-abicalls -fno-pic -G0 -ffreestanding -O2 -c "${REFERENCE_C}"
                -o "${out}.reference.o" RESULT_VARIABLE s)
            if(NOT s EQUAL 0)
                message(FATAL_ERROR "MIPS C reference compile failed")
            endif()
            list(APPEND objects "${out}.reference.o")
        endif()
        if(gcc_unit)
            string(TOUPPER "${endian}" gcc_endian)
            execute_process(COMMAND "${GNU_GCC}" -E${gcc_endian} -march=${cpu} -mabi=32
                -mno-abicalls -fno-pic -ffreestanding -O2 ${GCC_FLAGS} -c "${GCC_SOURCE}"
                -o "${out}.gcc.o" RESULT_VARIABLE s)
            if(NOT s EQUAL 0)
                message(FATAL_ERROR "MIPS GCC compile failed (${cpu}/${endian})")
            endif()
            list(APPEND objects "${out}.gcc.o")
        endif()
        # STARTUP_AS, an assembler that takes cc's target options such as the
        # Cross as, gives the startup the ABI tag of STARTUP_AS_FLAGS, which
        # linkers check against the compiled units; llvm-mc tags it o32.
        if(MIPS_RELEASE6)
            # Release 6 objects link only with Release 6 code of their level,
            # and Release 6 has its own SDBBP for the semihosting exit.
            if(cpu STREQUAL "mips32r6")
                set(release6_level mips32r6)
            else()
                set(release6_level mips64r6)
            endif()
            file(READ "${STARTUP}" startup_text)
            string(REGEX REPLACE "\\.set([ \t]+)mips3([ \t\r\n])" ".set\\1${release6_level}\\2"
                   startup_text "${startup_text}")
            string(REGEX REPLACE "\\.word([ \t]+)0x7000007f" ".word\\10x0000004e" startup_text
                   "${startup_text}")
            file(WRITE "${out}.start.s" "${startup_text}")
            execute_process(COMMAND "${LLVM_MC}" --filetype=obj --triple=${arch}-unknown-elf
                --mcpu=${release6_level} --mattr=+noabicalls "${out}.start.s"
                -o "${out}.start.o" RESULT_VARIABLE s)
        elseif(DEFINED STARTUP_AS AND NOT "${STARTUP_AS}" STREQUAL "")
            execute_process(COMMAND "${STARTUP_AS}" -target ${arch}-unknown-elf
                -march=mips3 ${STARTUP_AS_FLAGS} "${STARTUP}" -o "${out}.start.o"
                RESULT_VARIABLE s)
        else()
            if(NOT DEFINED STARTUP_CPU)
                set(STARTUP_CPU mips3)
            endif()
            execute_process(COMMAND "${LLVM_MC}" --filetype=obj --triple=${arch}-unknown-elf
                --mcpu=${STARTUP_CPU} --mattr=+noabicalls,-fp64 "${STARTUP}" -o "${out}.start.o"
                RESULT_VARIABLE s)
        endif()
        if(NOT s EQUAL 0)
            message(FATAL_ERROR "MIPS startup assembly failed (${cpu}/${endian})")
        endif()
        if(gcc_unit)
            string(TOUPPER "${endian}" link_endian)
            set(link "${GNU_LD}" -E${link_endian} -m elf32ebmip)
        else()
            set(link "${LLD}" -m elf32${endian}tsmip)
        endif()
        # LD_FLAGS: further options for the linker of the image.
        execute_process(COMMAND ${link} -T "${link_script}" ${LD_FLAGS}
            "${out}.start.o" ${objects} -o "${out}.elf32" RESULT_VARIABLE s)
        if(NOT s EQUAL 0)
            message(FATAL_ERROR "MIPS link failed")
        endif()
        execute_process(COMMAND "${LLVM_OBJCOPY}" -O binary "${out}.elf32" "${out}.bin" RESULT_VARIABLE s)
        if(NOT s EQUAL 0)
            message(FATAL_ERROR "MIPS image conversion failed (${cpu}/${endian})")
        endif()
        set(IMAGE "${out}.bin")
        configure_file("${ROOT}/test/target/mips/runtime64.s.in" "${out}.wrapper.s" @ONLY)
        execute_process(COMMAND "${LLVM_MC}" --filetype=obj --triple=${wrapper_arch}-unknown-elf
            --mcpu=mips3 "${out}.wrapper.s" -o "${out}.wrapper.o" RESULT_VARIABLE s)
        if(NOT s EQUAL 0)
            message(FATAL_ERROR "MIPS wrapper assembly failed (${cpu}/${endian})")
        endif()
        execute_process(COMMAND "${LLD}" -m elf64${endian}tsmip -T "${ROOT}/test/target/mips/bare64.ld"
            "${out}.wrapper.o" -o "${out}.elf64" RESULT_VARIABLE s)
        if(NOT s EQUAL 0)
            message(FATAL_ERROR "MIPS wrapper link failed (${cpu}/${endian})")
        endif()
        # An orphan/synthetic allocatable section in the transport wrapper can
        # overwrite the original image's NOLOAD storage. Its loadable bytes
        # must remain exactly the original payload, in either byte order.
        execute_process(COMMAND "${LLVM_OBJCOPY}" -O binary "${out}.elf64" "${out}.wrapped.bin"
            RESULT_VARIABLE s)
        if(NOT s EQUAL 0)
            message(FATAL_ERROR "MIPS wrapper image conversion failed (${cpu}/${endian})")
        endif()
        execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${out}.bin" "${out}.wrapped.bin"
            RESULT_VARIABLE s)
        if(NOT s EQUAL 0)
            message(FATAL_ERROR "MIPS wrapper changed the loadable payload (${cpu}/${endian})")
        endif()
        if(NOT qemu)
            message(STATUS "skipping MIPS ${cpu}/${endian}: QEMU unavailable")
            continue()
        endif()
        execute_process(COMMAND "${qemu}" -cpu help OUTPUT_VARIABLE qemu_cpus ERROR_QUIET)
        if(NOT qemu_cpus MATCHES "(^|[ \t\n])${QEMU_CPU}([ \t\r\n]|$)")
            message(STATUS "skipping MIPS ${cpu}/${endian}: QEMU has no ${QEMU_CPU} CPU")
            continue()
        endif()
        execute_process(COMMAND "${qemu}" -M malta -cpu ${QEMU_CPU} -m 64M -bios none
            -kernel "${out}.elf64" -display none -serial none -serial none -serial stdio
            -monitor none -no-reboot -semihosting RESULT_VARIABLE s OUTPUT_VARIABLE o
            ERROR_VARIABLE e TIMEOUT ${RUNTIME_TIMEOUT})
        string(STRIP "${o}" o)
        if(NOT s EQUAL 0 OR NOT o STREQUAL "${EXPECTED}")
            message(FATAL_ERROR "MIPS result was not ${EXPECTED}\n${o}\n${e}")
        endif()
    endforeach()
endforeach()
