# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
run_checked(assembly "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${flags}
            -S "${SOURCE}" -o "${OUTPUT}/program.s")
file(READ "${OUTPUT}/program.s" assembly)
foreach(pattern
        "sub sp, sp, #4096"
        "str xzr, \\[sp\\]"
        "b.ne [^\n]*[.]probe[.]0"
        "b.ls [^\n]*[.]probe[.]")
    if(NOT assembly MATCHES "${pattern}")
        message(FATAL_ERROR "missing stack probe pattern '${pattern}'")
    endif()
endforeach()
if(FP)
    if(NOT assembly MATCHES "[.]cfi_def_cfa_register 29" OR
            assembly MATCHES "[.]cfi_def_cfa 16,")
        message(FATAL_ERROR "probe loop did not keep the frame pointer as CFA base")
    endif()
elseif(NOT assembly MATCHES "[.]cfi_def_cfa 16, [0-9]+\n[^\n]*[.]probe[.]0:" OR
       NOT assembly MATCHES "b.ne [^\n]*[.]probe[.]0\n[.]cfi_def_cfa_register 31" OR
       NOT assembly MATCHES "[.]cfi_def_cfa_offset 0\n")
    message(FATAL_ERROR "probe loop did not anchor and restore the SP-based CFA")
endif()

function(check_stores name expected)
    string(FIND "${assembly}" "${name}:\n" begin)
    string(FIND "${assembly}" ".size ${name}," end)
    if(begin LESS 0 OR end LESS begin)
        message(FATAL_ERROR "missing function ${name}")
    endif()
    math(EXPR length "${end}-${begin}")
    string(SUBSTRING "${assembly}" ${begin} ${length} body)
    string(REGEX MATCHALL "[\t]str xzr, \\[sp\\]" stores "${body}")
    list(LENGTH stores count)
    if(NOT count EQUAL expected)
        message(FATAL_ERROR "${name} has ${count} explicit probes, expected ${expected}")
    endif()
endfunction()
check_stores(fixed_slack 0)
check_stores(fixed_short 1)
check_stores(fixed_caller 1)
if(FP)
    check_stores(fixed_leaf 1)
else()
    check_stores(fixed_leaf 2)
endif()
