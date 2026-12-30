# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# sample_profile.x under -fprofile-sample-use, on the VR4300 (o32) and under
# n64. A miss on every run ties the cost of saving a register, so lookup
# keeps its arguments in their ABI registers and splits them at the call.
# A rare miss also favors the split. one_way saves registers only after its
# branch without the hot profile, and before it with the profile, under
# which every run calls. The hot profile's record of a function the program
# does not define and its line that matches nothing change nothing else.
# With -g, rows of one line in different blocks carry different
# discriminators, and the code does not change.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE HOT COLD OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
find_program(LLVM_DWARFDUMP NAMES llvm-dwarfdump REQUIRED)

function(compile name)
    execute_process(
        COMMAND "${CC}" -fno-eval-calls ${ARGN} "${SOURCE}"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
    set(machine "${stderr}" PARENT_SCOPE)
endfunction()

function(function_body file symbol result)
    file(READ "${file}" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${file} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

if(TEST_ARCH STREQUAL "mips")
    # Register names are symbolic except under n64, where they are numeric.
    set(saved "\n\t(sw|sd)\t\\$(s[0-7]|1[6-9]|2[0-3]),")
    set(argument "\n\t(sw|sd)\t\\$(a[0-3]|[4-7]),")

    foreach(config "vr4300|-mprofile=vr4300-o32" "n64|-mprofile=mips64-n64;-mabi=n64")
        string(REPLACE "|" ";" fields "${config}")
        list(GET fields 0 name)
        list(REMOVE_AT fields 0)
        foreach(variant hot cold none)
            set(profile)
            if(variant STREQUAL "hot")
                set(profile "-fprofile-sample-use=${HOT}")
            elseif(variant STREQUAL "cold")
                set(profile "-fprofile-sample-use=${COLD}")
            endif()
            set(assembly "${OUTPUT}.${name}.${variant}.s")
            compile(${name}-${variant} -S -O2 ${fields} ${profile} -o "${assembly}")
            function_body("${assembly}" lookup body)
            string(FIND "${body}" "\n\tjal\tfill" call)
            if(call EQUAL -1)
                message(FATAL_ERROR "${name} ${variant} lookup does not call fill\n${body}")
            endif()
            string(SUBSTRING "${body}" 0 ${call} before)
            if(before MATCHES "${saved}" OR NOT before MATCHES "${argument}")
                message(FATAL_ERROR
                    "${name} ${variant} lookup does not split its arguments around the call")
            endif()
            if(variant STREQUAL "hot" AND before MATCHES "\n\tmove\t")
                message(FATAL_ERROR "${name} copies the hot lookup arguments before their call")
            endif()
            function_body("${assembly}" one_way body)
            string(REGEX MATCH "\n\t(bne|beq)l?\t[^\n]*\n[^\n]*\n" branch "${body}")
            string(FIND "${body}" "${branch}" at)
            if(branch STREQUAL "" OR at EQUAL -1)
                message(FATAL_ERROR "${name} ${variant} one_way has no branch\n${body}")
            endif()
            string(SUBSTRING "${body}" ${at} -1 after)
            if(variant STREQUAL "hot" AND after MATCHES "${saved}")
                message(FATAL_ERROR "${name} ${variant} one_way saves after its branch\n${body}")
            elseif(NOT variant STREQUAL "hot" AND NOT after MATCHES "${saved}")
                message(FATAL_ERROR "${name} ${variant} one_way saves all before its branch\n${body}")
            endif()
        endforeach()
    endforeach()
endif()

# Discriminators: test_entry's loop runs its line in several blocks.
set(configs_mips "vr4300|-mprofile=vr4300-o32")
set(configs_x86_64 "x86_64|-target\;x86_64-unknown-linux-gnu")
foreach(config IN LISTS configs_${TEST_ARCH})
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    compile(${name}-lines -c -g -O2 ${fields} -o "${OUTPUT}.${name}.o")
    execute_process(COMMAND "${LLVM_DWARFDUMP}" --debug-line "${OUTPUT}.${name}.o"
        RESULT_VARIABLE status OUTPUT_VARIABLE lines ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} line table: ${stderr}")
    endif()
    # Columns: address, line, column, file, ISA, discriminator.
    if(NOT lines MATCHES "\n0x[0-9a-f]+ +34 +[0-9]+ +[0-9]+ +[0-9]+ +[1-9]")
        message(FATAL_ERROR "${name} gives no row of line 34 a discriminator\n${lines}")
    endif()
    compile(${name}-plain -S -O2 ${fields} -o "${OUTPUT}.${name}.plain.s")
    compile(${name}-debug -S -g -O2 ${fields} -o "${OUTPUT}.${name}.debug.s")
    foreach(variant plain debug)
        file(STRINGS "${OUTPUT}.${name}.${variant}.s" text REGEX "^\t[^.]")
        set(${variant} "${text}")
    endforeach()
    if(NOT plain STREQUAL debug)
        message(FATAL_ERROR "${name} code changes with -g")
    endif()
endforeach()

if(TEST_ARCH STREQUAL "x86_64")
    return()
endif()

# The two noisy profiles give opposite arms the whole diamond's count.
function(check_counts name profile left right)
    compile(${name} -S -O2 -mprofile=vr4300-o32 "-fprofile-sample-use=${profile}"
            --print-machine-after=selection -o "${OUTPUT}.${name}.s")
    string(REGEX MATCH "\nfunction choose_step\n[^#]*" body "${machine}")
    if(NOT body MATCHES "\nbb1 [^\n]* count ${left}\n" OR
       NOT body MATCHES "\nbb2 [^\n]* count ${right}\n")
        message(FATAL_ERROR "${name}: expected arm counts ${left} and ${right}\n${body}")
    endif()
endfunction()

check_counts(left-inclusive "${HOT}" 2000 8000)
check_counts(right-inclusive "${COLD}" 2000 8000)
# Neither arm can distinguish the paths, or the join contradicts the split.
set(profile "${OUTPUT}.diamond.prof")
file(WRITE "${profile}" "choose_step:30000:10000\n 2: 10000\n 3: 9999\n 5: 10001\n 7: 10000\n")
check_counts(ambiguous "${profile}" 9999 10001)
file(WRITE "${profile}" "choose_step:30000:10000\n 2: 10000\n 3: 9999\n 5: 8000\n 7: 7000\n")
check_counts(disagreeing-join "${profile}" 9999 8000)
file(WRITE "${profile}" "choose_step:30000:10000\n 2: 10000\n 3: 9999\n 7: 10001\n")
check_counts(unobserved-arm "${profile}" 9999 0)
file(WRITE "${profile}" "choose_step:30000:10000\n 2: 10000\n 3: 9800\n 7: 10001\n")
check_counts(observable-remainder "${profile}" 9800 200)

# The sample profile puts the hot destination first, of a jump table and of
# a computed goto.
set(returns "\tli\t\\$v0,")
foreach(variant static disabled profiled)
    set(profile)
    set(order "${returns}11\n.*${returns}77\n")
    set(labels "${returns}11\n.*${returns}22\n.*${returns}33\n")
    if(variant STREQUAL "profiled")
        set(profile "-fprofile-sample-use=${HOT}")
        set(order "${returns}77\n.*${returns}11\n")
        set(labels "${returns}33\n.*${returns}22\n.*${returns}11\n")
    elseif(variant STREQUAL "disabled")
        set(profile "-fprofile-sample-use=${HOT}" -fno-reorder-blocks)
    endif()
    set(assembly "${OUTPUT}.trace.${variant}.s")
    compile(trace-${variant} -S -O2 -mprofile=vr4300-o32
            -fno-reorder-blocks-and-partition ${profile} -o "${assembly}")
    function_body("${assembly}" profiled_choice body)
    if(NOT body MATCHES "${order}")
        message(FATAL_ERROR "${variant} choice has the wrong trace order\n${body}")
    endif()
    function_body("${assembly}" profiled_dispatch body)
    if(NOT body MATCHES "${labels}")
        message(FATAL_ERROR "${variant} dispatch has the wrong label order\n${body}")
    endif()
endforeach()

# An exact call target supplies the loop arm whose line count is zero.
# Its latch must stay hot, while the explicitly unexecuted calls split.
get_filename_component(fixture "${SOURCE}" DIRECTORY)
set(assembly "${OUTPUT}.flow.s")
compile(flow -S -O2 -mprofile=vr4300-o32
        "-fprofile-sample-use=${fixture}/sample_profile_flow.prof"
        --print-machine-after=selection -o "${assembly}")
string(REGEX MATCH "\nfunction profiled_latch\n[^#]*" body "${machine}")
if(NOT body MATCHES "\nbb5 [^\n]* count 120\n")
    message(FATAL_ERROR "flow: expected 120 executions from the call target\n${body}")
endif()
function_body("${assembly}" profiled_latch hot)
function_body("${assembly}" profiled_latch.cold cold)
if(NOT hot MATCHES "\n\taddiu\t[^\n]*,1\n" OR cold MATCHES "\n\taddiu\t[^\n]*,1\n" OR
   NOT cold MATCHES "\n\tjal\tfill\n")
    message(FATAL_ERROR "flow: expected a hot latch and cold error calls\n${hot}\n${cold}")
endif()

# The minor path's four entries are too few to keep it hot on their own.
# A unique neighboring inline record supplies its sampled loop iterations.
# Two plausible records leave only the small entry flow.
file(READ "${fixture}/sample_profile_flow.prof" inline_flow)
set(ambiguous_inline "${OUTPUT}.ambiguous-inline.prof")
file(WRITE "${ambiguous_inline}"
    "${inline_flow} 5: repeated_fill:400\n  3: 160 fill:160\n")
foreach(variant shifted ambiguous)
    set(profile "${fixture}/sample_profile_flow.prof")
    set(expected_cold_calls 1)
    if(variant STREQUAL "ambiguous")
        set(profile "${ambiguous_inline}")
        set(expected_cold_calls 2)
    endif()
    set(assembly "${OUTPUT}.inline-${variant}.s")
    compile(inline-${variant} -S -O2 -mprofile=vr4300-o32 -fno-unroll-loops -fno-peel-loops
            "-fprofile-sample-use=${profile}" --print-machine-after=selection -o "${assembly}")
    string(REGEX MATCH "\nfunction profiled_inline_gap\n[^#]*" body "${machine}")
    if(NOT body MATCHES "\nbb3 [^\n]* count 0\n")
        message(FATAL_ERROR "${variant}: expected the original loop count before partitioning\n${body}")
    endif()
    function_body("${assembly}" profiled_inline_gap.cold cold)
    string(REGEX MATCHALL "\n\tjal\tfill\n" cold_calls "${cold}")
    list(LENGTH cold_calls count)
    if(NOT count EQUAL expected_cold_calls)
        message(FATAL_ERROR "${variant}: expected ${expected_cold_calls} cold calls\n${cold}")
    endif()
endforeach()
