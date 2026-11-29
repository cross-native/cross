# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

get_filename_component(test_dir "${SOURCE}" DIRECTORY)
foreach(mode free frame)
    set(flags "")
    if(mode STREQUAL frame)
        list(APPEND flags -fno-omit-frame-pointer)
    endif()
    execute_process(COMMAND "${CC}" -S -O2 -mprofile=n64 -fno-eval-calls
        "-fprofile-sample-use=${test_dir}/motion_budget.prof" ${flags}
        "${SOURCE}" -o "${OUTPUT}-${mode}.s"
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${mode} compilation failed\n${stderr}")
    endif()
endforeach()

function(body mode symbol variable)
    file(READ "${OUTPUT}-${mode}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "missing ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".end ${symbol}" length)
    string(SUBSTRING "${tail}" 0 ${length} text)
    set(${variable} "${text}" PARENT_SCOPE)
endfunction()

# The widest backward branch range is this source's only loop. Include
# its delay slot, which can contain a load on the loop's next pass.
function(loop text variable)
    string(REPLACE "\n" ";" lines "${text}")
    set(labels "")
    set(positions "")
    set(best 0)
    set(index 0)
    foreach(line IN LISTS lines)
        if(line MATCHES "^([^ \t:]+):$")
            list(APPEND labels "${CMAKE_MATCH_1}")
            list(APPEND positions ${index})
        elseif(line MATCHES "^\tb[a-z]*\t.*[\t,]([^, \t]+)$")
            list(FIND labels "${CMAKE_MATCH_1}" found)
            if(NOT found EQUAL -1)
                list(GET positions ${found} start)
                math(EXPR length "${index} - ${start} + 2")
                if(length GREATER best)
                    set(best ${length})
                    list(SUBLIST lines ${start} ${length} range)
                endif()
            endif()
        endif()
        math(EXPR index "${index} + 1")
    endforeach()
    if(best EQUAL 0)
        message(FATAL_ERROR "no loop in\n${text}")
    endif()
    string(REPLACE ";" "\n" text "${range}")
    set(${variable} "${text}" PARENT_SCOPE)
endfunction()

body(free pressure_scan free_body)
body(frame pressure_scan frame_body)
loop("${free_body}" free_loop)
loop("${frame_body}" frame_loop)
set(pointer_read "\tlw\t[^\n]*,4\\([$]a0\\)")
if(free_loop MATCHES "${pointer_read}" OR
   NOT frame_loop MATCHES "${pointer_read}" OR
   NOT free_body MATCHES "${pointer_read}" OR
   NOT free_body MATCHES "[$]fp")
    message(FATAL_ERROR
        "free fp did not make room for the pointer, or a frame pointer was counted as free\n"
        "free:\n${free_body}\nframe:\n${frame_body}")
endif()

# Only the per-pass input needs a spill around observe. Hoisting -1 used
# to displace another held value and introduce a second store/reload pair.
body(free retain_state retained)
string(REGEX MATCHALL "\t(lw|sw)\t[$][vat][0-9]+,[0-9]+\\([$]sp\\)" accesses "${retained}")
list(LENGTH accesses count)
if(NOT count EQUAL 2)
    message(FATAL_ERROR "constant motion displaced retained state (${count} accesses)\n${retained}")
endif()

# Rejecting a cheap constant must preserve a useful multi-instruction one.
body(free retain_mask masked)
loop("${masked}" masked_loop)
set(mask_completion "\t(li\t[^\n]*,324508639|ori\t[^\n]*,39903)\n")
if(NOT masked MATCHES "${mask_completion}" OR masked_loop MATCHES "${mask_completion}")
    message(FATAL_ERROR "useful wide constant returned to the loop\n${masked}")
endif()
string(REGEX MATCHALL "\t(lw|sw)\t[$][vat][0-9]+,[0-9]+\\([$]sp\\)" accesses "${masked}")
list(LENGTH accesses count)
if(NOT count EQUAL 2)
    message(FATAL_ERROR "cheap hoist displaced retained mask state\n${masked}")
endif()

# The extra local color does not spend the call-placement headroom on
# another cheap invariant that remains live across every call.
body(free call_budget called)
loop("${called}" called_loop)
if(NOT called_loop MATCHES "\tsrl\t[^\n]*,2\n")
    message(FATAL_ERROR "call headroom admitted another cheap invariant\n${called}")
endif()
