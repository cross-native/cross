# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(check_masks assembly function expected)
    count_matches("${assembly}" ${function} "\tandi\t[^\n]*,65535" ${expected})
endfunction()

function(count_matches assembly function pattern expected)
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.end ${function}\n" end)
    if(start LESS 0 OR end LESS start)
        message(FATAL_ERROR "missing ${function}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} body)
    string(REGEX MATCHALL "${pattern}" matches "${body}")
    list(LENGTH matches actual)
    if(NOT actual EQUAL expected)
        message(FATAL_ERROR "expected ${expected} of ${pattern} in ${function}\n${body}")
    endif()
endfunction()

function(check_target name captures positive negative and_masks)
    # Count the masks in the function that selected them.
    execute_process(COMMAND "${CC}" -Oz -fno-eval-calls -fno-merge-function-tails -S ${ARGN} "${SOURCE}"
                            -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} failed to compile\n${stderr}")
    endif()
    file(READ "${OUTPUT}-${name}.s" assembly)
    check_masks("${assembly}" read_half ${captures})
    check_masks("${assembly}" positive_remainder ${positive})
    check_masks("${assembly}" negative_remainder ${negative})
    check_masks("${assembly}" narrow_and ${and_masks})
    if(name STREQUAL "no-combine")
        count_matches("${assembly}" packed "(sra|seh)[\t ]" 1)
    else()
        count_matches("${assembly}" packed "(sra|seh)[\t ]" 0)
    endif()
    if(name STREQUAL "vr4300")
        count_matches("${assembly}" joined_words "\tds(ll|rl|ra)32\t" 0)
    endif()
    count_matches("${assembly}" packed_bit "(sra|seh)[\t ]" 1)
    if(name MATCHES "^(vr4300|n64|r3000|r2|r6|n64-r6|allegrex|no-delay)$")
        string(REGEX MATCH "\tjr\t[^\n]+\n\tsrl\t[^\n]+,16\n" filled "${assembly}")
        if((name STREQUAL "no-delay" AND filled) OR
           (NOT name STREQUAL "no-delay" AND NOT filled))
            message(FATAL_ERROR "${name}: unexpected return slot for high_half")
        endif()
    endif()
endfunction()

check_target(vr4300 0 1 1 0 -mprofile=vr4300-o32)
check_target(n64 0 1 1 0 -mprofile=mips64-n64)
check_target(r3000 0 1 1 0 -mprofile=r3000-o32)
check_target(r2 0 1 1 0 -target mips-unknown-elf -mabi=o32 -march=mips32r2)
check_target(r6 0 1 1 0 -target mips-unknown-elf -mabi=o32 -march=mips32r6)
check_target(n64-r6 0 1 1 0 -target mips64-unknown-elf -mabi=n64 -march=mips64r6)
check_target(allegrex 0 1 1 0 -mprofile=psp-allegrex)
check_target(no-summary 1 1 1 0 -mprofile=vr4300-o32 -fno-ipa-ra)
check_target(no-combine 2 2 2 0 -mprofile=vr4300-o32 -fno-machine-combine)
check_target(no-delay 0 1 1 0 -mprofile=vr4300-o32 -fno-delayed-branch)

# The join still describes the source value as two words in memory order.
find_program(LLVM_DWARFDUMP NAMES llvm-dwarfdump REQUIRED)
foreach(target mips mipsel)
    set(object "${OUTPUT}-${target}-words.o")
    execute_process(COMMAND "${CC}" -O2 -g -c -target ${target}-unknown-elf
                            -march=vr4300 -mabi=o32 "${SOURCE}" -o "${object}"
                    COMMAND_ERROR_IS_FATAL ANY)
    foreach(variable pair replacement)
        execute_process(COMMAND "${LLVM_DWARFDUMP}" --name=${variable} "${object}"
                        OUTPUT_VARIABLE info COMMAND_ERROR_IS_FATAL ANY)
        if(NOT info MATCHES "DW_OP_piece 0x4[^\n]*DW_OP_piece 0x4")
            message(FATAL_ERROR "${target} lost a word of ${variable}")
        endif()
    endforeach()
endforeach()
