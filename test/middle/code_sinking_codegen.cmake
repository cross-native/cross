# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# With -ftree-sink, the product of test/middle/code_sinking.x's product_arm
# and the table load of loaded_late run after the first test of their
# function, on the path that uses them; with -fno-tree-sink they run before
# it.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile label)
    execute_process(COMMAND "${CC}" -S -fno-eval-calls ${ARGN} "${SOURCE}"
                            -o "${OUTPUT}-${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}-${label}.s" assembly)
    string(REPLACE ";" "," assembly "${assembly}")
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

# The lines of `function` up to its first conditional branch and, on MIPS,
# that branch's delay slot unless the branch is a likely one, which runs the
# slot only when taken. A MIPS call ends the block too.
function(entry_block result function architecture)
    string(FIND "${assembly}" "\n${function}:\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "no function ${function} in\n${assembly}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 text)
    string(REPLACE "\n" ";" lines "${text}")
    if(architecture STREQUAL "mips")
        set(branch "^\t(b[a-z0-9]*|j[a-z]*)\t")
        set(delay 1)
    elseif(architecture STREQUAL "aarch64")
        set(branch "^\t(b[.][a-z]+|cbn?z|tbn?z|b) ")
        set(delay 0)
    else()
        set(branch "^\tj[a-z]*\t")
        set(delay 0)
    endif()
    set(block "")
    set(remaining -1)
    foreach(line IN LISTS lines)
        if(remaining EQUAL 0)
            break()
        endif()
        string(APPEND block "${line}\n")
        if(remaining GREATER 0)
            math(EXPR remaining "${remaining} - 1")
        elseif(line MATCHES "^\t(beq|bne|blez|bgtz|bltz|bgez|bltzal|bgezal|bc1f|bc1t)l\t")
            break()
        elseif(line MATCHES "${branch}")
            set(remaining ${delay})
        endif()
    endforeach()
    set(${result} "${block}" PARENT_SCOPE)
endfunction()

function(expect_entry label function architecture pattern present)
    entry_block(block ${function} ${architecture})
    if(present AND NOT block MATCHES "${pattern}")
        message(FATAL_ERROR
            "${label}: ${function} does not run '${pattern}' before its first test\n${block}")
    elseif(NOT present AND block MATCHES "${pattern}")
        message(FATAL_ERROR
            "${label}: ${function} runs '${pattern}' before its first test\n${block}")
    endif()
endfunction()

set(x86_64_flags -target x86_64-unknown-linux-gnu)
set(x86_64_multiply "\timul")
set(aarch64_flags -target aarch64-none-elf)
set(aarch64_multiply "\tmul ")
set(mips_flags -target mips-unknown-elf -march=vr4300 -mabi=o32)
set(mips_multiply "\tmult\t")
set(architectures_x86_64 x86_64)
set(architectures_aarch64 aarch64)
set(architectures_mips mips)
foreach(architecture IN LISTS architectures_${TEST_ARCH})
    foreach(level O1 O2 Os)
        foreach(sink tree-sink no-tree-sink)
            set(label ${architecture}-${level}-${sink})
            compile(${label} -${level} -f${sink} ${${architecture}_flags})
            if(sink STREQUAL "tree-sink")
                set(present FALSE)
            else()
                set(present TRUE)
            endif()
            expect_entry(${label} product_arm ${architecture}
                         "${${architecture}_multiply}" ${present})
            expect_entry(${label} loaded_late ${architecture} "table" ${present})
        endforeach()
    endforeach()
endforeach()
