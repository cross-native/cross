# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(order scheduled original)
    set(flags -O2 -fno-eval-calls)
    if(order STREQUAL original)
        list(APPEND flags -fno-schedule-insns)
    endif()
    execute_process(
        COMMAND "${CC}" -S ${flags} -target x86_64-unknown-linux-gnu
                "${SOURCE}" -o "${OUTPUT}-${order}.s"
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "pressure test compilation failed\n${stderr}")
    endif()
    file(READ "${OUTPUT}-${order}.s" assembly)
    string(FIND "${assembly}" "\nupdate_streams:\n" start)
    string(FIND "${assembly}" "\n.size update_streams," end)
    if(start LESS 0 OR end LESS start)
        message(FATAL_ERROR "missing update_streams body")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} body)
    if(body MATCHES "[(]%r(sp|bp)[)]")
        message(FATAL_ERROR "${order} update_streams uses frame homes\n${body}")
    endif()
endforeach()

get_filename_component(root "${SOURCE}/../../../.." ABSOLUTE)
function(compile_body input function_name variable)
    execute_process(COMMAND "${CC}" -S -target x86_64-unknown-linux-gnu
            ${ARGN} "${input}" -o "${OUTPUT}-${variable}.s"
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${function_name} compilation failed\n${stderr}")
    endif()
    file(READ "${OUTPUT}-${variable}.s" assembly)
    string(FIND "${assembly}" "\n${function_name}:\n" start)
    string(FIND "${assembly}" "\n.size ${function_name}," end)
    if(start LESS 0 OR end LESS start)
        message(FATAL_ERROR "missing ${function_name}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} body)
    set(${variable} "${body}" PARENT_SCOPE)
endfunction()

set(ABI sysv_abi)
set(PREFIX pressure_)
foreach(unit control game)
    configure_file("${root}/benchmark/x86_64/kernels/${unit}.x.in"
                   "${OUTPUT}-${unit}.x" @ONLY)
endforeach()

# Follow the selector guard even when the XOR block appears before it.
compile_body("${OUTPUT}-control.x" pressure_classify4 guards -O3 -march=x86-64-v3 -mabi=sysv_abi)
find_program(PYTHON NAMES python3 python REQUIRED)
execute_process(COMMAND "${PYTHON}" -B
                "${CMAKE_CURRENT_LIST_DIR}/../../support/assembly_flow_checks.py"
                "${OUTPUT}-guards.s" pressure_classify4
    RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${error}\n${guards}")
endif()

# A copy before the branch already initialized the in-place negation.
compile_body("${OUTPUT}-game.x" pressure_game_fixed bounce -O2 -march=x86-64-v3 -mabi=sysv_abi)
string(REGEX MATCH "movl\t([^,]+), ([^\n]+)\n\tmovl\t[^\n]+\n\tjns\t" copies "${bounce}")
if(NOT copies STREQUAL "")
    set(duplicate "movl\t${CMAKE_MATCH_1}, ${CMAKE_MATCH_2}\n\tnegl\t${CMAKE_MATCH_2}")
    string(FIND "${bounce}" "${duplicate}" repeated)
    if(NOT repeated EQUAL -1)
        message(FATAL_ERROR "bounce arm repeats its incoming PHI copy\n${bounce}")
    endif()
endif()

# The size preset can keep the loop constant local and avoid two saves.
compile_body("${root}/test/middle/record_loops.x" integrate36 size_loop -Os)
# Ignore immediate transfers, but reject a register save.
if(size_loop MATCHES "\tpushq\t%")
    message(FATAL_ERROR "size-oriented constant motion introduced a save\n${size_loop}")
endif()

# The O2 collision loop has four 256-bit lane-index constants and four
# scalar PHI literals. At most one value of the loop has a spill home: an
# index vector or the contact count.
execute_process(COMMAND "${CC}" -S -O2 -target x86_64-unknown-linux-gnu
        -march=x86-64-v3 -mabi=sysv_abi --print-machine-after=final
        "${OUTPUT}-game.x" -o "${OUTPUT}-collision.s"
    RESULT_VARIABLE status ERROR_VARIABLE machine)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "collision compilation failed\n${machine}")
endif()
string(FIND "${machine}" "\nfunction pressure_game_collide\n" start)
if(start LESS 0)
    message(FATAL_ERROR "missing collision machine function")
endif()
string(SUBSTRING "${machine}" ${start} -1 collision)
# Frame slots precede the prologue and the selected instructions.
string(FIND "${collision}" "\n  prologue" end)
string(SUBSTRING "${collision}" 0 ${end} frame)
string(REGEX MATCHALL "spill size 32 align [0-9]+ offset [^\n]*spill-for" vectors "${frame}")
list(LENGTH vectors vector_count)
# The packed reduction can carry the integer contact count through a slot.
# Identify it by the consuming addition so spills of f32 literals still fail.
string(REGEX MATCHALL "slot[0-9]+ spill size 4 align [0-9]+ offset [^\n]*spill-for" words "${frame}")
list(LENGTH words word_count)
math(EXPR home_count "${word_count} + ${vector_count}")
if(home_count GREATER 1)
    message(FATAL_ERROR "multiple collision spill homes\n${frame}")
elseif(word_count EQUAL 1)
    string(REGEX MATCH "^slot[0-9]+" slot "${words}")
    if(NOT collision MATCHES "x86[.]simd[.]addl ${slot}:i32,")
        message(FATAL_ERROR "unexpected collision spill ${slot}\n${frame}")
    endif()
endif()

compile_body("${SOURCE}" scaled_rows rows
             -O2 -g -ffp-contract=off -mno-avx -mabi=sysv_abi)
string(REGEX MATCHALL "\tmovaps\t" row_copies "${rows}")
list(LENGTH row_copies row_copy_count)
if(row_copy_count GREATER 13)
    message(FATAL_ERROR "multi-use PHI literals cost ${row_copy_count} SIMD copies\n${rows}")
endif()

function(check_comparison abi level limit)
    compile_body("${root}/test/backend/machine/narrow_loads.x" compare_pressure comparison
                 -${level} -g -ffp-contract=off -mno-avx -mabi=${abi})
    string(REGEX MATCHALL "[(]%r(sp|bp)[)]" frame_references "${comparison}")
    list(LENGTH frame_references reference_count)
    if(reference_count GREATER limit)
        message(FATAL_ERROR "${abi} ${level} destructive schedule needs ${reference_count} frame operands\n${comparison}")
    endif()
endfunction()

check_comparison(sysv_abi O2 22)
check_comparison(sysv_abi O3 26)
check_comparison(x O2 21)
check_comparison(x O3 20)
# Keeping the Win64 backedge free of a home-to-home swap avoids four moves.
check_comparison(ms_abi O2 23)
check_comparison(ms_abi O3 22)

# Spilling a base at entry and on the tail can be cheaper than repeatedly
# spilling temporary products in the unrolled loop.
compile_body("${SOURCE}" mix_streams mixed -O2 -fno-eval-calls)
string(REGEX REPLACE "\n[^\t\n][^\n]*:\n" ";" blocks "${mixed}")
foreach(block IN LISTS blocks)
    string(REGEX MATCHALL "[(]%r(sp|bp)[)]" frame_operands "${block}")
    list(LENGTH frame_operands frame_count)
    if(frame_count GREATER 14)
        message(FATAL_ERROR "mix_streams block uses ${frame_count} frame operands\n${block}")
    endif()
endforeach()
