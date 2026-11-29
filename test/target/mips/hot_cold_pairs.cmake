# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# hot_cold_pairs.x with hot_cold_pairs.prof under -freorder-blocks-and-partition
# on the VR4300 (o32, both byte orders) and under n64: each part of each
# function, hot or cold, has a %lo against the expression of each of its
# %hi, and the Cross as and ld assemble and link the o32 objects, one
# section per part, without the warning that an unmatched R_MIPS_HI16
# draws. rejoin keeps a cold part.

cmake_minimum_required(VERSION 3.20)

foreach(required CC AS LD SOURCE PROFILE STARTUP LINKER OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(run name)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE status OUTPUT_VARIABLE stdout
                    ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0 OR stdout MATCHES "warning" OR stderr MATCHES "warning")
        message(FATAL_ERROR "${name} failed or warned\n${stdout}\n${stderr}")
    endif()
endfunction()

# Every %hi(EXPR) between `.ent NAME` and `.end NAME` has a %lo(EXPR) there.
function(check_pairs file)
    file(READ "${file}" text)
    string(REGEX MATCHALL "\n\\.ent [^\n]+" entries "${text}")
    foreach(entry IN LISTS entries)
        string(REPLACE "\n.ent " "" name "${entry}")
        string(FIND "${text}" "\n.ent ${name}\n" start)
        string(FIND "${text}" "\n.end ${name}\n" end)
        math(EXPR length "${end} - ${start}")
        string(SUBSTRING "${text}" ${start} ${length} part)
        string(REGEX MATCHALL "%hi\\([^)]*\\)" highs "${part}")
        foreach(high IN LISTS highs)
            string(REPLACE "%hi(" "%lo(" low "${high}")
            string(FIND "${part}" "${low}" at)
            if(at EQUAL -1)
                message(FATAL_ERROR "${file}: ${name} has ${high} without ${low}\n${part}")
            endif()
        endforeach()
    endforeach()
endfunction()

set(flags -O2 -ffunction-sections -fno-eval-calls "-fprofile-sample-use=${PROFILE}")
foreach(config "o32-b|mips-unknown-elf;-mabi=o32;-march=vr4300"
               "o32-l|mipsel-unknown-elf;-mabi=o32;-march=vr4300"
               "n64|mips64-unknown-elf;-mabi=n64;-march=mips64")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(GET fields 1 triple)
    list(REMOVE_AT fields 0 1)
    set(out "${OUTPUT}.${name}")
    run(${name}-compile "${CC}" -target ${triple} ${fields} ${flags} -S "${SOURCE}"
        -o "${out}.s")
    check_pairs("${out}.s")
    file(READ "${out}.s" assembly)
    if(NOT assembly MATCHES "\nrejoin\\.cold:\n")
        message(FATAL_ERROR "${name}: rejoin has no cold part\n${assembly}")
    endif()
    if(name MATCHES "^o32")
        run(${name}-assemble "${AS}" -target ${triple} ${fields} "${out}.s" -o "${out}.o")
        run(${name}-startup "${AS}" -target ${triple} -mabi=o32 -march=mips3 "${STARTUP}"
            -o "${out}.start.o")
        run(${name}-link "${LD}" -T "${LINKER}" "${out}.start.o" "${out}.o" -o "${out}.elf")
    endif()
endforeach()
