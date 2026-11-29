# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")
file(WRITE "${OUTPUT}/quotient.x"
    "global u128 quotient(in u128 n, in u128 d) { return n / d; }\n"
    "global u128 narrow(in u64 n, in u64 d) { return (u128)n / (u128)d; }\n")
file(WRITE "${OUTPUT}/costs.xm" [=[
cpu "slow-divide" {
    architecture = "aarch64";
    inherits = "generic";
    instruction "udiv" { latency = 10000; }
}
cpu "no-divide" {
    architecture = "aarch64";
    inherits = "generic";
    instruction "udiv" { available = false; }
}
]=])
function(check name expect_divide)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf
                    --model=${OUTPUT}/costs.xm ${ARGN} -S "${OUTPUT}/quotient.x" -o -
                    RESULT_VARIABLE status OUTPUT_VARIABLE asm ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: ${err}")
    endif()
    string(FIND "${asm}" "\nquotient:" start)
    string(REGEX MATCH "\\.size[ \t]+quotient,[^\n]*" ending "${asm}")
    string(FIND "${asm}" "${ending}" end)
    if(start LESS 0 OR end LESS start OR "${ending}" STREQUAL "")
        message(FATAL_ERROR "${name}: missing quotient function")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${asm}" ${start} ${length} quotient)
    if(name STREQUAL "unavailable" AND asm MATCHES "[\t ]udiv[\t ]")
        message(FATAL_ERROR "${name}: unavailable divider in the narrow shortcut")
    endif()
    if(expect_divide AND (NOT quotient MATCHES "[\t ]udiv[\t ]" OR NOT quotient MATCHES "[\t ]umulh[\t ]"))
        message(FATAL_ERROR "${name}: expected native quotient estimates and product check")
    elseif(NOT expect_divide AND quotient MATCHES "[\t ]udiv[\t ]")
        message(FATAL_ERROR "${name}: expected restoring division")
    endif()
    if(asm MATCHES "[\t ]bl[r]?[\t ]")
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
