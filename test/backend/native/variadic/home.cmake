# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
find_program(DWARFDUMP NAMES llvm-dwarfdump REQUIRED)

function(run_checked)
    execute_process(COMMAND ${ARGN}
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "command failed (${status})\n${stderr}")
    endif()
    set(stdout "${stdout}" PARENT_SCOPE)
endfunction()

set(flags -O2 -fno-omit-frame-pointer "--model=${MODEL}" -c "${SOURCE}")
run_checked("${CC}" -target x86_64-unknown-linux-gnu -fasynchronous-unwind-tables
            ${flags} -o "${OUTPUT}/elf.o")
run_checked("${DWARFDUMP}" --eh-frame "${OUTPUT}/elf.o")
foreach(pattern "DW_CFA_offset: RIP -24" "DW_CFA_offset: RIP -8200"
                "DW_CFA_restore: RIP" "DW_CFA_def_cfa: R11 [+]8192")
    if(NOT stdout MATCHES "${pattern}")
        message(FATAL_ERROR "unexpected unwind rule for the variadic home\n${stdout}")
    endif()
endforeach()

run_checked("${CC}" -target x86_64-w64-windows-gnu -fno-unwind-tables
            -fno-asynchronous-unwind-tables ${flags} -o "${OUTPUT}/coff.o")
execute_process(COMMAND "${CC}" -target x86_64-w64-windows-gnu
    -fasynchronous-unwind-tables ${flags} -o "${OUTPUT}/seh.o"
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(NOT status EQUAL 1 OR NOT stderr MATCHES "Win64 unwind cannot describe a return address relocated")
    message(FATAL_ERROR "unrepresentable SEH frame was not diagnosed\n${stderr}")
endif()
