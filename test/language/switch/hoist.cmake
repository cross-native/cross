# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
# The block before the loop. Only MIPS keeps it apart from the entry.
set(before 0)
if(MODE STREQUAL "aarch64_pic")
    set(flags -target aarch64-none-elf -fpic)
    set(address "aarch64[.]page[.]address")
    set(entry "aarch64[.]load[.]s32")
elseif(MODE STREQUAL "aarch64_large")
    set(flags -target aarch64-none-elf -mcmodel=large)
    set(address "aarch64[.]absolute[.]address")
    set(entry "aarch64[.]load[.]64")
elseif(MODE MATCHES "^mips_(tiny_)?pic$")
    if(MODE STREQUAL "mips_tiny_pic")
        set(flags -target mips-unknown-elf -mabi=o32 -march=mips32r6 -mcmodel=tiny -fPIC)
    else()
        set(flags -mprofile=r3000-o32 -fPIC)
    endif()
    set(address "mips[.]global[.]address")
    set(entry "mips[.]pointer[.]load[.]signed")
elseif(MODE STREQUAL "mips_large")
    set(flags -target mips64-unknown-elf -mabi=n64 -march=mips64r2 -mcmodel=large)
    set(address "mips[.]global[.]address")
    set(entry "mips[.]pointer[.]load[.]signed")
else()
    message(FATAL_ERROR "unknown configuration: ${MODE}")
endif()
if(MODE MATCHES "^mips_")
    set(before 1)
endif()

foreach(placement hoisted local)
    set(control)
    if(placement STREQUAL "local")
        list(APPEND control -fno-move-loop-invariants)
    endif()
    execute_process(COMMAND "${CC}" -S -O2 ${flags} ${control} "${SOURCE}"
                    --print-machine-after=hoist-loop-constants
                    -o "${OUTPUT}/${placement}.s"
                    RESULT_VARIABLE status ERROR_VARIABLE machine)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${placement}: ${machine}")
    endif()
    string(REGEX MATCH "\nfunction machine_run\n[^#]+" loop "${machine}")
    string(REGEX MATCH "\nbb${before} [^\n]+\n(  [^\n]+\n)*" preheader "${loop}")
    string(REGEX MATCH "\nbb[0-9]+ \"jump[.]dispatch[.][^\n]+\n(  [^\n]+\n)*" dispatch "${loop}")
    set(base "${address} [^\n]*[.]jump[.]table[.]")
    if(NOT dispatch MATCHES " = ${entry} " OR
       (placement STREQUAL "hoisted" AND
        (NOT preheader MATCHES "${base}" OR dispatch MATCHES "${base}")) OR
       (placement STREQUAL "local" AND
        (preheader MATCHES "${base}" OR NOT dispatch MATCHES "${base}")))
        message(FATAL_ERROR "${placement}: wrong table base or entry placement\n${loop}")
    endif()
endforeach()
