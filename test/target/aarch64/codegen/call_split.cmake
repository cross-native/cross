# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The assembly of call_split.x: the table's address, which the loop's calls
# would clobber in a caller-saved register, comes back from its frame home
# where the loop reads it, not after each call, at O2 and with the tail
# peeled at O3. Cross as and llvm-mc encode the results alike.

foreach(required CC AS SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

foreach(level O2 O3)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -${level} -S "${SOURCE}" -o "${OUTPUT}/${level}.s"
                    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${level}: cc failed\n${out}${err}")
    endif()
    file(READ "${OUTPUT}/${level}.s" text)
    string(REGEX MATCH "\n[_a-z0-9]*_run:\n" label "${text}")
    string(FIND "${text}" "${label}" begin)
    string(SUBSTRING "${text}" ${begin} -1 text)
    string(FIND "${text}" "\n.size " end)
    string(SUBSTRING "${text}" 0 ${end} text)
    if(text MATCHES "\tbl [^\n]*_(step|mix|fold)\n\tldr x[0-9]+, \\[sp")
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
