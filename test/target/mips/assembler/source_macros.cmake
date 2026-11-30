# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/common.cmake")
if(ASSEMBLER_TEST_SKIP)
    return()
endif()
set(source "${CMAKE_CURRENT_LIST_DIR}/source_macros.s")
foreach(mode --break --trap)
    foreach(endian -EB -EL)
        set(flags ${endian} -O2 -march=vr4300 -mtune=vr4300 -mabi=32 -mgp32
                  --fatal-warnings ${mode})
        run_checked("assemble macros" "${AS}" -target mips-unknown-elf ${flags}
                    "${source}" -o "${OUTPUT}.o")
        if(GNU_AS)
            run_checked("assemble reference" "${GNU_AS}" ${flags} "${source}" -o "${OUTPUT}.gnu.o")
            run_checked("compare objects" "${CMAKE_COMMAND}" -E compare_files "${OUTPUT}.o" "${OUTPUT}.gnu.o")
        endif()
    endforeach()
endforeach()
