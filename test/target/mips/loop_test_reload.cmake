# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(compile_variant mode)
    execute_process(
        COMMAND "${CC}" -mprofile=vr4300-o32 -O2 ${ARGN}
                -S "${SOURCE}" -o "${OUTPUT}-${mode}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${mode} compilation failed\n${errors}")
    endif()
    file(READ "${OUTPUT}-${mode}.s" assembly)
    set("${mode}" "${assembly}" PARENT_SCOPE)
endfunction()

function(expect_loads mode name op count)
    string(FIND "${${mode}}" ".ent ${name}\n" begin)
    string(FIND "${${mode}}" ".end ${name}\n" end)
    if(begin LESS 0 OR end LESS begin)
        message(FATAL_ERROR "${name} missing from the ${mode} compilation")
    endif()
    math(EXPR length "${end} - ${begin}")
    string(SUBSTRING "${${mode}}" ${begin} ${length} body)
    string(REGEX MATCHALL "\n\t${op}\t[^\n]*" loads "${body}")
    list(LENGTH loads found)
    if(NOT found EQUAL count)
        message(FATAL_ERROR "${name} has ${found} ${op} instructions in ${mode}, expected ${count}\n${body}")
    endif()
    set("${name}_${mode}" "${body}" PARENT_SCOPE)
endfunction()

compile_variant(rotated)
compile_variant(unrotated -fno-tree-loop-rotate)
expect_loads(rotated stamp_rows lhu 2)
expect_loads(unrotated stamp_rows lhu 1)
expect_loads(rotated count_steps lw 2)
expect_loads(rotated direct_steps lw 1)
expect_loads(unrotated direct_steps lw 1)

# The aliasing store must precede the reload, and the compare must
# read the reloaded register. On VR4300 the increment can cover the
# load interlock or occupy the branch slot. A filled slot saves the
# same issue cycle as placing the increment before the compare.
set(reload "\n\tsw\t[^\n]*\n([^\t\n][^\n]*\n)*\tlw\t([$][a-z0-9]+),[^\n]*\n")
set(compare "\tsltu\t[^,\n]*,([$][a-z0-9]+),[^\n]*\n")
set(increment "\taddiu\t[^\n]*\n")
if(count_steps_rotated MATCHES "${reload}${increment}${compare}" AND
    CMAKE_MATCH_2 STREQUAL CMAKE_MATCH_3)
    set(valid_schedule TRUE)
elseif(count_steps_rotated MATCHES "${reload}${compare}\tbne\t[^\n]*\n${increment}" AND
    CMAKE_MATCH_2 STREQUAL CMAKE_MATCH_3)
    set(valid_schedule TRUE)
endif()
if(NOT valid_schedule)
    message(FATAL_ERROR "counter reload lost its separator or a filled branch slot\n${count_steps_rotated}")
endif()

# Without another access the counter stays in a register, and its one store
# follows the loop.
set(stored "\n\tbnel?\t[^\n]*\n\taddiu\t[^\n]*\n([^\t\n][^\n]*\n)*\tjr\t[$]ra\n\tsw\t")
if(NOT direct_steps_rotated MATCHES "${stored}" OR direct_steps_rotated MATCHES "\tsw\t.*\tsw\t")
    message(FATAL_ERROR "the counter's store did not leave its loop\n${direct_steps_rotated}")
endif()
