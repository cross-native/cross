# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
if(ARCH STREQUAL "x86_64")
    set(flags -target x86_64-unknown-linux-gnu -mabi=sysv_abi)
    set(tail "jmp[q]?[	 ]+")
    set(call "call[q]?[	 ]+")
    set(frame "[	 ](push|pop)|%rsp")
else()
    set(flags -target ${TARGET} -march=vr4300 -mabi=o32)
    set(tail "[	 ]j[	 ]+")
    set(call "[	 ]jal[	 ]+")
    set(frame "[	 ](addiu|sw|lw)[^
]*\\$sp")
endif()
foreach(mode optimize-sibling-calls no-optimize-sibling-calls)
    execute_process(COMMAND "${CC}" ${flags} -O2 -fno-eval-calls -f${mode} -S
        "${CMAKE_CURRENT_LIST_DIR}/shared.x" -o "${OUTPUT}-${mode}.s"
        COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}-${mode}.s" assembly)
    foreach(pair "guarded_notice,record_notice" "guarded_value,scale_code"
                 "ignored_value,scale_code" "crowded_value,sum_codes"
                 "guarded_drop,store_code" "dropped_record,record_code")
        string(REPLACE "," ";" pair "${pair}")
        list(GET pair 0 caller)
        list(GET pair 1 callee)
        string(FIND "${assembly}" "\n${caller}:\n" start)
        string(SUBSTRING "${assembly}" ${start} -1 rest)
        string(FIND "${rest}" "\n.size ${caller}," end)
        string(SUBSTRING "${rest}" 0 ${end} body)
        if(NOT body)
            message(FATAL_ERROR "missing ${caller}")
        endif()
        if(mode STREQUAL "optimize-sibling-calls" AND caller MATCHES "^guarded_")
            if(NOT body MATCHES "${tail}${callee}" OR body MATCHES "${call}${callee}" OR
               body MATCHES "${frame}")
                message(FATAL_ERROR "${ARCH} ${caller} needs a frameless sibling call\n${body}")
            endif()
        elseif(NOT body MATCHES "${call}${callee}" OR body MATCHES "${tail}${callee}")
            message(FATAL_ERROR "${ARCH} ${caller} must retain an ordinary call (${mode})\n${body}")
        endif()
    endforeach()
endforeach()
