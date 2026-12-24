# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(compile label)
    execute_process(COMMAND "${CC}" -O2 -S -target "${TARGET}" -march=vr4300 -mabi=o32
                            ${ARGN} "${SOURCE}" -o -
        RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stderr}")
    endif()
    string(FIND "${assembly}" "\ncopy_run:\n" start)
    string(FIND "${assembly}" "\n.end copy_run" end)
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    set(text "${text}" PARENT_SCOPE)
endfunction()

foreach(mode whole split)
    set(flags)
    if(mode STREQUAL "split")
        set(flags -DSPLIT_LATCH)
    endif()
    compile(${mode} ${flags})
    if(NOT text MATCHES "\taddiu\t[^\n]*,8\n(\t[^\n]*\n)*\tsdl\t[^\n]*,-[18][(]" OR
       text MATCHES "\tldr\t[^\n]*\n\tsdl\t")
        message(FATAL_ERROR "${TARGET} ${mode} did not retain the rebased merge gap\n${text}")
    endif()
endforeach()
compile(disabled -fno-schedule-insns2)
if(NOT text MATCHES "\tldr\t[^\n]*\n\tsdl\t")
    message(FATAL_ERROR "${TARGET} did not preserve the unscheduled sequence\n${text}")
endif()
