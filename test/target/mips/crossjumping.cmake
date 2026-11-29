# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(setting on off)
    set(flags -O2 -mprofile=n64 -fno-eval-calls -fno-tree-tail-merge -fno-if-conversion)
    if(setting STREQUAL off)
        list(APPEND flags -fno-crossjumping)
    endif()
    execute_process(COMMAND "${CC}" -S ${flags} "${SOURCE}" -o "${OUTPUT}.${setting}.s"
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "crossjumping ${setting}: ${stderr}")
    endif()
    file(READ "${OUTPUT}.${setting}.s" assembly)
    foreach(symbol shared_tail shared_join)
        string(REGEX MATCH "${symbol}:[^;]*\\.end ${symbol}" body "${assembly}")
        string(REGEX MATCHALL "\n\t[a-z][a-z0-9.]*\t" instructions "${body}")
        list(LENGTH instructions count)
        set(${setting}_${symbol} ${count})
    endforeach()
endforeach()
foreach(symbol shared_tail shared_join)
    if(NOT on_${symbol} LESS off_${symbol})
        message(FATAL_ERROR "${symbol} did not shrink: ${on_${symbol}} / ${off_${symbol}}")
    endif()
endforeach()

# Dead block placeholders must not make the last real return duplicate its
# epilogue and then leave an unused shared epilogue after it.
foreach(setting on off)
    set(flags -O2 -g -mprofile=mips64-n64 -ffp-contract=off)
    if(setting STREQUAL off)
        list(APPEND flags -fno-crossjumping)
    endif()
    execute_process(COMMAND "${CC}" -S ${flags} "${FORMS_SOURCE}"
        -o "${OUTPUT}.forms.${setting}.s" RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "forms ${setting}: ${stderr}")
    endif()
    file(READ "${OUTPUT}.forms.${setting}.s" assembly)
    string(REGEX MATCH "forms_entry:[^;]*\\.end forms_entry" body "${assembly}")
    string(REGEX MATCHALL "\n\t[a-z][a-z0-9.]*\t" instructions "${body}")
    list(LENGTH instructions ${setting}_forms_count)
endforeach()
if(on_forms_count GREATER off_forms_count)
    message(FATAL_ERROR "crossjumping leaves an unused epilogue: ${on_forms_count} / ${off_forms_count}")
endif()
