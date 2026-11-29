# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

execute_process(COMMAND "${CC}" -S -O2 -mprofile=n64 -fno-eval-calls "${SOURCE}" -o -
    RESULT_VARIABLE status OUTPUT_VARIABLE code ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${error}")
endif()
string(REGEX MATCH "digest:\n[^\r]*[.]end digest" body "${code}")
string(REGEX MATCHALL "\\(\\$sp\\)" accesses "${body}")
list(LENGTH accesses count)
if(NOT body MATCHES "sqrt[.]s" OR NOT body MATCHES "\\$t[0-3][,\n]" OR count GREATER 14)
    message(FATAL_ERROR "registry form prevented scratch coloring (${count} stack accesses)")
endif()
