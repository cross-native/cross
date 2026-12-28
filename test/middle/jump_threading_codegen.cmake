# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Under -fthread-jumps, a branch that the edges dominating it decide is
# folded at every preset that enables it, and an edge into a join is
# threaded past the branches its path decides when the copies cost at most
# -fthread-jumps-limit, on x86-64 and MIPS.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile label)
    execute_process(COMMAND "${CC}" -S ${ARGN} "${SOURCE}"
                            -o "${OUTPUT}/${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stdout}\n${stderr}")
    endif()
endfunction()

function(expect_count label function pattern count)
    file(READ "${OUTPUT}/${label}.s" assembly)
    string(REPLACE ";" "," assembly "${assembly}")
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.size ${function}," end)
    if(end EQUAL -1)
        string(FIND "${assembly}" "\n.end ${function}" end)
    endif()
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "${label}: no function ${function} in\n${assembly}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    string(REGEX MATCHALL "${pattern}" matches "${text}")
    list(LENGTH matches found)
    if(NOT found EQUAL count)
        message(FATAL_ERROR
            "${label}: ${function} has ${found} '${pattern}', not ${count}\n${text}")
    endif()
endfunction()

set(x86 -target x86_64-unknown-linux-gnu)
set(x86_branch "\tj(e|ne|b|be|a|ae|l|le|g|ge|s|ns)\t")
set(aarch64 -target aarch64-unknown-linux-gnu)
set(mips -target mips-unknown-elf -march=vr4300 -mabi=o32)
set(mips_branch "\tb(eq|ne|eql|nel|gez|gtz|lez|ltz|gezl|gtzl|lezl|ltzl)\t")

set(targets_x86_64 x86)
set(targets_mips mips)
foreach(target IN LISTS targets_${TEST_ARCH})
    foreach(mode O2 O3 Os Oz)
        compile(${target}-${mode} -${mode} ${${target}})
        expect_count(${target}-${mode} dominated "${${target}_branch}" 1)
    endforeach()
    # Isolate MIR threading from later duplication of shared machine tests.
    compile(${target}-no-thread -O2 -fno-thread-jumps -fno-reorder-blocks ${${target}})
    expect_count(${target}-no-thread dominated "${${target}_branch}" 2)
endforeach()

if(TEST_ARCH STREQUAL "x86_64")
    compile(x86-zero -O2 -fthread-jumps-limit=0 ${x86})
    expect_count(x86-O2 scan "jump[.]table" 0)
    expect_count(x86-O2 large_scan "jump[.]table" 1)
    foreach(label x86-zero x86-no-thread)
        expect_count(${label} scan "jump[.]table" 1)
    endforeach()
endif()

if(TEST_ARCH STREQUAL "aarch64")
    foreach(mode O2 Os)
        compile(aarch64-${mode} -${mode} ${aarch64})
    endforeach()
    compile(aarch64-no-thread -O2 -fno-thread-jumps -fno-reorder-blocks ${aarch64})
endif()
set(x86_null "\txorl\t")
set(aarch64_null "\tmovz x[0-9]+, #0\n")
set(mips_null "\tli\t\\$[a-z0-9]+,0\n")
set(targets_x86_64 x86)
set(targets_aarch64 aarch64)
set(targets_mips mips)
foreach(target IN LISTS targets_${TEST_ARCH})
    foreach(name related related_signed)
        expect_count(${target}-O2 ${name} "unexpected_relation" 0)
        expect_count(${target}-no-thread ${name} "unexpected_relation" 1)
    endforeach()
    foreach(mode O2 Os)
        expect_count(${target}-${mode} found "${${target}_null}" 0)
    endforeach()
    expect_count(${target}-no-thread found "${${target}_null}" 1)
endforeach()

if(TEST_ARCH STREQUAL "aarch64")
    # Both failing comparisons in overlap() return 47. Even an empty MIR
    # exit copy can duplicate the literal and jump after inlining into checks().
    get_filename_component(test_dir "${SOURCE}" DIRECTORY)
    set(SOURCE "${test_dir}/../backend/native/aggregate_copies.x")
    compile(aarch64-shared-exit -Os ${aarch64})
    file(READ "${OUTPUT}/aarch64-shared-exit.s" shared_exit)
    string(REGEX MATCH "\n(__cross_static_[0-9]+_checks):\n" definition "${shared_exit}")
    expect_count(aarch64-shared-exit "${CMAKE_MATCH_1}" "\tmovz w[0-9]+, #0x2f\n" 1)
    return()
endif()

if(NOT TEST_ARCH STREQUAL "mips")
    return()
endif()

# The equality may feed a register branch on each loop exit. The store
# of the short-circuit result takes a literal on both continuations.
expect_count(mips-O2 prefix_count "\txor\t" 0)
expect_count(mips-O2 prefix_count "\tsltiu\t" 0)
foreach(name checked guarded_count)
    expect_count(mips-O2 ${name} "\txor\t" 0)
    expect_count(mips-O2 ${name} "\tsltiu\t" 0)
endforeach()
expect_count(mips-O2 stop_at "\tandi\t" 0)
expect_count(mips-O2 stop_at "\tsw\t\\$zero," 1)
expect_count(mips-O2 nth_match "\txor\t" 0)
foreach(mode Os Oz)
    expect_count(mips-${mode} stop_at "\tsw\t" 1)
endforeach()

# x86-64 selects t instead.
foreach(mode O2 O3)
    expect_count(mips-${mode} joined "${mips_branch}" 1)
    expect_count(mips-${mode} release "\tandi\t[^\n]*,63\n" 2)
    expect_count(mips-${mode} loaded "\tlw\t" 2)
endforeach()
# Size goals copy no operation. The value of t that an arm passes to code
# after the join costs none.
foreach(label mips-Oz mips-Os mips-no-thread)
    set(tests 1)
    if(label STREQUAL "mips-no-thread")
        set(tests 2)
    endif()
    expect_count(${label} joined "${mips_branch}" ${tests})
    expect_count(${label} release "\tandi\t[^\n]*,63\n" 1)
endforeach()
# Keep the conditional join to exercise threading's copy budget even when
# the target can turn its unit update into arithmetic.
foreach(limit 0 64)
    compile(mips-limit-${limit} -O2 -fno-if-conversion -fthread-jumps-limit=${limit} ${mips})
endforeach()
expect_count(mips-limit-0 loaded "\tlw\t" 2)
expect_count(mips-limit-64 loaded "\tlw\t" 3)

# The copies hold only the operations the limit counts, not the decided
# conditions, so a copy-free thread adds no instruction.
function(instructions label function variable)
    file(READ "${OUTPUT}/${label}.s" assembly)
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.end ${function}" end)
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    string(REGEX MATCHALL "\n\t[a-z]" matches "${text}")
    list(LENGTH matches count)
    set(${variable} ${count} PARENT_SCOPE)
endfunction()
compile(mips-Oz-no-thread -Oz -fno-thread-jumps ${mips})
instructions(mips-Oz release threaded)
instructions(mips-Oz-no-thread release unthreaded)
if(threaded GREATER unthreaded)
    message(FATAL_ERROR
        "a copy-free thread grew release from ${unthreaded} to ${threaded} instructions")
endif()
