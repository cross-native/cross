# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The assembly of call_split.x: optimizing for speed (O2, O3), the table's
# address, which the loop's calls would clobber in a caller-saved register,
# comes back from its frame home where the loop reads it, not after each
# call; for size (Os), its saves and restores around the calls replace the
# reloads at the tail's many uses. A constant can move out of the loop at
# either goal when the private calls leave a volatile register free.
# Cross as and llvm-mc encode the results alike.

cmake_minimum_required(VERSION 3.20)

foreach(required CC AS SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(check_hash text hoisted level)
    string(REGEX MATCH "\n[_a-z0-9]+_run_hash:[^;]*[.]size [^\n]*_run_hash" body "${text}")
    string(FIND "${body}" "#0xa5c1, lsl #16" materialize)
    string(FIND "${body}" "\tbl " call)
    if(materialize LESS 0 OR call LESS 0 OR
       (hoisted AND materialize GREATER call) OR
       (NOT hoisted AND materialize LESS call))
        message(FATAL_ERROR "${level}: unexpected placement of the multiplication constant\n${body}")
    endif()
endfunction()

foreach(level O2 O3 Os)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -${level} -S "${SOURCE}" -o "${OUTPUT}/${level}.s"
                    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${level}: cc failed\n${out}${err}")
    endif()
    file(READ "${OUTPUT}/${level}.s" text)
    check_hash("${text}" TRUE "${level}")
    string(REGEX MATCH "\n[_a-z0-9]*_run:\n" label "${text}")
    string(FIND "${text}" "${label}" begin)
    string(SUBSTRING "${text}" ${begin} -1 text)
    string(FIND "${text}" "\n.size " end)
    string(SUBSTRING "${text}" 0 ${end} text)
    string(REGEX MATCHALL "\tldr x[0-9]+, \\[sp" reloads "${text}")
    list(LENGTH reloads count)
    if(level STREQUAL "Os")
        if(NOT count LESS 16)
            message(FATAL_ERROR "Os: run reloads from its frame ${count} times\n${text}")
        endif()
    elseif(text MATCHES "\tbl [^\n]*_(step|mix|fold)\n\tldr x[0-9]+, \\[sp")
        message(FATAL_ERROR "${level}: run reloads an address after a call\n${text}")
    endif()
    execute_process(COMMAND "${AS}" -target aarch64-none-elf "${OUTPUT}/${level}.s" -o "${OUTPUT}/${level}.o"
                    RESULT_VARIABLE status ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "as rejected the ${level} assembly\n${err}")
    endif()
    find_program(LLVM_MC NAMES llvm-mc)
    find_program(PYTHON NAMES python3 python)
    if(LLVM_MC AND PYTHON)
        execute_process(COMMAND "${LLVM_MC}" --triple=aarch64 --filetype=obj "${OUTPUT}/${level}.s"
                                -o "${OUTPUT}/${level}.mc.o"
                        RESULT_VARIABLE status ERROR_VARIABLE err)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "llvm-mc rejected the ${level} assembly\n${err}")
        endif()
        execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/../assembler/compare.py"
                                "${OUTPUT}/${level}.o" "${OUTPUT}/${level}.mc.o"
                        RESULT_VARIABLE status OUTPUT_VARIABLE differences)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "as and llvm-mc objects of ${level} differ:\n${differences}")
        endif()
    endif()
endforeach()

# With callee preservation summaries disabled, the loop calls force a
# frame home. The unrolled tail reads that home throughout one region.
execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 -fno-ipa-ra
                        -fcheck-machine-writes -S "${SOURCE}" -o "${OUTPUT}/pressure.s"
                COMMAND_ERROR_IS_FATAL ANY)
file(READ "${OUTPUT}/pressure.s" pressure)
check_hash("${pressure}" FALSE "O2 -fno-ipa-ra")
string(REGEX MATCH "\n[_a-z0-9]*_run:\n" label "${pressure}")
string(FIND "${pressure}" "${label}" begin)
string(SUBSTRING "${pressure}" ${begin} -1 rest)
string(FIND "${rest}" "\n.size " end)
string(SUBSTRING "${rest}" 0 ${end} body)
string(REGEX MATCHALL "\tldr x[0-9]+, \\[sp" reloads "${body}")
list(LENGTH reloads count)
if(count GREATER 6 OR body MATCHES "\tbl [^\n]*_(step|mix|fold)\n\tldr x[0-9]+, \\[sp")
    message(FATAL_ERROR "redundant reloads in run under call pressure\n${body}")
endif()
