# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# With -ftree-sink, the stores into the locals of test/middle/store_sinking.x's
# close_pairs, of both arms of either_arm, and of trap_after run only on the
# path that calls report or absorb: each of them reaches that call before any
# other branch. The volatile store of volatile_field stays before the
# function's first test, which the other two now follow. With -fno-tree-sink
# the stores run before the tests, and under a profile whose floating traps
# are taken in place (-ffp-exception-behavior=strict) those of trap_after
# stay before its division, which may trap.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE MODEL OUTPUT)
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

# The lines of `function` after its first label, which follows the
# prologue.
function(body result function)
    string(FIND "${assembly}" "\n${function}:\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "no function ${function} in\n${assembly}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 text)
    string(FIND "${text}" "\n.size ${function}," end)
    string(SUBSTRING "${text}" 1 ${end} text)
    string(REPLACE "\n" ";" lines "${text}")
    list(REMOVE_AT lines 0)
    set(kept "")
    set(started FALSE)
    foreach(line IN LISTS lines)
        if(NOT started AND line MATCHES "^[.][A-Za-z0-9_.]+:$")
            set(started TRUE)
        endif()
        if(started)
            list(APPEND kept "${line}")
        endif()
    endforeach()
    set(${result} "${kept}" PARENT_SCOPE)
endfunction()

# Whether every float store of the body reaches a call before any other
# branch or jump. On MIPS the instruction after a transfer, in its delay
# slot, runs before it.
function(stores_reach_calls result function store transfer call delay)
    body(lines ${function})
    set(pending FALSE)
    set(all TRUE)
    set(slot "")
    foreach(line IN LISTS lines)
        if(NOT "${${architecture}_frame_save}" STREQUAL "" AND
           line MATCHES "${${architecture}_frame_save}")
            continue()
        endif()
        if(line MATCHES "${store}")
            if(slot STREQUAL "transfer")
                set(all FALSE)
            elseif(NOT slot STREQUAL "call")
                set(pending TRUE)
            endif()
        endif()
        set(slot "")
        if(line MATCHES "${call}")
            set(pending FALSE)
            if(delay)
                set(slot "call")
            endif()
        elseif(line MATCHES "${transfer}")
            if(pending)
                set(all FALSE)
            endif()
            if(delay)
                set(slot "transfer")
            endif()
        endif()
    endforeach()
    set(${result} ${all} PARENT_SCOPE)
endfunction()

# Fails unless whether every store of `function` matching `store` reaches a
# call before any other branch is `expected`.
function(expect_reach function store expected)
    stores_reach_calls(reach ${function} "${store}" "${${architecture}_transfer}"
        "${${architecture}_call}" ${${architecture}_delay})
    if(NOT reach STREQUAL expected)
        body(lines ${function})
        string(REPLACE ";" "\n" text "${lines}")
        message(FATAL_ERROR
            "${label}: ${function} stores reach its call: ${reach}, expected ${expected}\n${text}")
    endif()
endfunction()

# The float stores of the body before its first conditional branch and, on
# MIPS, in that branch's delay slot.
function(entry_stores result function store branch delay)
    body(lines ${function})
    set(count 0)
    set(remaining -1)
    foreach(line IN LISTS lines)
        if(remaining EQUAL 0)
            break()
        endif()
        if(line MATCHES "${store}")
            math(EXPR count "${count} + 1")
        endif()
        if(remaining GREATER 0)
            math(EXPR remaining "${remaining} - 1")
        elseif(line MATCHES "${branch}")
            set(remaining ${delay})
        endif()
    endforeach()
    set(${result} ${count} PARENT_SCOPE)
endfunction()

set(mips_flags -target mips-unknown-elf -march=vr4300 -mabi=o32)
set(mips_store "^\tswc1\t")
set(mips_word_store "^\tsw\t")
# A prologue's saves of preserved registers may run in the entry block.
set(mips_frame_save "^\ts[wd]\t\\$(ra|s[0-8]|fp),-?[0-9]+\\(\\$sp\\)$")
set(mips_transfer "^\t(b[a-z0-9]*|j|jr)\t")
set(mips_call "^\tjal\t")
set(mips_branch "^\t(beq|bne|blez|bgtz|bltz|bgez|bc1f|bc1t)\t")
set(mips_delay 1)
set(x86_64_flags -target x86_64-unknown-linux-gnu)
set(x86_64_store "^\tmovss\t%xmm[0-9]+, -?[0-9]*[(]")
set(x86_64_word_store "^\tmovl\t%[a-z0-9]+, -?[0-9]*[(]")
set(x86_64_transfer "^\tj[a-z]*\t")
set(x86_64_call "^\tcall\t")
set(x86_64_branch "^\tj[a-z]+\t")
set(x86_64_delay 0)
set(aarch64_flags -target aarch64-none-elf)
set(aarch64_store "^\tst[rp] s[0-9]+, ")
set(aarch64_word_store "^\tst[rp] w[0-9]+, ")
set(aarch64_transfer "^\t(b[.][a-z]+|cbn?z|tbn?z|b) ")
set(aarch64_call "^\tbl ")
set(aarch64_branch "^\t(b[.][a-z]+|cbn?z|tbn?z) ")
set(aarch64_delay 0)

set(architectures_mips mips)
set(architectures_x86_64 x86_64)
set(architectures_aarch64 aarch64)
foreach(architecture IN LISTS architectures_${TEST_ARCH})
    foreach(mode O2 O3 O2-no-tree-sink)
        set(flags -${mode})
        set(sunk TRUE)
        if(mode STREQUAL "O2-no-tree-sink")
            set(flags -O2 -fno-tree-sink)
            set(sunk FALSE)
        endif()
        set(label ${architecture}-${mode})
        compile(${label} ${${architecture}_flags} ${flags})
        foreach(function close_pairs either_arm trap_after)
            set(store "${${architecture}_store}")
            if(function STREQUAL "either_arm")
                set(store "${${architecture}_word_store}")
            endif()
            expect_reach(${function} "${store}" ${sunk})
        endforeach()
        # AArch64 may store two floats with one instruction.
        entry_stores(count volatile_field "${${architecture}_store}"
            "${${architecture}_branch}" ${${architecture}_delay})
        if((sunk AND NOT count EQUAL 1) OR (NOT sunk AND count LESS 2))
            body(lines volatile_field)
            string(REPLACE ";" "\n" text "${lines}")
            message(FATAL_ERROR
                "${label}: volatile_field has ${count} float store instructions before its test\n${text}")
        endif()
    endforeach()
    # A division that traps in place must see the stores before it; under
    # maytrap they move.
    foreach(behavior strict maytrap)
        set(label ${architecture}-${behavior})
        compile(${label} ${${architecture}_flags} -O2 "--model=${MODEL}" -mprofile=trapping-fp
                -ffp-exception-behavior=${behavior})
        if(behavior STREQUAL "strict")
            expect_reach(trap_after "${${architecture}_store}" FALSE)
        else()
            expect_reach(trap_after "${${architecture}_store}" TRUE)
        endif()
    endforeach()
endforeach()
