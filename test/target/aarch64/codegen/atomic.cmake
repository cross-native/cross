# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
separate_arguments(flags NATIVE_COMMAND "${FLAGS}")
run_checked(assembly "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${flags}
            -S "${SOURCE}" -o "${OUTPUT}/program.s")
file(READ "${OUTPUT}/program.s" assembly)
foreach(mnemonic ldar ldarb ldarh stlr stlrb stlrh ldxr stxr ldaxr stlxr clrex)
    if(NOT assembly MATCHES "[\t]${mnemonic}[ \n]")
        message(FATAL_ERROR "missing atomic instruction ${mnemonic}")
    endif()
endforeach()
if(NOT assembly MATCHES "dmb ishld" OR NOT assembly MATCHES "dmb ish\n")
    message(FATAL_ERROR "missing acquire or full memory barrier")
endif()
# No allocator traffic may appear between each exclusive load and store.
# Check linearly to avoid matching across multiple retry regions.
string(REPLACE "\n" ";" lines "${assembly}")
set(exclusive FALSE)
foreach(line IN LISTS lines)
    if(line MATCHES "^[\t]ld(axr|xr)")
        set(exclusive TRUE)
    elseif(line MATCHES "^[\t]st(lxr|xr)")
        set(exclusive FALSE)
    elseif(exclusive AND line MATCHES "^[\t](ldr|str|ldur|stur)")
        message(FATAL_ERROR "memory traffic in exclusive region: ${line}")
    endif()
endforeach()
