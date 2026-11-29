# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# In shared_epilogue.x, both functions return through their own copies of
# the epilogue, or without a frame, at -O2: the last return of shared_exits
# reloads $ra before its result move, so no shared epilogue remains. At -Os
# both share one.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(epilogues result level profile symbol)
    set(output "${OUTPUT}-${profile}-${level}.s")
    execute_process(COMMAND "${CC}" -S -fno-eval-calls -${level} -mprofile=${profile}
                            "${SOURCE}" -o "${output}"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${profile} -${level} failed to compile\n${stdout}\n${stderr}")
    endif()
    file(READ "${output}" assembly)
    string(REGEX MATCH "\n${symbol}:[^;]*\\.end ${symbol}\n" body "${assembly}")
    if(body STREQUAL "")
        message(FATAL_ERROR "${profile} -${level}: no ${symbol}")
    endif()
    string(REGEX MATCHALL "\n[.A-Za-z0-9_]*\\.return:" labels "${body}")
    list(LENGTH labels count)
    set(${result} ${count} PARENT_SCOPE)
endfunction()

foreach(profile n64 vr4300-o32 r3000-o32)
    foreach(case "O2;early_or_call;0" "O2;shared_exits;0" "Os;early_or_call;1" "Os;shared_exits;1")
        list(GET case 0 level)
        list(GET case 1 symbol)
        list(GET case 2 expected)
        epilogues(count ${level} ${profile} ${symbol})
        if(NOT count EQUAL expected)
            message(FATAL_ERROR
                "${profile} -${level}: ${symbol} has ${count} shared epilogues, expected ${expected}")
        endif()
    endforeach()
endforeach()
