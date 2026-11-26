# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

function(read_machine_body function output)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls ${ARGN}
                --print-machine-after=final "${SOURCE}" -o "${OUTPUT}.${function}.s"
        RESULT_VARIABLE status ERROR_VARIABLE dump)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "scratch staging compilation failed\n${dump}")
    endif()
    file(WRITE "${OUTPUT}.${function}.dump" "${dump}")
    string(REGEX MATCH "function ${function}\n[^#]*" body "${dump}")
    set(${output} "${body}" PARENT_SCOPE)
endfunction()

read_machine_body(staged_loads loads -mprofile=n64)
# The high-pressure load has an allocated result with an explicit spill.
# The independent group can still use both high scratch registers.
string(REGEX MATCH "(%[0-9]+:i32[(][$][a-z0-9]+[)]) = mips[.]pointer[.]load[.][^\n]*\n  mips[.]store slot[0-9]+:i32, "
       spill "${loads}")
string(FIND "${loads}" "${spill}${CMAKE_MATCH_1} store" store)
if(NOT spill OR store LESS 0 OR
   NOT loads MATCHES "integer -> [$]t2\n" OR NOT loads MATCHES "integer -> [$]t3\n")
    message(FATAL_ERROR "staged_loads lost its spilled load result or its high scratch colors")
endif()

read_machine_body(staged_select select -target mips-unknown-elf -march=mips32r2 -mabi=o32)
if(NOT select MATCHES "%[0-9]+:i32 = mips[.]select [^\n]*clobbers[(][^\n]*[$]t2:i32" OR
   NOT select MATCHES "integer -> [$]t2\n")
    message(FATAL_ERROR "staged_select lost its staged result or its unrelated t2 allocation")
endif()
