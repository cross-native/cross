# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# File-scope $::eval items: their order across inputs and groups, standard
# and declared outputs, the calling rule of $::io::write, effects never
# running outside an item, and cc without an output as a script.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE_DIR OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} is required")
    endif()
endforeach()
file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}/script")
set(target -target x86_64-unknown-linux-gnu)

# Runs cc in the empty directory script/, so that a script writes nothing
# else there.
function(run name expected_status expected_out)
    execute_process(COMMAND "${CC}" ${target} ${ARGN}
        WORKING_DIRECTORY "${OUTPUT}/script"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(expected_status EQUAL 0 AND NOT status EQUAL 0 OR
       NOT expected_status EQUAL 0 AND status EQUAL 0)
        message(FATAL_ERROR "${name}: exit status ${status}\n${out}\n${err}")
    endif()
    if(NOT out STREQUAL expected_out)
        message(FATAL_ERROR "${name}: standard output\n${out}\nexpected\n${expected_out}")
    endif()
    set(err "${err}" PARENT_SCOPE)
endfunction()

function(expect_error name pattern)
    if(NOT err MATCHES "${pattern}")
        message(FATAL_ERROR "${name}: expected ${pattern}\n${err}")
    endif()
endfunction()

# Items run in command-line order of their inputs, whatever their groups,
# then in source order; a macro's item runs at its invocation.
set(one "one: first\none: later\n")
set(two "two: first\ntwo: namespace\ntwo: macro\n")
run(order 0 "${two}${one}" "${SOURCE_DIR}/order_two.x" "${SOURCE_DIR}/order_one.x")
run(groups 0 "${one}${two}${one}" app=${SOURCE_DIR}/order_one.x
    "${SOURCE_DIR}/order_two.x" app=${SOURCE_DIR}/order_one.x)
file(GLOB written "${OUTPUT}/script/*")
if(written)
    message(FATAL_ERROR "a script wrote ${written}")
endif()

# A declared output receives the bytes of each write in order; an output
# that nothing writes is still written, empty.
run(outputs 0 "stdout\n" "${SOURCE_DIR}/outputs.x"
    -o data=${OUTPUT}/data.bin -o empty=${OUTPUT}/empty.bin)
file(READ "${OUTPUT}/data.bin" bytes HEX)
if(NOT bytes STREQUAL "00ff0d0a78007461696c")
    message(FATAL_ERROR "outputs: data.bin holds ${bytes}")
endif()
file(SIZE "${OUTPUT}/empty.bin" size)
if(NOT size EQUAL 0)
    message(FATAL_ERROR "outputs: empty.bin holds ${size} bytes")
endif()
# With -c, the items run and the object is written too; -MD names the
# declared output as a target and the embedded file as a prerequisite.
run(object 0 "stdout\n" -c "${SOURCE_DIR}/outputs.x" -o ${OUTPUT}/outputs.o
    -o data=${OUTPUT}/object.bin -MD -MF ${OUTPUT}/outputs.d)
file(READ "${OUTPUT}/object.bin" bytes HEX)
if(NOT EXISTS "${OUTPUT}/outputs.o" OR NOT bytes STREQUAL "00ff0d0a78007461696c")
    message(FATAL_ERROR "object: missing object or output ${bytes}")
endif()
file(READ "${OUTPUT}/outputs.d" rule)
if(NOT rule MATCHES "outputs\\.o .*object\\.bin:")
    message(FATAL_ERROR "object: dependency targets\n${rule}")
endif()
run(script_dependencies 0 "one: first\none: later\n" "${SOURCE_DIR}/order_one.x"
    -o data=${OUTPUT}/unused.bin -MD -MF ${OUTPUT}/script.d)
file(READ "${OUTPUT}/script.d" rule)
if(NOT rule MATCHES "^[^ ]*unused\\.bin: [^\n]*order_one\\.x [^\n]*later\\.txt")
    message(FATAL_ERROR "script: dependency rule\n${rule}")
endif()

run(undeclared 1 "" "${SOURCE_DIR}/undeclared.x")
expect_error(undeclared "undeclared\\.x:4:22: error: output 'missing' is not declared; declare it with -o missing=FILE")

# The calling rule: an ordinary function may not call $::io::write.
run(ordinary 1 "" -S "${SOURCE_DIR}/ordinary.x" -o ${OUTPUT}/ordinary.s)
expect_error(ordinary "ordinary\\.x:6:5: error: \\$::io::write can be called only in an eval_only function or a file-scope \\$::eval item")

# Effects never run outside an item, so none runs when runtime code or a
# static initializer evaluates an eval-only call.
foreach(case runtime initializer)
    run(${case} 1 "" -S "${SOURCE_DIR}/${case}.x" -o ${OUTPUT}/${case}.s)
    expect_error(${case} "${case}\\.x:7:5: error: \\$::io::write runs only while a file-scope \\$::eval item is evaluated")
endforeach()

# A static function that only an item calls is not unused.
run(used 0 "" -Wall -Werror "${SOURCE_DIR}/used.x")

# An item may evaluate an ordinary function that runtime code also uses.
run(folded 0 "6\n" -S -O2 "${SOURCE_DIR}/folded.x" -o ${OUTPUT}/folded.s)
file(READ "${OUTPUT}/folded.s" assembly)
if(NOT assembly MATCHES "runtime:")
    message(FATAL_ERROR "folded: runtime function missing")
endif()

# A failing item stops the later ones, and no declared output is written.
run(failing 1 "before\n" "${SOURCE_DIR}/failing.x" -o data=${OUTPUT}/failing.bin)
expect_error(failing "failing\\.x:8:44: error: division by zero")
if(EXISTS "${OUTPUT}/failing.bin")
    message(FATAL_ERROR "failing: a declared output was written")
endif()
