# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Links SOURCE, which CC compiles with CC_FLAGS, and C_SOURCE, which CLANG
# compiles, into a host program whose main must return 0.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE C_SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
if(NOT DEFINED CLANG OR NOT EXISTS "${CLANG}")
    message(STATUS "skipping: Clang is required")
    return()
endif()
file(MAKE_DIRECTORY "${OUTPUT}")

function(run_checked label)
    execute_process(COMMAND ${ARGN}
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed (${status})\n${stdout}\n${stderr}")
    endif()
endfunction()

run_checked(compile "${CC}" ${CC_FLAGS} -c "${SOURCE}" -o "${OUTPUT}/cross.o")
run_checked(clang "${CLANG}" -O2 -c "${C_SOURCE}" -o "${OUTPUT}/c.o")
run_checked(link "${CLANG}" "${OUTPUT}/cross.o" "${OUTPUT}/c.o" -o "${OUTPUT}/program")
run_checked(run "${OUTPUT}/program")
