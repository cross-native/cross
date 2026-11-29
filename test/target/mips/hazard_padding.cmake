# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")

function(compile cpu code)
    execute_process(COMMAND "${CC}" -S -target mips-unknown-elf -mabi=o32 "-march=${cpu}"
                            -O2 -fno-schedule-insns2 -fno-delayed-branch "${SOURCE}" -o "${OUTPUT}/${cpu}.s"
                    RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${cpu}: ${errors}")
    endif()
    file(READ "${OUTPUT}/${cpu}.s" text)
    set(${code} "${text}" PARENT_SCOPE)
endfunction()

compile(r3000 mips1)
if(NOT mips1 MATCHES "	ctc1	[^\n]*\n	nop\n	add[.]s	")
    message(FATAL_ERROR "R3000 must separate CTC1 from the next FPU operation\n${mips1}")
endif()

compile(vr4300 mips3)
# The slot runs first. The caller then assumes one instruction of
# store-to-cache separation at the continuation, which still needs a NOP.
if(NOT mips3 MATCHES "	jal	external_step\n	nop\n	nop\n	cache	17,")
    message(FATAL_ERROR "VR4300 must pad the call continuation before CACHE\n${mips3}")
endif()

foreach(cpu mips32r2 mips32r6)
    compile("${cpu}" code)
    if(NOT code MATCHES "	mtc0	[^\n]*\n	ehb\n	beq	")
        message(FATAL_ERROR "${cpu} must use EHB before the branch\n${code}")
    endif()
    execute_process(COMMAND "${AS}" -target mips-unknown-elf -mabi=o32 "-march=${cpu}"
                            "${OUTPUT}/${cpu}.s" -o "${OUTPUT}/${cpu}.o"
                    RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${cpu}: EHB and the branch must encode\n${errors}")
    endif()
endforeach()

# Add only space before MTC0, after the back target. In the compiler's
# sequence, MTC0 and three hazard words precede BEQ. The displacement from
# PC+4 is therefore -(space / 4 + 5) words.
set(padded "	mtc0	$a0,$12\n	nop\n	nop\n	nop\n	beq	")
string(FIND "${mips1}" "${padded}" start)
if(start EQUAL -1)
    message(FATAL_ERROR "R3000 branch is missing its three CP0 hazard words\n${mips1}")
endif()
foreach(space 131052 131056)
    string(REPLACE "${padded}" ".space ${space}\n${padded}" code "${mips1}")
    file(WRITE "${OUTPUT}/range-${space}.s" "${code}")
    execute_process(COMMAND "${AS}" -mprofile=r3000-o32 "${OUTPUT}/range-${space}.s"
                            -o "${OUTPUT}/range-${space}.o"
                    RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(space EQUAL 131052)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "The signed branch displacement limit must encode\n${errors}")
        endif()
    elseif(status EQUAL 0 OR NOT errors MATCHES "branch target is out of range")
        message(FATAL_ERROR "One word past the limit must be diagnosed\n${errors}")
    endif()
endforeach()
