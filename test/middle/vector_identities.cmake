# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

set(FLAGS "-DAARCH64 -fno-eval-calls")
include("${CMAKE_CURRENT_LIST_DIR}/../target/aarch64/codegen/runtime.cmake")
function(compile label)
    run_checked(assembly "${CC}" -target aarch64-none-elf -O2 -DAARCH64
        -fno-eval-calls ${ARGN} -S "${SOURCE}" -o "${OUTPUT}/${label}.s")
    file(READ "${OUTPUT}/${label}.s" assembly)
    foreach(name integer_identities integer_zero floating_identity)
        string(FIND "${assembly}" "\n${name}:\n" start)
        if(start LESS 0)
            message(FATAL_ERROR "missing ${name}")
        endif()
        string(SUBSTRING "${assembly}" ${start} -1 body)
        string(FIND "${body}" ".size ${name}," size)
        string(SUBSTRING "${body}" 0 ${size} body)
        set(${name}_${label} "${body}" PARENT_SCOPE)
    endforeach()
endfunction()
compile(strict)
compile(fast -ffast-math)
if(integer_identities_strict MATCHES "[\t](mul|add|and|sdiv|udiv)[\t ]" OR
   integer_zero_strict MATCHES "[\t]mul[\t ]" OR
   NOT integer_zero_strict MATCHES "observed")
    message(FATAL_ERROR "integer identity or volatile load was selected incorrectly")
endif()
if(NOT floating_identity_strict MATCHES "[\t]fmul[\t ]" OR
   floating_identity_fast MATCHES "[\t]fmul[\t ]")
    message(FATAL_ERROR "floating identity did not follow the active FP mode")
endif()
