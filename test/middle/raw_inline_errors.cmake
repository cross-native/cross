# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

# Failures in mandatory inlining precede assignment of physical registers.
set(error_case 0)
foreach(pattern
        "requires another matching register in the naked caller's clobber contract"
        "a naked function cannot use an automatic stack object"
        "ordinary calls are not permitted in a naked function"
        "raw_inline call to 'recursive' could not be inlined into the naked function: the call is recursive")
    execute_process(
        COMMAND "${CC}" -S "-DRAW_INLINE_ERROR=${error_case}" "${SOURCE}" -o "${OUTPUT}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr
    )
    if(NOT status EQUAL 1 OR NOT stderr MATCHES "${pattern}")
        message(FATAL_ERROR
            "raw_inline diagnostic is missing '${pattern}'\n${stdout}\n${stderr}")
    endif()
    math(EXPR error_case "${error_case} + 1")
endforeach()

# Aliases are reserved together. A fixed binding stays usable, while a
# clobber may only supply automatic scratch if it has not been reserved.
file(WRITE "${OUTPUT}.fixed.x" [=[
[[raw_inline]] static u64 product(in u64 v) { return (v + 1u64) * (v - 1u64); }
[[naked, clobber("r10", "flags")]]
global void use_scratch(in u64 v "r9", out u64 r "r8") {
    r = product(v);
    $::_ret();
}
[[naked, clobber("flags")]]
global void explicit_operand(inout u64 v "rax") {
    v += 1;
    $::_ret();
}
]=])
execute_process(COMMAND "${CC}" -S -O2 -ffixed-eax "${OUTPUT}.fixed.x" -o "${OUTPUT}.fixed.s"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(status)
    message(FATAL_ERROR "reservation broke an explicit binding\n${errors}")
endif()
execute_process(COMMAND "${CC}" -S -O2 -ffixed-r10d "${OUTPUT}.fixed.x" -o "${OUTPUT}.reserved.s"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 1 OR NOT errors MATCHES "requires another matching register")
    message(FATAL_ERROR "a reserved register supplied automatic scratch\n${errors}")
endif()
