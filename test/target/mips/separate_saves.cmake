# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# In separate_saves.x, one_path and word_kept save the preserved registers
# that only their calling paths use on those paths, after their first
# branch, under o32 on the VR4300 and R3000 and under n64, and save them all
# before the branch with -fno-shrink-wrap-separate. Every path of word_kept
# calls a function that keeps only the low words of the preserved registers
# on the VR4300, which is all that word_kept keeps of them too.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -fno-eval-calls ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body name symbol result)
    file(READ "${OUTPUT}.${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

# Register names are symbolic except under n64, where they are numeric.
set(saved "\n\t(sw|sd)\t\\$(s[0-7]|1[6-9]|2[0-3]),")

# Whether `symbol` saves a preserved register after its first branch.
function(saves_after name symbol result)
    function_body(${name} ${symbol} body)
    string(REGEX MATCH "\n\t(bne|beq)l?\t[^\n]*\n[^\n]*\n" branch "${body}")
    string(FIND "${body}" "${branch}" at)
    if(branch STREQUAL "" OR at EQUAL -1)
        message(FATAL_ERROR "${name} ${symbol} has no branch\n${body}")
    endif()
    string(SUBSTRING "${body}" ${at} -1 tail)
    set(${result} OFF PARENT_SCOPE)
    if(tail MATCHES "${saved}")
        set(${result} ON PARENT_SCOPE)
    endif()
endfunction()

foreach(config
        "vr4300|-O2;-mprofile=vr4300-o32"
        "r3000|-O2;-mprofile=r3000-o32"
        "n64|-O2;-mprofile=mips64-n64;-mabi=n64")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    compile(${name} ${fields})
    compile(${name}_whole ${fields} -fno-shrink-wrap-separate)
    foreach(variant ${name} ${name}_whole)
        foreach(symbol one_path word_kept)
            saves_after(${variant} ${symbol} after)
            if(variant STREQUAL name AND NOT after)
                message(FATAL_ERROR
                    "${variant} ${symbol} saves nothing on its calling path")
            elseif(NOT variant STREQUAL name AND after)
                message(FATAL_ERROR
                    "${variant} ${symbol} saves a register after its branch")
            endif()
        endforeach()
    endforeach()
endforeach()

# The stack pointer moves, but the fixed part addressed through the
# frame pointer is available for the private call's floating saves.
set(saved "\n\tsdc1\t")
foreach(variant separate pinned)
    set(flags -O2 -target mips-unknown-linux-gnu -march=vr4300 -mabi=32 -mabicalls)
    if(variant STREQUAL pinned)
        list(APPEND flags -fno-shrink-wrap-separate)
    endif()
    compile(${variant} ${flags})
    saves_after(${variant} bridge after)
    function_body(${variant} bridge body)
    if(NOT body MATCHES "${saved}" OR
       (variant STREQUAL separate AND NOT after) OR (variant STREQUAL pinned AND after))
        message(FATAL_ERROR "${variant} misplaced the dynamic frame's call saves")
    endif()
endforeach()

# An o32 stack walk through the private callee must recover the caller's
# frame pointer from the low word of its doubleword save.
foreach(target mips mipsel)
    compile(${target} -O2 -target ${target}-unknown-linux-gnu -march=vr4300
            -mabi=32 -mabicalls -funwind-tables)
    file(READ "${OUTPUT}.${target}.s" assembly)
    string(REGEX MATCH "\n([a-zA-Z0-9_]*cold_path):" symbol "${assembly}")
    function_body(${target} "${CMAKE_MATCH_1}" body)
    if(NOT body MATCHES "\\.cfi_offset[ \t]+30, *-([0-9]+)")
        message(FATAL_ERROR "${target} missing frame pointer unwind rule")
    endif()
    math(EXPR within "(${CMAKE_MATCH_1} % 8)")
    if((target STREQUAL mips AND NOT within EQUAL 4) OR
       (target STREQUAL mipsel AND NOT within EQUAL 0))
        message(FATAL_ERROR "${target} incorrect word of the saved frame pointer")
    endif()
endforeach()
