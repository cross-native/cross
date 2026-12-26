# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE_DIR OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

function(expect_variadic_error source needle)
    execute_process(
        COMMAND "${CC}" -S "${SOURCE_DIR}/${source}.x"
                -o "${OUTPUT}-${source}.s"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr
    )
    if(status EQUAL 0)
        message(FATAL_ERROR "${source}.x unexpectedly compiled")
    endif()
    string(FIND "${stderr}" "${needle}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR
            "${source}.x did not report '${needle}'\n${stdout}\n${stderr}")
    endif()
endfunction()

expect_variadic_error(after_ellipsis
    "expected ')' after function parameters")
expect_variadic_error(non_input_parameter
    "fixed parameter of a variadic function must use 'in'")
expect_variadic_error(non_variadic_attribute
    "variadic attribute requires a variadic function definition")
expect_variadic_error(unknown_state
    "unknown variadic ABI state 'missing'")
expect_variadic_error(wrong_state_type
    "requires binding type 'u32'")
expect_variadic_error(declaration_binding
    "state bindings are allowed only on a definition")
expect_variadic_error(too_few_arguments
    "requires 1 or more arguments")

set(restart_errors
    "requires a variadic binding of the enclosing definition"
    "requires a variadic binding of the enclosing definition"
    "requires the name of a variadic binding"
    "requires the name of a variadic binding"
    "is not permitted during translation-time evaluation")
foreach(case RANGE 0 4)
    list(GET restart_errors ${case} expected)
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu
        -S "-DCASE=${case}" "${SOURCE_DIR}/restart_errors.x" -o "${OUTPUT}-restart-${case}.s"
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(status EQUAL 0 OR NOT stderr MATCHES "error: [$]::variadic_start ${expected}")
        message(FATAL_ERROR "restart misuse ${case} did not report '${expected}'\n${stderr}")
    endif()
endforeach()

foreach(case RANGE 0 4)
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -O2
        -S "-DCASE=${case}" "${SOURCE_DIR}/manual_errors.x" -o "${OUTPUT}/manual-${case}.s"
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(status EQUAL 0 OR NOT stderr MATCHES
       "manual endpoint overlaps (the variadic count register|an unnamed argument register|a fixed variadic shadow register|the unnamed stack argument area)")
        message(FATAL_ERROR "manual variadic overlap ${case} was not diagnosed\n${stderr}")
    endif()
endforeach()

function(expect_read_error id spelling needle)
    execute_process(
        COMMAND "${CC}" -target x86_64-unknown-linux-gnu -S -Werror=varargs
                "-DCASE=${id}" "-DTYPE=${spelling}" "${SOURCE_DIR}/next_errors.x"
                -o "${OUTPUT}-next.s"
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(status EQUAL 0 OR NOT stderr MATCHES "${needle}")
        message(FATAL_ERROR "variadic read ${id} ${spelling} did not report '${needle}'\n${stderr}")
    endif()
endfunction()
foreach(type bool u8 i8 i16 u16)
    expect_read_error(0 ${type} "read i32 after promotion")
endforeach()
expect_read_error(0 f32 "read f64 after promotion")
expect_read_error(0 void "requires an argument value type")
expect_read_error(1 i32 "requires a variadic cursor pointer")
expect_read_error(2 i32 "expected an iterable variadic cursor")
expect_read_error(3 i32 "returning a variadic cursor")
expect_read_error(4 i32 "returning a variadic cursor")
expect_read_error(5 i32 "no compatible variadic ABI")
expect_read_error(6 i32 "not permitted during translation-time evaluation")
expect_read_error(7 i32 "requires a modifiable pointer")
