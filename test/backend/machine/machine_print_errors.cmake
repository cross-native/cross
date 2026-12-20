# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# --print-machine-after rejects names that are no pass or point of the
# target, empty names, and compilations that select no Machine IR.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must be set")
    endif()
endforeach()

function(expect_error description expected)
    execute_process(COMMAND "${CC}" ${ARGN}
                    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(status EQUAL 0)
        message(FATAL_ERROR "${description} was accepted\n${stdout}${stderr}")
    endif()
    string(FIND "${stderr}" "${expected}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "${description} did not report\n  ${expected}\n${stderr}")
    endif()
    set(reported "${stderr}" PARENT_SCOPE)
endfunction()

if(TEST_ARCH STREQUAL "aarch64")
    expect_error("a MIPS pass on AArch64"
        "cc: error: unknown Machine IR pass 'fold-narrow-extensions' in '--print-machine-after'"
        -S -target aarch64-none-elf -O2 "${SOURCE}" -o "${OUTPUT}-aarch64.s"
        --print-machine-after=fold-narrow-extensions)
    return()
endif()

expect_error("a misspelled MIPS pass"
    "cc: error: unknown Machine IR pass 'fold-narow-extensions' in '--print-machine-after'; did you mean 'fold-narrow-extensions'?"
    -S -mprofile=vr4300-o32 -O2 "${SOURCE}" -o "${OUTPUT}-mips.s"
    --print-machine-after=allocation,fold-narow-extensions)
# Each function's pipeline knows the passes; the name is reported once.
string(REGEX MATCHALL "unknown Machine IR pass" reports "${reported}")
list(LENGTH reports count)
if(NOT count EQUAL 1)
    message(FATAL_ERROR "the unknown pass was reported ${count} times\n${reported}")
endif()
expect_error("an empty pass name"
    "cc: error: missing pass name in '--print-machine-after=final,'"
    -S -mprofile=vr4300-o32 "${SOURCE}" -o "${OUTPUT}-empty.s"
    --print-machine-after=final,)
expect_error("a compilation without -S or -c"
    "cc: error: --print-machine-after requires -S or -c"
    -mprofile=vr4300-o32 "${SOURCE}" --print-machine-after=final)
