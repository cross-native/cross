# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

function(body name)
    string(FIND "${assembly}" "\n${name}:" start)
    string(FIND "${assembly}" ".size ${name}," end)
    if(start LESS 0 OR end LESS start)
        message(FATAL_ERROR "missing ${name}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    set(text "${text}" PARENT_SCOPE)
endfunction()

function(expect name pattern)
    body(${name})
    if(NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${name} lacks ${pattern}\n${text}")
    endif()
endfunction()

set(FLAGS "-march=cortex-a57 -fno-peel-loops -fcheck-machine-writes")
include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
execute_process(COMMAND "${CC}" -target aarch64-none-elf -march=cortex-a57 -fno-peel-loops -O2
    -S "${SOURCE}" -o - OUTPUT_VARIABLE assembly COMMAND_ERROR_IS_FATAL ANY)

# The shared matrix numbers u32, i32, u64 and i64 divisors in the 500s,
# 600s, 700s and 800s. It checks each against a volatile divisor at runtime.
string(REGEX MATCHALL "\n(quotient|remainder)_[5-8][0-9][0-9]:" labels "${assembly}")
list(LENGTH labels count)
if(count LESS 222)
    message(FATAL_ERROR "incomplete division matrix (${count} functions)")
endif()
foreach(label IN LISTS labels)
    string(REGEX REPLACE "[\n:]" "" name "${label}")
    body(${name})
    if(text MATCHES "\t[us]div ")
        message(FATAL_ERROR "expected a reduced division\n${text}")
    endif()
endforeach()
expect(quotient_502 "\tlsr w")
expect(remainder_502 "\tand w")
expect(quotient_508 "\tumull x")
expect(quotient_508 "\tlsr x[^\n]*#35")
expect(quotient_609 "\tsmull x")
expect(quotient_706 "\tumulh x")
expect(quotient_706 "\tadd x")
expect(quotient_808 "\tsmulh x")
expect(remainder_707 "\tumulh x")
body(digits)
string(REGEX MATCHALL "\tumull " products "${text}")
list(LENGTH products count)
if(NOT count EQUAL 1 OR text MATCHES "\tudiv " OR NOT text MATCHES "\tmsub ")
    message(FATAL_ERROR "expected one shared loop quotient\n${text}")
endif()

# Override just two forms. The other widths keep the inherited prices.
file(WRITE "${OUTPUT}/costs.xm" [=[
cpu "mixed-divides" {
    architecture = "aarch64";
    inherits = "generic";
    instruction "udiv/w" { latency = 1; }
    instruction "sdiv/x" { latency = 1; }
}
]=])
execute_process(COMMAND "${CC}" -target aarch64-none-elf --model=${OUTPUT}/costs.xm
    -mtune=mixed-divides -O2 -fno-machine-combine -S "${SOURCE}" -o -
    OUTPUT_VARIABLE assembly COMMAND_ERROR_IS_FATAL ANY)
foreach(op quotient remainder)
    expect(${op}_508 "\tudiv w")
    expect(${op}_609 "\tsmull x")
    expect(${op}_706 "\tumulh x")
    expect(${op}_808 "\tsdiv x")
endforeach()
