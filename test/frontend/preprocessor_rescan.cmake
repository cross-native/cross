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
# A parameter that ends a qualified name is replaced, and `::` pastes to a
# name; both stringify without spaces.
foreach(text "qualified_parameter: \"dbg::hook::dprintf\"" "qualified_paste: \"dbg::hook::dprintf\"")
    string(FIND "${actual}" "${text}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "missing '${text}':\n${actual}")
    endif()
endforeach()
# Other pastes must still form one preprocessing token.
file(WRITE "${OUTPUT}.paste.x" "#define JOIN(a, b) a##b\nJOIN(::, ::)\n")
execute_process(COMMAND "${CPP}" "${OUTPUT}.paste.x" -o "${OUTPUT}.paste.i"
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(status EQUAL 0 OR NOT stderr MATCHES "## does not form one preprocessing token")
    message(FATAL_ERROR "pasting :: to :: was accepted: ${stderr}")
endif()
foreach(name actual expected)
    string(REGEX REPLACE "[ \t\r\n]+" "" ${name} "${${name}}")
endforeach()
if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "macro tokens differ\nexpected: ${expected}\nactual: ${actual}")
endif()
