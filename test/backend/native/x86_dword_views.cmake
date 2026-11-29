# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

execute_process(
    COMMAND "${CC}" -S -O2 -fno-eval-calls -target x86_64-unknown-linux-gnu
            "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "dword-view compilation failed\n${stderr}")
endif()
file(READ "${OUTPUT}.s" assembly)
function(function_body name)
    string(FIND "${assembly}" "\n${name}:\n" start)
    string(FIND "${assembly}" "\n.size ${name}," end)
    if(start LESS 0 OR end LESS start)
        message(FATAL_ERROR "missing ${name} body")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} body)
    set(body "${body}" PARENT_SCOPE)
endfunction()

function_body(widen_after_call)
if(body MATCHES "shrl[^\n]*\n[\t ]+movl[\t ]+%")
    message(FATAL_ERROR "dword shift already clears the high half\n${body}")
endif()
function_body(truncate_call_result)
if(NOT body MATCHES "movl[\t ]+%")
    message(FATAL_ERROR "truncated call result needs its high half cleared\n${body}")
endif()
