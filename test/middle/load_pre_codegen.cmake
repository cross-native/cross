# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Which loads of test/middle/load_pre.x stay in their loops under
# -ftree-pre. Count loads on cyclic paths.

cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../support/assembly_loop.cmake")

foreach(required CC SOURCE OUTPUT PYTHON)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -fno-eval-calls -fno-unroll-loops ${ARGN} "${SOURCE}" -o "${OUTPUT}-${name}.s"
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

function(expect_loop name symbol pattern expected why)
    function_body(${name} ${symbol} body)
    set(arch mips)
    if(name MATCHES "^x86")
        set(arch x86)
    elseif(name MATCHES "^(a64|aarch64)")
        set(arch aarch64)
    endif()
    assembly_loop("${OUTPUT}-${name}.s" ${symbol} ${arch} loop)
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

if(TEST_ARCH STREQUAL "mips")
    set(mips_load "\t(lw|lwc1)\t")
    compile(mips -O2 -mprofile=vr4300-o32)
    compile(mips_no_pre -O2 -mprofile=vr4300-o32 -fno-tree-pre)
    compile(mips_no_rotate -O2 -mprofile=vr4300-o32 -fno-tree-loop-rotate)
    compile(mips_no_pre_no_rotate -O2 -mprofile=vr4300-o32 -fno-tree-pre -fno-tree-loop-rotate)
    compile(mips_size -Os -mprofile=vr4300-o32)
    compile(mips_size_no_pre -Os -mprofile=vr4300-o32 -fno-tree-pre)
elseif(TEST_ARCH STREQUAL "x86_64")
    compile(x86 -O2 -target x86_64-unknown-linux-gnu)
    compile(x86_no_pre -O2 -target x86_64-unknown-linux-gnu -fno-tree-pre)
elseif(TEST_ARCH STREQUAL "aarch64")
    compile(aarch64 -O2 -target aarch64-none-elf -mstrict-align)
    compile(aarch64_no_pre -O2 -target aarch64-none-elf -mstrict-align -fno-tree-pre)
endif()

# The bound of scan_shape is read before the loop and again after the call
# that matches make; each pass reads only its flag word, and the flags
# pointer, which the call cannot write, leaves the loop behind a guard.
if(TEST_ARCH STREQUAL "mips")
    expect_loop(mips scan_shape "${mips_load}" 2 "the bound or the flags pointer stayed in the loop")
    expect_loop(mips_no_pre scan_shape "${mips_load}" 3 "-fno-tree-pre kept the bound in a register")
    assembly_loop("${OUTPUT}-mips.s" scan_shape mips unused bound _record after-call)
endif()
set(other_targets_x86_64 x86)
set(other_targets_aarch64 aarch64)
foreach(target IN LISTS other_targets_${TEST_ARCH})
    function_body(${target} scan_shape body)
    if(NOT body MATCHES "\t(call|bl)[ \t][^\n]*record\n(\t[^\n]*\n)?\t(movl\t0\\(%|ldr w[0-9]+, \\[x[0-9]+\\]\n)")
        message(FATAL_ERROR "${target}: the bound is not read again after the call\n${body}")
    endif()
endforeach()
if(TEST_ARCH STREQUAL "x86_64")
    set(x86_load "\t(mov|cmp)[a-z]*\t-?[0-9]*\\(")
    expect_loop(x86 scan_shape "${x86_load}" 2 "x86-64 reads the bound in each pass")
    expect_loop(x86_no_pre scan_shape "${x86_load}" 3 "-fno-tree-pre kept the bound in a register")
elseif(TEST_ARCH STREQUAL "aarch64")
    expect_loop(aarch64 scan_shape "\tldr " 2 "AArch64 reads the bound in each pass")
    expect_loop(aarch64_no_pre scan_shape "\tldr " 3 "-fno-tree-pre kept the bound in a register")
endif()

if(NOT TEST_ARCH STREQUAL "mips")
    return()
endif()

# A store that only some passes make, through a pointer that may hold the
# bound, and a write in an inner loop, which the outer bound's read follows
# where the inner loop ends (twice: the branch past that loop reads it in its
# slot); a bound read twice in each pass.
expect_loop(mips rare_store "${mips_load}" 3 "the bound stayed in the loop past a rare store")
expect_loop(mips_no_pre rare_store "${mips_load}" 4 "-fno-tree-pre kept the bound in a register")
expect_loop(mips inner_writes "${mips_load}" 4 "the bound stayed in the loop past an inner write")
function_body(mips inner_writes body)
if(NOT body MATCHES "\n\tblezl?\t\\$a2,")
    message(FATAL_ERROR "the inner loop's entry test left the outer loop\n${body}")
endif()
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
assembly_loop("${OUTPUT}-span.s" decode_sheet mips unused bound emit_coupon initial-and-after-call)
foreach(mode span_disabled span_frequent)
    assembly_loop("${OUTPUT}-${mode}.s" decode_sheet mips unused bound emit_coupon every-pass)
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

# A clean rejection can take its induction step in an annulled branch slot,
# as long as it is the only one. Follow the slot only on the taken arm.
# Every dirty continuation must reload the preserved bound pointer before
# the next test.
set(SOURCE "${test_dir}/load_pre_edges.x")
compile(rejection -O2 -mprofile=vr4300-o32 -fno-ivopts)
compile(rejection_disabled -O2 -mprofile=vr4300-o32 -fno-ivopts -fno-tree-pre)
assembly_loop("${OUTPUT}-rejection.s" "\"edge_scan::scan\"" mips unused rejection carry)
assembly_loop("${OUTPUT}-rejection_disabled.s" "\"edge_scan::scan\"" mips unused rejection reload)

# Price GOT loads and call-clobbered $gp with the rest of the loop.
compile(rejection_pic -O2 -mprofile=vr4300-o32 -fno-ivopts -fPIC -mshared -g)
assembly_loop("${OUTPUT}-rejection_pic.s" "\"edge_scan::scan\"" mips unused rejection carry)
compile(rejection_probes -O2 -mprofile=vr4300-o32 -fno-ivopts -fprofile-sample-capture)
assembly_loop("${OUTPUT}-rejection_probes.s" "\"edge_scan::scan\"" mips unused rejection reload)

set(SOURCE "${test_dir}/guarded_read.x")
# A peeled pass also reads the flag in front of the cycle: isolate load PRE.
compile(guarded -O2 -mprofile=vr4300-o32 -mdata-bases=mips-gp -fno-move-loop-invariants)
compile(guarded_disabled -O2 -mprofile=vr4300-o32 -mdata-bases=mips-gp -fno-move-loop-invariants -fno-tree-pre)
assembly_loop("${OUTPUT}-guarded.s" "\"guarded_read::scan\"" mips unused guarded "guarded_read::enabled" carry)
assembly_loop("${OUTPUT}-guarded_disabled.s" "\"guarded_read::scan\"" mips unused guarded "guarded_read::enabled" reload)
compile(guarded_pic -O2 -mprofile=vr4300-o32 -fPIC -mshared -g)
compile(guarded_executable -O2 -mprofile=vr4300-o32 -mabicalls -mno-shared)
assembly_loop("${OUTPUT}-guarded_pic.s" "\"guarded_read::scan\"" mips unused guarded "guarded_read::enabled" carry)
assembly_loop("${OUTPUT}-guarded_executable.s" "\"guarded_read::scan\"" mips unused guarded "guarded_read::enabled" carry)
