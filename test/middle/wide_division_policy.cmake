# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")
file(WRITE "${OUTPUT}/costs.xm" [=[
cpu "slow-divide" {
    architecture = "mips";
    inherits = "r3000";
    instruction "divu" { latency = 10000; }
}
cpu "no-divide" {
    architecture = "mips";
    inherits = "r3000";
    instruction "divu" { available = false; }
}
]=])
function(check name expect_divide)
    execute_process(COMMAND "${CC}" -target mips-unknown-elf -mabi=o32 -march=r3000
                    --model=${OUTPUT}/costs.xm ${ARGN} -S "${SOURCE}" -o -
                    RESULT_VARIABLE status OUTPUT_VARIABLE asm ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: ${err}")
    endif()
    if(expect_divide AND NOT asm MATCHES "[\t ]divu[\t ]")
        message(FATAL_ERROR "${name}: expected hardware quotient estimates")
    elseif(NOT expect_divide AND asm MATCHES "[\t ]divu[\t ]")
        message(FATAL_ERROR "${name}: expected restoring division")
    endif()
    if(asm MATCHES "[\t ](jal|jalr|bal)[\t ]")
        message(FATAL_ERROR "${name}: unexpected helper call")
    endif()
endfunction()
check(speed TRUE -O2)
check(debug FALSE -O0)
check(debug-enabled TRUE -O0 -fwide-digit-division)
check(speed-disabled FALSE -O2 -fno-wide-digit-division)
check(size FALSE -Os)
check(minimum-size FALSE -Oz)
check(tune FALSE -O2 -mtune=slow-divide)
check(unavailable FALSE -O2 -march=no-divide)
