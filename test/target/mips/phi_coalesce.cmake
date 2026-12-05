# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

set(ABI o32)
set(PREFIX bench_)
configure_file("${SOURCE}" "${OUTPUT}" @ONLY)

# Complete peeling would replace the formatter loop whose exit this checks.
execute_process(COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 -mfix4300
    -ffp-contract=off -fno-peel-loops -fno-unwind-tables -fno-asynchronous-unwind-tables
    "${OUTPUT}" -o -
    RESULT_VARIABLE status OUTPUT_VARIABLE code ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${error}")
endif()

string(REGEX MATCH "bench_game_decimal:\n[^\r]*[.]end bench_game_decimal" body "${code}")
string(FIND "${body}" "\tmultu\t" first_quotient)
if(first_quotient LESS 0)
    message(FATAL_ERROR "expected reciprocal multiplication in the first formatter loop")
endif()
string(SUBSTRING "${body}" "${first_quotient}" -1 formatter)
string(REGEX MATCH "\n[\t ]+b(eq|ne)l?[\t ][^\n]*\n[^\n]*" exit "${formatter}")
# The loop either exits through a branch whose slot holds the counter
# update, or continues through a likely back branch whose annulled slot
# holds the PHI copy, so the exit runs no copy either way.
if(NOT exit MATCHES "beq[\t ]+[^\n]+\n[\t ]+addiu[\t ][^\n]+,1$" AND
   NOT exit MATCHES "bnel[\t ]+[^\n]+\n[\t ]+move[\t ][^\n]+$")
    message(FATAL_ERROR "expected the first formatter loop to exit without a PHI copy\n${exit}")
endif()
