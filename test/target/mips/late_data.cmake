# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(cpu r3000 vr4300 mips32r2 mips32r6)
    execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls
        -target mips-unknown-elf -mabi=o32 -march=${cpu}
        --print-machine-after=final "${SOURCE}" -o "${OUTPUT}.${cpu}.s"
        RESULT_VARIABLE status ERROR_VARIABLE dump)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${cpu} compilation failed: ${dump}")
    endif()
    set(words addu)
    if(cpu STREQUAL "mips32r6")
        list(APPEND words mod div rotrv)
    elseif(cpu STREQUAL "mips32r2")
        list(APPEND words div mfhi mflo rotrv)
    else()
        list(APPEND words div mfhi mflo sllv srlv)
    endif()
    if(cpu STREQUAL "mips32r6")
        list(APPEND words cmp.slt.d cmp.eq.d)
    else()
        list(APPEND words c.lt.d c.eq.d)
    endif()
    foreach(word IN LISTS words)
        if(NOT dump MATCHES "mips[.]insn[.]${word} ")
            message(FATAL_ERROR "${cpu} final Machine IR lacks ${word}")
        endif()
    endforeach()
endforeach()

function(check_relocations name source modifiers)
    execute_process(COMMAND "${CC}" -S -O2 --print-machine-after=final
        ${ARGN} "${source}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE dump)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} relocation compilation failed: ${dump}")
    endif()
    foreach(modifier IN LISTS modifiers)
        if(NOT dump MATCHES "@[^,\n]+ reloc[(]${modifier}[)]")
            message(FATAL_ERROR "${name} final Machine IR lacks a symbol field with %${modifier}")
        endif()
    endforeach()
endfunction()

check_relocations(absolute "${SOURCE}" "highest;higher;hi;lo"
    -target mips64-unknown-elf -mabi=n64 -march=mips64 -mcmodel=large)
check_relocations(based "${SOURCE}" "gp_rel"
    -mprofile=vr4300-o32 -mdata-bases=mips-gp)
check_relocations(pic "${PIC_SOURCE}" "got;lo;tprel_hi;tprel_lo;gottprel"
    -target mips-unknown-elf -mabi=o32 -march=vr4300 -fPIC)
check_relocations(n64_pic "${PIC_SOURCE}" "got_page;got_ofst;got_disp;gottprel"
    -target mips64-unknown-elf -mabi=n64 -march=mips64 -fPIC)

execute_process(COMMAND "${CC}" -S -Oz -funwind-tables -mprofile=vr4300-o32
    --print-machine-after=final "${POOL_SOURCE}" -o "${OUTPUT}.pool.s"
    RESULT_VARIABLE status ERROR_VARIABLE dump)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "pool relocation compilation failed: ${dump}")
endif()
foreach(kind float integer)
    foreach(reloc hi lo)
        if(NOT dump MATCHES "${kind}-pool[(][^)]*[)] reloc[(]${reloc}[)]")
            message(FATAL_ERROR "final Machine IR lacks a ${kind} pool field with %${reloc}")
        endif()
    endforeach()
endforeach()
