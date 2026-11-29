# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(compile label)
    execute_process(COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 ${ARGN}
                    "${SOURCE}" -o "${OUTPUT}-${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stdout}\n${stderr}")
    endif()

    file(READ "${OUTPUT}-${label}.s" assembly)
    string(FIND "${assembly}" "\nmarked_offset:\n" start)
    string(FIND "${assembly}" "\n.end marked_offset\n" end)
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "${label}: missing marked_offset")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} body)
    set(body "${body}" PARENT_SCOPE)
endfunction()

compile(cleanup)
if(body MATCHES "\t(xor|sltiu)\t" OR
   NOT body MATCHES "\t(bne|beq)l?\t[$][a-z0-9]+,[$](a[0-3]|[stv][0-9]+),")
    message(FATAL_ERROR "Counter comparison did not branch directly\n${body}")
endif()

compile(no-cleanup -fno-tree-cfg-cleanup)
if(NOT body MATCHES "\txor\t" OR NOT body MATCHES "\tsltiu\t")
    message(FATAL_ERROR "Counter comparison did not materialize its result\n${body}")
endif()
