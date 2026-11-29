# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The saves of word_saves.x: under vr4300-o32 and the n64 profile, whose base
# ABI preserves the low words of the s-registers, `saver` and `test_entry`
# save them with sw; under vr4300-x64, whose ABI preserves doublewords, both
# save them with sd.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

function(body profile symbol result)
    execute_process(COMMAND "${CC}" -S -O2 -mprofile=${profile} "${SOURCE}"
                            -o "${OUTPUT}.${profile}.s"
                    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${profile}: cc failed\n${out}${err}")
    endif()
    file(READ "${OUTPUT}.${profile}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${profile}: no function ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" "\n.end ${symbol}" length)
    string(SUBSTRING "${tail}" 0 ${length} text)
    set(${result} "${text}" PARENT_SCOPE)
endfunction()

foreach(profile vr4300-o32 n64)
    foreach(symbol saver test_entry)
        body(${profile} ${symbol} text)
        if(NOT text MATCHES "\n\tsw\t[$]s[0-7],[0-9]+[(][$]sp[)]" OR
           text MATCHES "\n\tsd\t[$](s[0-7]|fp),[0-9]+[(][$]sp[)]")
            message(FATAL_ERROR "${profile}: ${symbol} does not save words\n${text}")
        endif()
    endforeach()
endforeach()
foreach(symbol saver test_entry)
    body(vr4300-x64 ${symbol} text)
    if(NOT text MATCHES "\n\tsd\t[$]s[0-7],[0-9]+[(][$]sp[)]" OR
       text MATCHES "\n\tsw\t[$]s[0-7],[0-9]+[(][$]sp[)]")
        message(FATAL_ERROR "vr4300-x64: ${symbol} does not save doublewords\n${text}")
    endif()
endforeach()
