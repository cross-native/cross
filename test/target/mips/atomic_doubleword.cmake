# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
set(SOURCE "${ROOT}/target/mips/atomic_doubleword.x")
set(STARTUP "${ROOT}/support/mips_entry_start.s")
set(EXPECTED P)
set(MIPS_CPUS vr4300)
set(base "${OUTPUT}")
file(MAKE_DIRECTORY "${base}")
execute_process(COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 -mno-llsc "${SOURCE}" -o "${base}/off.s"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(status EQUAL 0 OR NOT error MATCHES "has no runtime-free atomic operation for u64")
    message(FATAL_ERROR "expected a disabled LL/SC diagnostic: ${error}")
endif()
file(WRITE "${base}/packed.x" [=[
struct packet [[packed]] { u8 tag; u64 [[atomic]] count; };
global u64 get(struct packet *p) { return p->count; }
]=])
execute_process(COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 "${base}/packed.x" -o "${base}/packed.s"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status EQUAL 1 OR NOT error MATCHES "packed[.]x:2:[0-9]+: error: .*under-aligned")
    message(FATAL_ERROR "expected a packed atomic diagnostic: ${error}")
endif()
foreach(level O0 O2)
    set(CC_FLAGS "-${level}")
    set(OUTPUT "${base}/${level}")
    execute_process(COMMAND "${CC}" -S ${CC_FLAGS} -mprofile=vr4300-o32 "${SOURCE}" -o "${OUTPUT}.s"
        COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}.s" code)
    foreach(op ld sd lld scd sync)
        if(NOT code MATCHES "[\t ]${op}[\t \n]")
            message(FATAL_ERROR "missing ${op} in ${code}")
        endif()
    endforeach()
    include("${CMAKE_CURRENT_LIST_DIR}/../../language/semantics/mips.cmake")
endforeach()
