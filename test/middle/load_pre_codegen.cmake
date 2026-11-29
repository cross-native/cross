# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Which loads of test/middle/load_pre.x stay in their loops under
# -ftree-pre: a loop's instructions are those from the label that a
# backward branch targets through that branch and the instruction after it
# (a MIPS delay slot), the widest such range that holds no return.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -fno-eval-calls ${ARGN} "${SOURCE}" -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body name symbol variable)
    file(READ "${OUTPUT}-${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${variable} "${body}" PARENT_SCOPE)
endfunction()

function(last_loop body variable)
    string(REPLACE "\n" ";" lines "${body}")
    set(names "")
    set(positions "")
    set(best_start -1)
    set(best_count 0)
    set(index 0)
    foreach(line IN LISTS lines)
        if(line MATCHES "^([^ \t:]+):$")
            list(APPEND names "${CMAKE_MATCH_1}")
            list(APPEND positions ${index})
        elseif(line MATCHES "^[ \t]+[a-z]" AND line MATCHES "[ \t,]([^ \t,]+)$")
            list(FIND names "${CMAKE_MATCH_1}" found)
            if(NOT found EQUAL -1)
                list(GET positions ${found} start)
                math(EXPR count "${index} - ${start} + 2")
                list(SUBLIST lines ${start} ${count} range)
                string(REPLACE ";" "\n" range "${range}")
                if(count GREATER best_count AND
                   NOT range MATCHES "\t(jr\t\\$ra|ret|retq)(\n|$)")
                    set(best_start ${start})
                    set(best_count ${count})
                endif()
            endif()
        endif()
        math(EXPR index "${index} + 1")
    endforeach()
    if(best_start EQUAL -1)
        message(FATAL_ERROR "no loop in\n${body}")
    endif()
    list(SUBLIST lines ${best_start} ${best_count} loop)
    string(REPLACE ";" "\n" loop "${loop}")
    set(${variable} "${loop}" PARENT_SCOPE)
endfunction()

function(expect_loop name symbol pattern expected why)
    function_body(${name} ${symbol} body)
    last_loop("${body}" loop)
    string(REGEX MATCHALL "${pattern}" matches "${loop}")
    list(LENGTH matches count)
    if(NOT count EQUAL expected)
        message(FATAL_ERROR
            "${name} ${symbol}: ${why}: ${count} matches of '${pattern}' in the loop, "
            "expected ${expected}\n${loop}\nfunction:\n${body}")
    endif()
endfunction()

function(expect_same first second symbol why)
    function_body(${first} ${symbol} left)
    function_body(${second} ${symbol} right)
    if(NOT left STREQUAL right)
        message(FATAL_ERROR "${symbol}: ${why}\n${first}:\n${left}\n${second}:\n${right}")
    endif()
endfunction()

set(mips_load "\t(lw|lwc1)\t")
compile(mips -O2 -mprofile=vr4300-o32)
compile(mips_no_pre -O2 -mprofile=vr4300-o32 -fno-tree-pre)
compile(mips_no_rotate -O2 -mprofile=vr4300-o32 -fno-tree-loop-rotate)
compile(mips_no_pre_no_rotate -O2 -mprofile=vr4300-o32 -fno-tree-pre -fno-tree-loop-rotate)
compile(mips_size -Os -mprofile=vr4300-o32)
compile(mips_size_no_pre -Os -mprofile=vr4300-o32 -fno-tree-pre)
compile(x86 -O2 -target x86_64-unknown-linux-gnu)
compile(x86_no_pre -O2 -target x86_64-unknown-linux-gnu -fno-tree-pre)
compile(aarch64 -O2 -target aarch64-none-elf -mstrict-align)
compile(aarch64_no_pre -O2 -target aarch64-none-elf -mstrict-align -fno-tree-pre)

# The bound of scan_shape is read before the loop and again after the call
# that matches make; each pass reads only its flag word, and the flags
# pointer, which the call cannot write, leaves the loop behind a guard.
expect_loop(mips scan_shape "${mips_load}" 2 "the bound or the flags pointer stayed in the loop")
expect_loop(mips_no_pre scan_shape "${mips_load}" 3 "-fno-tree-pre kept the bound in a register")
function_body(mips scan_shape body)
if(NOT body MATCHES "\tjal\t[^\n]*record\n[^\n]*\n\tlw\t[^\n]*,0\\(")
    message(FATAL_ERROR "the bound is not read again after the call\n${body}")
endif()
foreach(target x86 aarch64)
    function_body(${target} scan_shape body)
    if(NOT body MATCHES "\t(call|bl)[ \t][^\n]*record\n(\t[^\n]*\n)?\t(movl\t0\\(%|ldr w[0-9]+, \\[x[0-9]+\\]\n)")
        message(FATAL_ERROR "${target}: the bound is not read again after the call\n${body}")
    endif()
endforeach()
set(x86_load "\t(mov|cmp)[a-z]*\t-?[0-9]*\\(")
expect_loop(x86 scan_shape "${x86_load}" 2 "x86-64 reads the bound in each pass")
expect_loop(x86_no_pre scan_shape "${x86_load}" 3 "-fno-tree-pre kept the bound in a register")
expect_loop(aarch64 scan_shape "\tldr " 2 "AArch64 reads the bound in each pass")
expect_loop(aarch64_no_pre scan_shape "\tldr " 3 "-fno-tree-pre kept the bound in a register")

# A store that only some passes make, through a pointer that may hold the
# bound, and a write in an inner loop, which the outer bound's read follows
# where the inner loop ends; a bound read twice in each pass.
expect_loop(mips rare_store "${mips_load}" 3 "the bound stayed in the loop past a rare store")
expect_loop(mips_no_pre rare_store "${mips_load}" 4 "-fno-tree-pre kept the bound in a register")
expect_loop(mips inner_writes "${mips_load}" 3 "the bound stayed in the loop past an inner write")
expect_loop(mips read_twice "${mips_load}" 2 "the bound's reads stayed in the loop")

# A read that only the body makes, through a pointer that a loop that runs
# zero times never dereferences, is read before the loop only behind the
# guard that enters the loop when its first test passes, and again after
# the rare store.
function_body(mips body_read body)
string(REPLACE "\n" ";" lines "${body}")
foreach(line IN LISTS lines)
    if(line MATCHES "^\tlw\t")
        message(FATAL_ERROR "body_read reads the pointer before the loop's guard\n${body}")
    elseif(line MATCHES "^\tb[a-z]*\t")
        break()
    endif()
endforeach()
string(REGEX MATCHALL "\tlw\t[^\n]*,0\\(\\\$a0\\)" reads "${body}")
list(LENGTH reads count)
if(NOT count EQUAL 2)
    message(FATAL_ERROR "body_read: ${count} reads of the pointer, expected 2\n${body}")
endif()
# A write on every pass and a volatile access keep their code; and the size
# presets do not apply it.
foreach(symbol every_call with_volatile)
    expect_same(mips mips_no_pre ${symbol} "-ftree-pre changed a loop it should keep")
endforeach()
# Isolate load PRE from latch scheduling when comparing the per-pass store.
expect_same(mips_no_rotate mips_no_pre_no_rotate every_store
            "-ftree-pre changed a loop it should keep")
expect_same(mips_size mips_size_no_pre scan_shape "-Os kept the bound in a register")

# The bound feeds the latch in a register. Following the taken edge around
# the call must also skip the reload, even when the source address has
# pointer views inside the loop.
get_filename_component(test_dir "${SOURCE}" DIRECTORY)
set(SOURCE "${test_dir}/span_limit.x")
compile(span -O2 -mprofile=vr4300-o32)
compile(span_disabled -O2 -mprofile=vr4300-o32 -fno-tree-pre)
compile(span_frequent -O2 -mprofile=vr4300-o32 "-fprofile-sample-use=${test_dir}/span_limit.prof")
function_body(span decode_sheet body)
string(REGEX MATCH "\tslt\t[^,]+,[^,]+,([$][a-z0-9]+)\n" comparison "${body}")
set(bound "${CMAKE_MATCH_1}")
string(REGEX MATCH "\tbeq\t[^,]+,[$]zero,([^\n]+)\n" skip "${body}")
set(join "${CMAKE_MATCH_1}:")
string(FIND "${body}" "${skip}" branch)
string(FIND "${body}" "\tjal\temit_coupon\n" call)
string(FIND "${body}" "\n${join}\n" merge)
string(FIND "${body}" "${comparison}" latch)
if(NOT comparison OR NOT skip OR NOT (branch LESS call AND call LESS merge AND merge LESS latch))
    message(FATAL_ERROR "missing fast path around the call to the register bound test\n${body}")
endif()
string(SUBSTRING "${body}" ${call} -1 after_call)
string(REGEX MATCH "\tlw\t[$][a-z0-9]+,0\\([$][a-z0-9]+\\)\n" reload "${after_call}")
string(FIND "${body}" "${reload}" initial)
string(FIND "${body}" "${reload}" last REVERSE)
string(FIND "${reload}" "\tlw\t${bound},0(" fills_bound)
if(NOT reload OR NOT fills_bound EQUAL 0 OR
   NOT (initial LESS branch AND call LESS last AND last LESS merge))
    message(FATAL_ERROR "the bound must load before the loop and on return from the call\n${body}")
endif()
string(SUBSTRING "${body}" ${merge} -1 fast_latch)
string(FIND "${fast_latch}" "${reload}" extra)
if(NOT extra EQUAL -1)
    message(FATAL_ERROR "the fast latch reloads the bound\n${body}")
endif()
foreach(mode span_disabled span_frequent)
    function_body(${mode} decode_sheet body)
    string(REGEX MATCH "\tlw\t([^,]+),0\\([^\n]+\\)\n\tslt\t[^,]+,[^,]+,([^\n]+)\n" test "${body}")
    if(NOT test OR NOT CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_2)
        message(FATAL_ERROR "${mode}: expected to load the bound for the loop test\n${body}")
    endif()
endforeach()

# Hold the aliasing store and the loop frequency fixed. Changing only the
# weight of a non-writing call changes the price of its preserved colors.
set(SOURCE "${test_dir}/load_pre_room.x")
foreach(calls 1 10000)
    set(profile "${OUTPUT}-room-${calls}.prof")
    file(WRITE "${profile}" "meter:80000:100\n 0: 100\n 6: 10000\n 10: ${calls}\n")
    compile(room_${calls} -O2 -mprofile=vr4300-o32 "-fprofile-sample-use=${profile}")
    file(READ "${OUTPUT}-room_${calls}.s" body)
    string(REGEX MATCH "\tlw\t([^,]+),[0-9]+\\([$]sp\\)\n([^\t\n]+:\n)*\tslt\t[^,]+,[^,]+,([^\n]+)\n"
        reload "${body}")
    if(calls EQUAL 1 AND reload OR
       calls EQUAL 10000 AND (NOT reload OR NOT CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_3))
        message(FATAL_ERROR "unexpected bound reload at call frequency ${calls}\n${body}")
    endif()
endforeach()
