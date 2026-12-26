# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The assembly of machine_passes.x: one division for a quotient and its
# remainder and one address for a record's fields (-fmachine-cse), constants
# out of their loop (-fmove-loop-invariants), no dead values
# (-fmachine-dce), no copies between virtual registers (-fcprop-registers),
# post-indexed accesses (-fpeephole2), and fewer copies of rotating loop
# values (-fschedule-insns); and each without its option. Cross as and llvm-mc
# encode the results alike.

cmake_minimum_required(VERSION 3.20)

foreach(required CC AS SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

# Hold the two-way rotating recurrence fixed when comparing machine passes.
function(compile name)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 -funroll-factor=2 ${ARGN} -S "${SOURCE}"
                            -o "${OUTPUT}/${name}.s"
                    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: cc ${ARGN} failed\n${out}${err}")
    endif()
    file(READ "${OUTPUT}/${name}.s" text)
    set(${name} "${text}" PARENT_SCOPE)
    set(${name}_dump "${err}" PARENT_SCOPE)
endfunction()

# The text of `function`, a static function, from its label to its .size.
function(body text function out)
    string(REGEX MATCH "\n[_a-z0-9]*_${function}:\n" label "${text}")
    if(label STREQUAL "")
        message(FATAL_ERROR "no function ${function}")
    endif()
    string(FIND "${text}" "${label}" begin)
    string(SUBSTRING "${text}" ${begin} -1 rest)
    string(FIND "${rest}" "\n.size " end)
    string(SUBSTRING "${rest}" 0 ${end} result)
    set(${out} "${result}" PARENT_SCOPE)
endfunction()

function(expect name function pattern)
    body("${${name}}" ${function} text)
    if(NOT text MATCHES "\t${pattern}")
        message(FATAL_ERROR "${name}: ${function} lacks /${pattern}/\n${text}")
    endif()
endfunction()

function(reject name function pattern)
    body("${${name}}" ${function} text)
    if(text MATCHES "\t${pattern}")
        message(FATAL_ERROR "${name}: ${function} has /${pattern}/\n${text}")
    endif()
endfunction()

function(count name function pattern expected)
    body("${${name}}" ${function} text)
    string(REGEX MATCHALL "\t${pattern}" found "${text}")
    list(LENGTH found actual)
    if(NOT actual EQUAL expected)
        message(FATAL_ERROR "${name}: ${function} has ${actual}, not ${expected}, of /${pattern}/\n${text}")
    endif()
endfunction()

# Fewer matches of `pattern` in `function` of `name` than of `other`.
function(fewer name other function pattern)
    body("${${name}}" ${function} text)
    string(REGEX MATCHALL "\t${pattern}" found "${text}")
    list(LENGTH found mine)
    body("${${other}}" ${function} text)
    string(REGEX MATCHALL "\t${pattern}" found "${text}")
    list(LENGTH found theirs)
    if(NOT mine LESS theirs)
        message(FATAL_ERROR "${name}: ${function} has ${mine} of /${pattern}/, ${other} ${theirs}")
    endif()
endfunction()

compile(passes --print-machine-after=propagate-copies)
compile(nocse -fno-machine-cse)
compile(nohoist -fno-move-loop-invariants)
compile(nodce -fno-machine-dce)
compile(nocprop --print-machine-after=propagate-copies -fno-cprop-registers)
compile(nopeephole -fno-peephole2)
compile(noschedule -fno-schedule-insns)

count(passes divide_both "udiv " 1)
count(passes divide_signed "sdiv " 1)
count(passes touch "add x[0-9]+, x[0-9]+, [wx][0-9]+, (lsl|uxtw) #3\n" 1)
count(nocse divide_both "udiv " 2)
count(nocse divide_signed "sdiv " 2)
# Selection already shares a record element's address among its accesses.
count(nocse touch "add x[0-9]+, x[0-9]+, [wx][0-9]+, (lsl|uxtw) #3\n" 1)
# Check which side of the loop entry materializes the constants. Address
# induction can insert an endpoint setup block before the first iteration.
function(check_fill_literals name in_loop)
    body("${${name}}" fill text)
    string(REGEX MATCH "\n\tb\\.ne (\\.L[^\n]+)\n" backedge "${text}")
    if(NOT backedge)
        message(FATAL_ERROR "${name}: fill lacks its loop backedge\n${text}")
    endif()
    string(FIND "${text}" "\n${CMAKE_MATCH_1}:\n" start)
    string(FIND "${text}" "${backedge}" end)
    if(start LESS 0 OR start GREATER_EQUAL end)
        message(FATAL_ERROR "${name}: fill lacks the loop backedge target\n${text}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${text}" 0 ${start} entry)
    string(SUBSTRING "${text}" ${start} ${length} loop)
    if(in_loop)
        set(expected "${loop}")
        set(other "${entry}")
    else()
        set(expected "${entry}")
        set(other "${loop}")
    endif()
    if(NOT loop MATCHES "\tmadd " OR NOT expected MATCHES "\tmovk " OR other MATCHES "\tmovk ")
        message(FATAL_ERROR "${name}: fill materializes its loop literals in the wrong block\n${text}")
    endif()
endfunction()
check_fill_literals(passes FALSE)
check_fill_literals(nohoist TRUE)
reject(passes divide_both "movz ")
expect(nodce divide_both "movz ")
reject(passes touch "mov [wx][0-9]+, [wx][0-9]+\n")
# Register coloring can coalesce copies even when propagation is off.
# Check the selected virtual-to-virtual copies before allocation.
foreach(mode passes nocprop)
    string(REGEX MATCH "\nfunction [^\n]+_touch\n[^#]*" chunk "${${mode}_dump}")
    if(NOT chunk)
        message(FATAL_ERROR "missing copy-propagation dump for touch")
    endif()
    set(virtual_copy "%[0-9]+:i[0-9]+ = copy uses\\(%[0-9]+")
    if((mode STREQUAL "passes" AND chunk MATCHES "${virtual_copy}") OR
       (mode STREQUAL "nocprop" AND NOT chunk MATCHES "${virtual_copy}"))
        message(FATAL_ERROR "unexpected virtual copies in ${mode} touch\n${chunk}")
    endif()
endforeach()
expect(passes copy_words "ldr (w[0-9]+), \\[x[0-9]+\\], #4\n\tstr w[0-9]+, \\[x[0-9]+\\], #4\n")
expect(passes copy_words "ldp q[0-9]+, q[0-9]+, \\[x[0-9]+\\], #64\n")
expect(passes copy_words "stp q[0-9]+, q[0-9]+, \\[x[0-9]+\\], #64\n")
expect(passes copy_words "ldr q[0-9]+, \\[x[0-9]+\\], #16\n\tstr q[0-9]+, \\[x[0-9]+\\], #16\n")
reject(passes copy_words "eor x")
expect(passes sum_bytes "ldrb w[0-9]+, \\[x[0-9]+\\], #1\n")
# The only explicit steps count words down in the main and cleanup loops.
count(passes copy_words "sub x[0-9]+, x[0-9]+, #(16|4)\n" 2)
reject(passes copy_words "add x[0-9]+, x[0-9]+, #")
reject(passes sum_bytes "add x[0-9]+, x[0-9]+, #")
foreach(function copy_words sum_bytes)
    reject(nopeephole ${function} "\\], #")
endforeach()
reject(passes rotate_hash "eor x")
fewer(passes noschedule rotate_hash "mov w[0-9]+, w[0-9]+\n")

find_program(PYTHON NAMES python3 python)
find_program(LLVM_MC NAMES llvm-mc)
foreach(name passes nocse nohoist nodce nocprop nopeephole noschedule)
    execute_process(COMMAND "${AS}" -target aarch64-none-elf "${OUTPUT}/${name}.s"
                            -o "${OUTPUT}/${name}.o"
                    RESULT_VARIABLE status ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "as rejected the ${name} assembly\n${err}")
    endif()
    if(PYTHON AND LLVM_MC)
        execute_process(COMMAND "${LLVM_MC}" --triple=aarch64 --filetype=obj "${OUTPUT}/${name}.s"
                                -o "${OUTPUT}/${name}.mc.o"
                        RESULT_VARIABLE status ERROR_VARIABLE err)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "llvm-mc rejected the ${name} assembly\n${err}")
        endif()
        execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/../assembler/compare.py"
                                "${OUTPUT}/${name}.o" "${OUTPUT}/${name}.mc.o"
                        RESULT_VARIABLE status OUTPUT_VARIABLE differences)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "as and llvm-mc objects of ${name} differ:\n${differences}")
        endif()
    endif()
endforeach()
