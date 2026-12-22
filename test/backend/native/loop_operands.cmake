# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# x86-64 loop code: a count's decrement sets the flags its branch tests once
# the latch joins the body (-fmachine-combine), SUB reads its subtrahend and
# XOR its gathered operand from memory (-ffold-memory-operands), dwords widen
# as they load, BMI2 rotates into another register, a running sum stays in
# its register, a u32 counter indexes memory through its own register, a
# select's constant leaves the loop (-fmove-loop-invariants), and scheduling
# for two-address forms adds no spills to an unrolled select loop. A u128
# accumulator never becomes a vector of 128-bit lanes, which x86-64 packed
# operations do not implement. A masked pointer chase loads into the index
# register it replaces.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile label)
    execute_process(COMMAND "${CC}" -S -target x86_64-unknown-linux-gnu
                            -mabi=sysv_abi ${ARGN} "${SOURCE}"
                            -o "${OUTPUT}/${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}/${label}.s" assembly)
    string(REPLACE ";" "," assembly "${assembly}")
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

function(expect label function pattern present)
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.size ${function}," end)
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "${label}: no function ${function}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    if(present AND NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${label}: ${function} lacks '${pattern}'\n${text}")
    elseif(NOT present AND text MATCHES "${pattern}")
        message(FATAL_ERROR "${label}: ${function} has '${pattern}'\n${text}")
    endif()
endfunction()

# The function's last loop: from its last loop alignment to its end.
function(expect_loop label function pattern present)
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.size ${function}," end)
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    string(FIND "${text}" "\n.p2align 4\n" loop REVERSE)
    if(loop EQUAL -1)
        message(FATAL_ERROR "${label}: ${function} has no aligned loop\n${text}")
    endif()
    string(SUBSTRING "${text}" ${loop} -1 text)
    if(present AND NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${label}: ${function}'s loop lacks '${pattern}'\n${text}")
    elseif(NOT present AND text MATCHES "${pattern}")
        message(FATAL_ERROR "${label}: ${function}'s loop has '${pattern}'\n${text}")
    endif()
endfunction()

set(register "%[a-z0-9]+")
set(indexed "[(]${register},${register},[48][)]")

compile(combined -O2 -fno-unroll-loops -march=x86-64-v3)
expect(combined generate "\tsubq\t[$]1, ${register}\n\tjne\t" TRUE)
expect(combined generate "\tsubl\t${indexed}, ${register}\n" TRUE)
expect(combined generate "\tmovl\t[$]54, " TRUE)
expect_loop(combined generate "\tmovl\t[$]54, " FALSE)
expect(combined gather_pairs "\txorq\t${indexed}, ${register}\n" TRUE)
expect(combined widen "\tmovslq\t${indexed}, ${register}\n" TRUE)
expect(combined widen "\tmovslq\t%e" FALSE)
expect(combined rotate_kept "\trorxq\t[$]57, ${register}, ${register}\n" TRUE)
expect_loop(combined chase "\tmovq\t%r[a-z0-9]+, %r[a-z0-9]+\n" FALSE)
expect(combined rotate_kept32 "\trorxl\t[$]19, ${register}, ${register}\n" TRUE)
expect(combined rotate_right_kept "\trorxq\t[$]9, ${register}, ${register}\n" TRUE)

# The packed loop's setup copies the count, the scalar loop's index stays put.
compile(scalar -O2 -fno-unroll-loops -fno-tree-loop-vectorize -march=x86-64-v3)
expect(scalar offset_copy "\tmovl\t${register}, ${register}\n" FALSE)

compile(unrolled -O2 -march=x86-64-v3)
expect(unrolled wide_xor "%ymm" FALSE)
expect(unrolled scan "\taddq\t8[(]${register},${register},8[)], ${register}\n" TRUE)
expect(unrolled scan "\tmovq\t8[(]" FALSE)

compile(uncombined -O2 -fno-unroll-loops -fno-machine-combine -march=x86-64-v3)
expect(uncombined generate "\tsubq\t[^\n]*\n\tjne\t" FALSE)

compile(invariant -O2 -fno-unroll-loops -fno-move-loop-invariants
        -march=x86-64-v3)
expect_loop(invariant generate "\tmovl\t[$]54, " TRUE)

compile(unfolded -O2 -fno-unroll-loops -fno-fold-memory-operands
        -march=x86-64-v3)
expect(unfolded generate "\tsubl\t[(]" FALSE)
expect(unfolded gather_pairs "\txorq\t[(]" FALSE)

compile(win64 -O3 -mabi=ms_abi)
expect(win64 select_sum "[(]%rsp[)]" FALSE)

foreach(variant "baseline;-O2" "nobmi2;-O2;-march=x86-64-v3;-mno-bmi2")
    list(GET variant 0 label)
    list(REMOVE_AT variant 0)
    compile(${label} ${variant})
    expect(${label} rotate_kept "\trorx" FALSE)
    expect(${label} rotate_kept "\trolq\t[$]7, ${register}\n" TRUE)
endforeach()
