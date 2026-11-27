# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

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
