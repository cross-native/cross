# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The frame offsets of the object pairs of stack_reuse_frames.x under each
# -fstack-reuse mode and preset: a pair shares storage when its two 64-byte
# slots have one offset in the final Machine IR.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT TARGET_FLAGS)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

separate_arguments(target_flags NATIVE_COMMAND "${TARGET_FLAGS}")

# Whether the two 64-byte locals of each function share an offset, as a list
# of "function:shared" or "function:separate".
function(pairs label flags result)
    separate_arguments(mode_flags NATIVE_COMMAND "${flags}")
    execute_process(COMMAND "${CC}" ${target_flags} ${mode_flags} -S "${SOURCE}"
                            -o "${OUTPUT}.${label}.s" --print-machine-after=final
                    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE machine)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label}: cc failed\n${out}${machine}")
    endif()
    set(found)
    foreach(function copies literals stacks)
        string(FIND "${machine}" "\nfunction ${function}\n" start)
        if(start EQUAL -1)
            message(FATAL_ERROR "${label}: no function ${function}\n${machine}")
        endif()
        string(SUBSTRING "${machine}" ${start} -1 tail)
        string(FIND "${tail}" "\nbb" end)
        string(SUBSTRING "${tail}" 0 ${end} header)
        string(REGEX MATCHALL "slot[0-9]+ local size 64 align [0-9]+ offset [0-9]+" slots "${header}")
        list(LENGTH slots count)
        if(NOT count EQUAL 2)
            message(FATAL_ERROR "${label}: ${function} has ${count} 64-byte locals\n${header}")
        endif()
        list(GET slots 0 first)
        list(GET slots 1 second)
        string(REGEX REPLACE ".* offset " "" first "${first}")
        string(REGEX REPLACE ".* offset " "" second "${second}")
        if(first EQUAL second)
            list(APPEND found "${function}:shared")
        else()
            list(APPEND found "${function}:separate")
        endif()
    endforeach()
    set(${result} "${found}" PARENT_SCOPE)
endfunction()

function(expect label flags expected)
    pairs(${label} "${flags}" found)
    if(NOT found STREQUAL expected)
        message(FATAL_ERROR "${label} (${flags}): ${found}, expected ${expected}")
    endif()
endfunction()

expect(all "-O2" "copies:shared;literals:shared;stacks:separate")
expect(named "-O2 -fstack-reuse=named_vars" "copies:shared;literals:separate;stacks:separate")
expect(none "-O2 -fstack-reuse=none" "copies:separate;literals:separate;stacks:separate")
expect(o0 "-O0" "copies:separate;literals:separate;stacks:separate")
expect(og "-Og" "copies:separate;literals:separate;stacks:separate")
expect(o0-all "-O0 -fstack-reuse=all" "copies:shared;literals:shared;stacks:separate")
