# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The early exit needs no frame and its only framed peer restores $ra once.
# The three framed paths in shared_exits use separate restores at -O2 and
# converge on one restore at -Os.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(epilogues result level profile symbol)
    set(output "${OUTPUT}-${profile}-${level}.s")
    # Count exits shared within this function before cross-function sharing.
    execute_process(COMMAND "${CC}" -S -fno-eval-calls -fno-merge-function-tails -${level} -mprofile=${profile}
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
    string(REGEX MATCHALL "\n\tl[wd]\t[$]ra,[^\n]+\n" restores "${body}")
    string(REGEX MATCHALL "\n\tjr\t[$]ra\n" returns "${body}")
    list(LENGTH restores restore_count)
    list(LENGTH returns return_count)
    set(${result} "${restore_count};${return_count}" PARENT_SCOPE)
endfunction()

foreach(profile n64 vr4300-o32 r3000-o32)
    foreach(case "O2;early_or_call;1;2" "Os;early_or_call;1;2"
                 "O2;shared_exits;3;3" "Os;shared_exits;1;1")
        list(POP_FRONT case level symbol)
        epilogues(counts ${level} ${profile} ${symbol})
        if(NOT counts STREQUAL case)
            message(FATAL_ERROR
                "${profile} -${level}: ${symbol} has ${counts} restores and returns, expected ${case}")
        endif()
    endforeach()
endforeach()

foreach(level Os Oz)
    epilogues(counts ${level} vr4300-o32 guarded_adjustment)
    if(NOT counts STREQUAL "1;1")
        message(FATAL_ERROR "-${level}: guarded_adjustment should restore its link and return once")
    endif()
    file(READ "${OUTPUT}-vr4300-o32-${level}.s" assembly)
    string(REGEX MATCH "\nguarded_adjustment:[^;]*\\.end guarded_adjustment\n" body "${assembly}")
    if(body MATCHES "\n\tb\t[^\n]+[.]return\n")
        message(FATAL_ERROR "-${level}: guarded_adjustment jumps to its sole epilogue\n${body}")
    endif()
endforeach()

# The runtime fixture also has many early exits with a value in the jump slot.
# Its equal calls stay apart, so that one more saved register does not make
# every local return too long.
execute_process(COMMAND "${CC}" -S -O2 -fno-ipa-pure-const -mprofile=vr4300-o32 "${MANY_EXITS}"
                        -o "${OUTPUT}-many.s"
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "MIPS epilogue compilation failed: ${error}")
endif()
file(READ "${OUTPUT}-many.s" assembly)
string(REGEX MATCH "\ntest_entry:\n[^@]*[.]end test_entry" body "${assembly}")
string(REGEX MATCHALL "\n\tjr\t[$]ra\n" returns "${body}")
string(REGEX MATCHALL "\n\tb\t[^\n]+[.]return\n" jumps "${body}")
list(LENGTH returns return_count)
list(LENGTH jumps jump_count)
if(return_count LESS 2 OR return_count GREATER 8 OR jump_count LESS 8)
    message(FATAL_ERROR "Expected hot local returns and shared cold exits, got ${return_count} returns and ${jump_count} jumps")
endif()
