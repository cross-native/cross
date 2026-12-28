# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

# Leave more than 16 MiB of RAM between the image and the initial SP.
set(LD_FLAGS --defsym=stack_top=0x43000000)
include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
run_checked(assembly "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${flags}
            -S "${SOURCE}" -o "${OUTPUT}/program.s")
file(READ "${OUTPUT}/program.s" assembly)
if(NOT assembly MATCHES "ldur w[0-9]+, \\[x29, #-[0-9]+\\]")
    message(FATAL_ERROR "small dynamic-frame local is out of reach")
endif()
if(NOT assembly MATCHES "b.ne [^\n]*[.]probe[.]0" OR
   NOT assembly MATCHES "str xzr, \\[sp\\]")
    message(FATAL_ERROR "missing bounded probe loop for the large frame")
endif()
if(NOT assembly MATCHES "add sp, sp, #16773120\n([^\n]*[.]cfi[^\n]*\n)?[\t]add sp, sp, #[0-9]+")
    message(FATAL_ERROR "missing multi-instruction fixed frame release")
endif()
if(NOT assembly MATCHES "[\t](add|sub) x16, (sp|x29), #16773120")
    message(FATAL_ERROR "missing far frame address materialization")
endif()
if(OPT_LEVEL STREQUAL "-O2" AND NOT assembly MATCHES "ldr w[0-9]+, \\[x29, #10[0-9][0-9][0-9]\\]")
    message(FATAL_ERROR "expected a scaled displacement above the dynamic frame record")
endif()
