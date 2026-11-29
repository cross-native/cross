# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

execute_process(COMMAND "${CPP}" "${SOURCE}" -o "${OUTPUT}"
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "cpp failed: ${stderr}")
endif()
file(READ "${OUTPUT}" actual)
file(READ "${EXPECTED}" expected)
string(REGEX REPLACE "(^|\n)#line [^\n]*" "\\1" actual "${actual}")
string(REGEX REPLACE "/[*]@c [^*\n]*[*]/" "" actual "${actual}")
# Whitespace between tokens is immaterial; stringification has its own check.
string(FIND "${actual}" "stringify_spaces: \"a + \\\"b\\\\\\\\c\\\"\"" position)
if(position EQUAL -1)
    message(FATAL_ERROR "stringification did not normalize argument spelling:\n${actual}")
endif()
# A variadic argument keeps the space after its comma when stringified.
string(FIND "${actual}" "stringify_variadic: \"x\" \"y, z\"" position)
if(position EQUAL -1)
    message(FATAL_ERROR "variadic stringification lost its spacing:\n${actual}")
endif()
foreach(name actual expected)
    string(REGEX REPLACE "[ \t\r\n]+" "" ${name} "${${name}}")
endforeach()
if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "macro tokens differ\nexpected: ${expected}\nactual: ${actual}")
endif()
