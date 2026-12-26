# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Under the trapping-fp profile an unused product stays only in a function
# whose floating exception behavior is strict: that of [[fp_exceptions]] on
# its definition, or else -ffp-exception-behavior, or else a profile's
# f.fp-exception-behavior, or else ignore. A helper is inlined only into a
# caller whose behavior is as strict, and an always_inline call across that
# is an error; a masked profile inlines either way. The attribute takes one
# behavior and only on a function definition.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE ERRORS MODEL OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile label)
    execute_process(COMMAND "${CC}" -S -O2 ${ARGN} "${SOURCE}"
                            -o "${OUTPUT}/${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}/${label}.s" assembly)
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

# label function pattern present: the function must (or must not) match.
function(expect label function pattern present)
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.size ${function}," end)
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "${label}: no function ${function}\n${assembly}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    if(present AND NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${label}: ${function} does not match '${pattern}'\n${text}")
    elseif(NOT present AND text MATCHES "${pattern}")
        message(FATAL_ERROR "${label}: ${function} matches '${pattern}'\n${text}")
    endif()
endfunction()

set(trapping "--model=${MODEL}" -mprofile=trapping-fp)
set(x86_flags -target x86_64-unknown-linux-gnu)
set(x86_comparison "\tv?comiss\t")
set(x86_product "\tv?mulss\t")
set(x86_call "\t(call|jmp)\t")
set(mips_flags -target mips-unknown-elf -march=vr4300 -mabi=o32)
set(mips_comparison "\tc[.]lt[.]s\t")
set(mips_product "\tmul[.]s\t")
set(mips_call "\tj(al)?\t")
set(architectures_x86_64 x86)
set(architectures_mips mips)
foreach(architecture IN LISTS architectures_${TEST_ARCH})
    set(flags ${${architecture}_flags})
    set(product "${${architecture}_product}")
    set(comparison "${${architecture}_comparison}")
    set(call "${${architecture}_call}")

    set(label ${architecture}-ignore)
    compile(${label} ${flags} ${trapping})
    expect(${label} discard "${product}" FALSE)
    expect(${label} discard_strict "${product}" TRUE)
    expect(${label} discard_maytrap "${product}" FALSE)
    expect(${label} discard_ignore "${product}" FALSE)
    expect(${label} strict_caller "${call}[^\n]*store_product" FALSE)
    expect(${label} maytrap_caller "${call}[^\n]*store_strictly" TRUE)

    set(label ${architecture}-strict)
    compile(${label} ${flags} ${trapping} -ffp-exception-behavior=strict)
    expect(${label} discard "${product}" TRUE)
    expect(${label} discard_strict "${product}" TRUE)
    expect(${label} discard_maytrap "${product}" FALSE)
    expect(${label} discard_ignore "${product}" FALSE)

    # A rolled loop needs one comparison, a fully peeled loop at most two.
    expect(${label} leave_count "${comparison}" TRUE)
    expect(${label} leave_count "${comparison}.*${comparison}.*${comparison}" FALSE)

    # The profile's maytrap, and the command line over it.
    set(label ${architecture}-profile)
    compile(${label} ${flags} "--model=${MODEL}" -mprofile=trapping-fp-maytrap)
    expect(${label} discard "${product}" FALSE)
    set(label ${architecture}-profile-strict)
    compile(${label} ${flags} "--model=${MODEL}" -mprofile=trapping-fp-maytrap
            -ffp-exception-behavior=strict)
    expect(${label} discard "${product}" TRUE)

    set(label ${architecture}-masked)
    compile(${label} ${flags})
    expect(${label} discard_strict "${product}" FALSE)
    expect(${label} maytrap_caller "${call}[^\n]*store_strictly" FALSE)
endforeach()

if(NOT TEST_ARCH STREQUAL "x86_64")
    return()
endif()

foreach(setting "maytrap|" "strict|-ffp-exception-behavior=strict")
    string(REPLACE "|" ";" fields "${setting}")
    list(GET fields 0 expected)
    list(GET fields 1 extra)
    execute_process(COMMAND "${CC}" "--model=${MODEL}" -mprofile=trapping-fp-maytrap
                            ${extra} --print-options
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0 OR
       NOT stdout MATCHES "f[.]fp-exception-behavior  [^\n]* value: ${expected}  ")
        message(FATAL_ERROR "the profile and command line give no ${expected}\n${stdout}\n${stderr}")
    endif()
endforeach()

function(expect_error case message)
    execute_process(COMMAND "${CC}" -S -O2 ${ARGN} -D${case} "${ERRORS}"
                            -o "${OUTPUT}/errors-${case}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(status EQUAL 0 OR NOT stderr MATCHES "${message}")
        message(FATAL_ERROR "${case}: expected '${message}'\n${stdout}\n${stderr}")
    endif()
endfunction()
expect_error(ARGUMENT "fp_exceptions requires one of ignore, maytrap, or strict")
expect_error(DECLARATION "fp_exceptions is valid only on a function definition")
expect_error(OBJECT "attribute 'fp_exceptions' is valid only on a function")
expect_error(ALWAYS_INLINE
             "always_inline call to 'required' could not be inlined: its floating exception behavior is stricter than the caller's"
             ${trapping})
# A masked profile inlines it.
execute_process(COMMAND "${CC}" -S -O2 -DALWAYS_INLINE "${ERRORS}"
                        -o "${OUTPUT}/errors-masked.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "the masked profile rejected always_inline\n${stdout}\n${stderr}")
endif()
