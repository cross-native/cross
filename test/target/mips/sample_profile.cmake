# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# sample_profile.x under -fprofile-sample-use, on the VR4300 (o32) and under
# n64: with sample_profile_hot.prof, where every lookup misses its memo,
# lookup saves preserved registers and stores nothing around its call; with
# sample_profile_cold.prof, and without a profile, it saves none and stores
# its arguments around the call. one_way saves registers only after its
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
        if(variant STREQUAL "hot")
            if(NOT before MATCHES "${saved}" OR before MATCHES "${argument}")
                message(FATAL_ERROR
                    "${name} ${variant} lookup splits its values around the call\n${body}")
            endif()
        elseif(before MATCHES "${saved}" OR NOT before MATCHES "${argument}")
            message(FATAL_ERROR
                "${name} ${variant} lookup keeps its values in preserved registers\n${body}")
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

# Discriminators: test_entry's loop runs its line in several blocks.
foreach(config "vr4300|-mprofile=vr4300-o32" "x86_64|-target;x86_64-unknown-linux-gnu")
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
