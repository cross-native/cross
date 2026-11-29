# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(check name target cpu)
    execute_process(COMMAND "${CC}" -S -O2 -target ${target} -march=${cpu}
        ${ARGN} "${SOURCES}/builtin_conditions.x" -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${errors}")
    endif()
    file(READ "${OUTPUT}-${name}.s" assembly)
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

function(expect instruction operands)
    if(NOT assembly MATCHES "\t${instruction}\t${operands}\n")
        message(FATAL_ERROR "missing ${instruction} with operands ${operands}")
    endif()
endfunction()

check(legacy mips-unknown-elf mips32r2 -DTEST_CUSTOM
      "--model=${SOURCES}/builtin_conditions.xm")
expect("c[.]eq[.]s" "[$]fcc3,.*")
expect(bc1tl "[$]fcc3,.*")
expect(bc1fl "[$]fcc3,.*")
expect("ordered[.]branch" "[$]fcc3,.*")
expect(movt ".*,[$]fcc2")
expect(movf ".*,[$]fcc2")
expect("pair[.]sum" "[$][a-z0-9]+,[$][a-z0-9]+,[$][a-z0-9]+")

check(r6 mips64-unknown-elf mips64r6 -mabi=n64 -DTEST_WIDE)
foreach(instruction bovc bnvc bc1eqz bc1nez)
    expect(${instruction} ".*,[.]L.*")
endforeach()
# GNU as spells the symbolic ADDIUPC form LAPC.
foreach(instruction lapc lwpc lwupc ldpc)
    expect(${instruction} "[$][a-z0-9]+,[.]L.*")
endforeach()
expect(daui "[$][a-z0-9]+,[$][a-z0-9]+,4660")
string(REGEX MATCH "\tdahi\t([$][a-z0-9]+),([$][a-z0-9]+),5\n" word "${assembly}")
if(NOT word OR NOT CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_2)
    message(FATAL_ERROR "dahi must repeat its allocated destination")
endif()
string(REGEX MATCH "\tdati\t([$][a-z0-9]+),([$][a-z0-9]+),6\n" word "${assembly}")
if(NOT word OR NOT CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_2)
    message(FATAL_ERROR "dati must repeat its allocated destination")
endif()
