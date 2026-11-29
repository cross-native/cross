# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(FLAGS "-mstrict-align -fcheck-machine-writes")
include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
# An underaligned typedef tests the explicit enable and disable independently
# of the access alignment facts attached to packed members.
file(WRITE "${OUTPUT}/forms.x" "typedef u64 byte_u64 [[aligned(1)]];\nglobal u64 read(in const byte_u64 *p) { return *p; }\n")
foreach(mode strict-align no-strict-align)
    run_checked(assembly "${CC}" -target aarch64-none-elf -O2 -m${mode}
                -S "${OUTPUT}/forms.x" -o "${OUTPUT}/${mode}.s")
    file(READ "${OUTPUT}/${mode}.s" assembly)
    if(mode STREQUAL "strict-align")
        if(NOT assembly MATCHES "ldrb" OR assembly MATCHES "ldr x")
            message(FATAL_ERROR "strict alignment did not split the wide load\n${assembly}")
        endif()
    elseif(NOT assembly MATCHES "ldr x" OR assembly MATCHES "ldrb")
        message(FATAL_ERROR "disabled strict alignment did not use the wide load\n${assembly}")
    endif()
endforeach()
