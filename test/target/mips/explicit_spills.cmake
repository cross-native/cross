# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

foreach(mode scheduled original)
    set(flags "")
    if(mode STREQUAL original)
        set(flags -fno-schedule-insns2)
    endif()
    execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls
        -fno-spill-to-registers -mprofile=vr4300-o32 ${flags}
        --print-machine-after=materialize-slot-operands,forward-spill-loads,split-local-spills "${SOURCE}" -o "${OUTPUT}.${mode}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${mode}: ${stdout}${stderr}")
    endif()
    file(WRITE "${OUTPUT}.${mode}.mir" "${stdout}${stderr}")
endforeach()

execute_process(COMMAND "${CC}" -S -O0 -fno-register-allocation -fno-eval-calls
    -mprofile=r3000-o32 --print-machine-after=bundle-fixed-delay-slots
    "${SOURCE}" -o "${OUTPUT}.frame.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "frame-resident values: ${stdout}${stderr}")
endif()
file(WRITE "${OUTPUT}.frame.mir" "${stdout}${stderr}")
execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/explicit_spills_check.py" "${OUTPUT}"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${stdout}${stderr}")
endif()
