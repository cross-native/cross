# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

function(check case pattern)
    execute_process(COMMAND "${CC}" -mprofile=vr4300-o32 -mfp32 -modd-spreg -O0
        --model=${MODEL} -D${case} -S "${SOURCE}" -o "${OUTPUT}-${case}.s"
        RESULT_VARIABLE status ERROR_VARIABLE err)
    if(status EQUAL 0 OR NOT err MATCHES "manual_register_errors.x:[0-9]+:[0-9]+: error: ${pattern}")
        message(FATAL_ERROR "${case}: ${err}")
    endif()
endfunction()
check(INPUT "overlapping MIPS input")
check(OUTPUT "overlapping MIPS output")
check(PAIR "overlapping MIPS input")
check(BOUND_PAIR "overlapping MIPS hard register objects")
check(PRESERVED "manual MIPS output register is preserved")
check(WRONG_CLASS "manual MIPS input requires")
check(OWNED "manual MIPS input requires")
check(CUSTOM "manual MIPS output register is preserved")
check(SPECIAL "manual MIPS function writes .* outside its clobber contract")
check(HIDDEN_INPUT "overlapping MIPS input")
check(HIDDEN_OUTPUT "overlapping MIPS output")
check(SPECIAL_CALL "manual MIPS function calls .* outside its clobber contract")
check(TWICE_CALL "manual MIPS function calls an interface that clobbers 'hi'")
check(FLAGS_CALL "manual MIPS function calls an interface that clobbers 'flags'")
check(STACK_OVERLAP "overlapping MIPS manual stack endpoints")
check(STACK_ALIGNMENT "MIPS manual stack endpoint offset is not naturally aligned")
check(ADDRESS_OVERLAP "overlapping MIPS input")
check(VARIADIC_STACK "manual endpoint overlaps the unnamed stack argument area")
check(VARIADIC_ADDRESS "manual endpoint overlaps an unnamed argument register")

# Six result words exceed x32's result registers, so the automatic result
# takes the hidden pointer beside the manual inputs.
execute_process(COMMAND "${CC}" -target mips-unknown-elf -march=mips32r2 -O2
    -DAUTOMATIC_RESULT -S "${SOURCE}" -o "${OUTPUT}-automatic-result.s"
    RESULT_VARIABLE status ERROR_VARIABLE err)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "AUTOMATIC_RESULT: ${err}")
endif()
execute_process(COMMAND "${CC}" -target mips-unknown-elf -march=mips32r2 -O2
    -DEXPLICIT_RESULT -S "${SOURCE}" -o "${OUTPUT}-explicit-result.s"
    RESULT_VARIABLE status ERROR_VARIABLE err)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "EXPLICIT_RESULT: ${err}")
endif()
