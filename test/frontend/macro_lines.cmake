# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A function-like macro invocation ends at its matching parenthesis, even
# when its arguments or its opening parenthesis are on later lines.
cmake_minimum_required(VERSION 3.20)

foreach(required CPP CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

execute_process(COMMAND "${CPP}" "${SOURCE}" -o "${OUTPUT}.i"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "cpp failed\n${out}\n${err}")
endif()
file(READ "${OUTPUT}.i" expanded)
foreach(pattern "TWICE" "PICK" "NAMED" "has_include")
    if(expanded MATCHES "${pattern}")
        message(FATAL_ERROR "invocation of ${pattern} was not expanded\n${expanded}")
    endif()
endforeach()
if(NOT expanded MATCHES "after_spans = 17;" OR
   NOT expanded MATCHES "#line 17 \"[^\"]*macro_lines[.]x\"")
    message(FATAL_ERROR "lines after the invocations lost their positions\n${expanded}")
endif()

execute_process(COMMAND "${CC}" -S -target x86_64-unknown-linux-gnu "${SOURCE}"
    -o "${OUTPUT}.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "cc failed\n${out}\n${err}")
endif()
file(READ "${OUTPUT}.s" assembly)
foreach(pair "spanning;14" "nested;10" "parenthesis_below;6" "queried;1"
             "after_spans;17" "case_one;20" "case_two;30" "case_other;2"
             "split_size;4")
    list(GET pair 0 name)
    list(GET pair 1 value)
    if(NOT assembly MATCHES "\n${name}:\n\t[.]long ${value}\n")
        message(FATAL_ERROR "${name} is not ${value}\n${assembly}")
    endif()
endforeach()

function(reject name source)
    file(WRITE "${OUTPUT}.${name}.x" "${source}")
    execute_process(COMMAND "${CPP}" "${OUTPUT}.${name}.x" -o "${OUTPUT}.${name}.i"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(status EQUAL 0 OR NOT err MATCHES
       "${name}[.]x:2:[0-9]+: error: unterminated argument list invoking macro 'TWICE'")
        message(FATAL_ERROR "${name} was accepted\n${out}\n${err}")
    endif()
endfunction()
reject(end_of_input "#define TWICE(x) ((x) + (x))\nglobal i32 value = TWICE(1 +\n")
reject(directive "#define TWICE(x) ((x) + (x))\nglobal i32 value = TWICE(1 +\n#define OTHER 2\n2);\n")

# Diagnostics name written columns: tokens after a macro, a comment, or a line
# splice keep their own, and an expansion's tokens take the invocation's.
function(check_columns input name)
    foreach(form source cpp cc)
        if(form STREQUAL source)
            set(file "${input}")
        else()
            set(file "${OUTPUT}.${name}.${form}.i")
            if(form STREQUAL cpp)
                set(preprocess "${CPP}")
            else()
                set(preprocess "${CC}" -E)
            endif()
            execute_process(COMMAND ${preprocess} -target x86_64-unknown-linux-gnu
                "${input}" -o "${file}" RESULT_VARIABLE status ERROR_VARIABLE err)
            if(NOT status EQUAL 0)
                message(FATAL_ERROR "${form} could not preprocess ${input}\n${err}")
            endif()
        endif()
        execute_process(COMMAND "${CC}" -S -target x86_64-unknown-linux-gnu
            "${file}" -o "${OUTPUT}.columns.s"
            RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
        foreach(location IN LISTS ARGN)
            if(NOT status EQUAL 1 OR NOT err MATCHES "${location}")
                message(FATAL_ERROR "${form} diagnostic lacks ${location}\n${out}\n${err}")
            endif()
        endforeach()
    endforeach()
endfunction()

get_filename_component(directory "${SOURCE}" DIRECTORY)
check_columns("${directory}/macro_columns.x" columns
    "macro_columns[.]x:10:36: error: record has no member named 'first'"
    "macro_columns[.]x:13:46: error: unresolved name 'second'"
    "macro_columns[.]x:17:24: error: record has no member named 'third'"
    "macro_columns[.]x:21:6: error: record has no member named 'fourth'")
file(WRITE "${OUTPUT}.expansion.x"
    "#define BAD (1 +)\nglobal i32 value() { return 2 * BAD; }\n")
check_columns("${OUTPUT}.expansion.x" expansion
    "expansion[.]x:2:33: error: expected expression")

file(WRITE "${OUTPUT}.presumed.x" [=[#define ONE (1)
#line 2147483647 "logical\"name.x"
global i32 value() {
    return ONE + missing;
}
]=])
check_columns("${OUTPUT}.presumed.x" presumed
    "logical\"name[.]x:2147483648:18: error: unresolved name 'missing'")
configure_file("${OUTPUT}.presumed.cc.i" "${OUTPUT}.replay.x" COPYONLY)
execute_process(COMMAND "${CC}" -S -target x86_64-unknown-linux-gnu
    "${OUTPUT}.replay.x" -o "${OUTPUT}.columns.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 1 OR NOT err MATCHES
   "logical\"name[.]x:2147483648:[0-9]+: error: unresolved name 'missing'")
    message(FATAL_ERROR "cc -E output could not be read again as source\n${out}\n${err}")
endif()

set(header "${OUTPUT}.join.h")
get_filename_component(header_name "${header}" NAME)
file(WRITE "${header}" "#line 40 \"included.x\"\nglobal i32 value() { return TWICE(1\n")
file(WRITE "${OUTPUT}.join.x"
    "#define TWICE(x) ((x) + (x))\n#line 70 \"other*/name.x\"\n"
    "#include \"${header_name}\"\n+ 2) + missing; }\n")
check_columns("${OUTPUT}.join.x" join
    "other[*]/name[.]x:71:8: error: unresolved name 'missing'")

file(READ "${OUTPUT}.expansion.cpp.i" expanded_columns)
string(REGEX MATCHALL "/[*]@c [^*\n]*[*]/" markers "${expanded_columns}")
list(LENGTH markers count)
if(NOT count EQUAL 1 OR NOT expanded_columns MATCHES "/[*]@c 33![ 0-9:]*[*]/")
    message(FATAL_ERROR "expected one compact marker with default line and file\n${expanded_columns}")
endif()

file(WRITE "${OUTPUT}.invalid-columns.i"
    "#line 9 \"original.x\"\n"
    "/*@c 2 1!:2*/global i32 value = 1;\n")
execute_process(COMMAND "${CC}" -S -target x86_64-unknown-linux-gnu
    "${OUTPUT}.invalid-columns.i" -o "${OUTPUT}.columns.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 1 OR NOT err MATCHES "invalid-columns[.]i:2:1: error: malformed preprocessed column marker")
    message(FATAL_ERROR "out-of-order column markers were accepted\n${out}\n${err}")
endif()
