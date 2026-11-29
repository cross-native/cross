# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The loops of test/target/mips/latch_loads.x read no loaded register in
# the instruction after its load at -O2 on the VR4300 and the R3000, where
# their latches join their bodies; without -fschedule-insns a latch stays
# apart, so `widen` reads its halfword at once.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(body label function variable)
    file(READ "${OUTPUT}-${label}.s" assembly)
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.end ${function}\n" end)
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "${label}: no function ${function}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    set(${variable} "${text}" PARENT_SCOPE)
endfunction()

# Whether a load's next instruction names the register it loads.
function(waits text variable)
    string(REPLACE "\n" ";" lines "${text}")
    set(loaded "")
    set(found FALSE)
    foreach(line IN LISTS lines)
        if(NOT line MATCHES "^\t[a-z]")
            continue()
        endif()
        if(NOT loaded STREQUAL "")
            string(FIND "${line}" "$${loaded}" named)
            if(NOT named EQUAL -1)
                set(found TRUE)
            endif()
        endif()
        set(loaded "")
        if(line MATCHES "^\tl[hw]\t[$]([a-z0-9]+),")
            set(loaded "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    set(${variable} ${found} PARENT_SCOPE)
endfunction()

foreach(setting "vr4300|-O2|-mprofile=vr4300-o32" "r3000|-O2|-mprofile=r3000-o32"
                "unscheduled|-O2|-fno-schedule-insns|-mprofile=vr4300-o32")
    string(REPLACE "|" ";" fields "${setting}")
    list(GET fields 0 label)
    list(SUBLIST fields 1 -1 flags)
    execute_process(COMMAND "${CC}" -S ${flags} "${SOURCE}" -o "${OUTPUT}-${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stdout}\n${stderr}")
    endif()
    foreach(function widen accumulate)
        body(${label} ${function} text)
        waits("${text}" waiting)
        if(label STREQUAL "unscheduled")
            if(function STREQUAL "widen" AND NOT waiting)
                message(FATAL_ERROR "unscheduled: ${function} joined its latch\n${text}")
            endif()
        elseif(waiting)
            message(FATAL_ERROR "${label}: ${function} waits for a load\n${text}")
        endif()
    endforeach()
endforeach()
