# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(run_checked label)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed (${status})\n${out}\n${err}")
    endif()
endfunction()

if(CODE_MODEL)
    set(model_flag "-mcmodel=${CODE_MODEL}")
endif()
run_checked(cross "${CC}" -c ${model_flag} "-mabi=${ABI}" "-${LEVEL}" "-f${SRA}" -fno-optimize-sibling-calls
    -DVECTOR -DWIDE "-D${MODE}" "${SOURCE}" -o "${OUTPUT}.o")
run_checked(clang "${CLANG}" -O2 -no-pie -DTEST_HOST "-D${MODE}" "${C_SOURCE}" "${OUTPUT}.o" -o "${OUTPUT}.exe")
run_checked(execution "${OUTPUT}.exe")
