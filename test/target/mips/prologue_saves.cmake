# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
get_filename_component(directory "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${directory}")

# The instructions of `symbol` up to its first branch.
function(head text symbol variable)
    string(FIND "${text}" "\n${symbol}:\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "missing ${symbol}")
    endif()
    math(EXPR start "${start} + 1")
    string(SUBSTRING "${text}" ${start} -1 tail)
    string(REPLACE "\n" ";" lines "${tail}")
    set(result "")
    foreach(line IN LISTS lines)
        string(APPEND result "${line}\n")
        if(line MATCHES "^\t(b[a-z0-9]*|j|jal|jalr|jr)\t")
            break()
        endif()
    endforeach()
    set(${variable} "${result}" PARENT_SCOPE)
endfunction()

set(save "\ts[wd](c1)?\t\\$[a-z0-9]+,[0-9]+\\(\\$(sp|29)\\)\n")
foreach(profile vr4300-o32 r3000-o32 n64 mips64-n64)
    foreach(mode on off)
        set(flags "")
        if(mode STREQUAL off)
            set(flags -fno-schedule-insns2)
        endif()
        set(path "${OUTPUT}.${profile}.${mode}.s")
        execute_process(COMMAND "${CC}" -O2 -fno-eval-calls -mprofile=${profile}
                                ${flags} -S "${SOURCE}" -o "${path}"
                        RESULT_VARIABLE status ERROR_VARIABLE error)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "${profile} ${mode}: ${error}")
        endif()
        file(READ "${path}" text)
        string(REGEX REPLACE "\n(\\.cfi|\\.loc|\\.Lcross)[^\n]*" "" text "${text}")
        # Each function's first load: a field of an argument, a global, and
        # a floating field compared with an argument.
        foreach(entry "deliver|\tl[wd]\t\\$[a-z0-9]+,0\\(\\$[a-z0-9]+\\)\n"
                      "deliver_enabled|\tl[wd]\t\\$[a-z0-9]+,%lo\\(enabled\\)\\(\\$[a-z0-9]+\\)\n"
                      "weigh|\tlwc1\t\\$f[0-9]+,[0-9]+\\(\\$[a-z0-9]+\\)\n")
            string(REPLACE "|" ";" fields "${entry}")
            list(GET fields 0 symbol)
            list(GET fields 1 load)
            head("${text}" ${symbol} body)
            if(NOT body MATCHES "${load}")
                message(FATAL_ERROR "${profile} ${mode}: ${symbol} lost its first load\n${body}")
            endif()
            if(mode STREQUAL on)
                # A transfer of an independent argument can also fill the load
                # latency, which leaves the save free for the branch's slot.
                if(NOT body MATCHES "${load}(\t(d?mtc1|move)\t[^\n]*\n|${save})")
                    message(FATAL_ERROR
                        "${profile}: no save or argument transfer separates ${symbol}'s first load from its reader\n${body}")
                endif()
            elseif(body MATCHES "${load}([^\n]*\n)*${save}")
                message(FATAL_ERROR
                    "${profile}: -fno-schedule-insns2 moved a save of ${symbol} past its first load\n${body}")
            endif()
        endforeach()
        if(profile STREQUAL r3000-o32 AND mode STREQUAL on)
            head("${text}" deliver body)
            if(body MATCHES "\tlw\t[^\n]*\n\tnop\n")
                message(FATAL_ERROR "r3000-o32: a load delay NOP stayed where a save fits\n${body}")
            endif()
        endif()
    endforeach()
endforeach()

# With a frame pointer, the saves that follow the frame's base move run in
# the block, each before the instruction that writes its register.
set(path "${OUTPUT}.r3000-o32.frame.s")
execute_process(COMMAND "${CC}" -O2 -fno-eval-calls -mprofile=r3000-o32
                        -fno-ipa-ra -fno-omit-frame-pointer -S "${SOURCE}" -o "${path}"
                RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "r3000-o32 frame: ${error}")
endif()
file(READ "${path}" text)
string(REGEX REPLACE "\n(\\.cfi|\\.loc|\\.Lcross)[^\n]*" "" text "${text}")
head("${text}" deliver body)
if(NOT body MATCHES "\tmove\t\\$fp,\\$sp\n\tsw\t\\$(s[0-8]),[0-9]+\\(\\$fp\\)\n\tmove\t\\$")
    message(FATAL_ERROR "r3000-o32: a save based on the frame pointer did not move into the block\n${body}")
endif()
string(REGEX MATCH "\tsw\t\\$(s[0-8]),[0-9]+\\(\\$fp\\)\n\tmove\t\\$([a-z0-9]+)," pair "${body}")
if(NOT CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_2)
    message(FATAL_ERROR "r3000-o32: the save does not precede the copy into its register\n${body}")
endif()
