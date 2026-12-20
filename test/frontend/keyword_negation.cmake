# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# `return !(x)` is a negation whether or not the unit defines macros; a false
# result starts in zero-filled storage.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
set(targets_x86_64 x86_64-unknown-linux-gnu)
set(targets_mips mips-unknown-elf)
foreach(target IN LISTS targets_${TEST_ARCH})
    foreach(macros plain WITH_MACRO)
        set(stem "${OUTPUT}-${target}-${macros}")
        set(defines)
        if(macros STREQUAL WITH_MACRO)
            set(defines -DWITH_MACRO)
        endif()
        execute_process(COMMAND "${CC}" -target ${target} ${defines} -S "${SOURCE}" -o "${stem}.s"
            RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "keyword negation rejected (${target}/${macros})\n${out}\n${err}")
        endif()
        file(READ "${stem}.s" assembly)
        if(NOT assembly MATCHES "\neven_two:\n\t[.]byte 1\n" OR
           NOT assembly MATCHES "\neven_three:\n\t[.](byte 0|zero 1)\n")
            message(FATAL_ERROR "keyword negation has the wrong value (${target}/${macros})\n${assembly}")
        endif()
    endforeach()
endforeach()
