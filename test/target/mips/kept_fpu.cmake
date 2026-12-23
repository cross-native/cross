# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Which functions of kept_fpu.x save floating registers: the handler whose
# callees use the FPU, but neither the other one nor their caller.
execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls -mprofile=vr4300-o32
        --model=${CMAKE_CURRENT_LIST_DIR}/kept_fpu.xm "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
file(READ "${OUTPUT}.s" assembly)
foreach(function plain_handler float_handler interrupted)
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.end ${function}\n" end)
    math(EXPR length "${end} - ${start}")
    if(start LESS 0 OR length LESS 0)
        message(FATAL_ERROR "missing ${function}")
    endif()
    string(SUBSTRING "${assembly}" ${start} ${length} body)
    set(saves OFF)
    if(body MATCHES "\ts[wd]c1\t[^\n]*[(][$]sp[)]")
        set(saves ON)
    endif()
    set(expected OFF)
    if(function STREQUAL "float_handler")
        set(expected ON)
    endif()
    if(NOT saves STREQUAL expected)
        message(FATAL_ERROR "${function} saves floating registers: ${saves}\n${body}")
    endif()
endforeach()
