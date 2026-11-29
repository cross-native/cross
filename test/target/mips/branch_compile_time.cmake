# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# One function of 1,500 branches on calls compiles in time about linear in
# its blocks at the speed and size goals; a pass that scans the whole
# function again for each of its blocks or scheduling regions takes minutes.
cmake_minimum_required(VERSION 3.20)

foreach(required CC OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
set(statements 1500)
set(source "")
foreach(helper RANGE 39)
    math(EXPR mask "${helper} + 1")
    string(APPEND source
        "static i32 test${helper}(in i32 a, in i32 b, in i32 c) {\n"
        "    return (a < b && c != ${helper}) || a + c == b || !(b & ${mask});\n"
        "}\n")
endforeach()
string(APPEND source
    "global i32 branches(in i32 x, in i32 y, in i32 z) {\n"
    "    i32 total = 0;\n")
math(EXPR last "${statements} - 1")
foreach(index RANGE ${last})
    math(EXPR helper "(${index} * 17 + 5) % 40")
    math(EXPR other "${index} * 3")
    string(APPEND source
        "    if (test${helper}(x + ${index}, y ^ ${index}, z - ${index})) {\n"
        "        total += ${index};\n"
        "    } else {\n"
        "        total ^= ${other};\n"
        "    }\n")
endforeach()
string(APPEND source "    return total;\n}\n")
file(WRITE "${OUTPUT}.x" "${source}")
foreach(level O2 Os)
    execute_process(
        COMMAND "${CC}" -S -${level} -mprofile=vr4300-o32 "${OUTPUT}.x"
                -o "${OUTPUT}-${level}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr
        TIMEOUT 60)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "-${level}: compilation failed or took more than 60 s: ${status}\n"
            "${stdout}\n${stderr}")
    endif()
endforeach()
