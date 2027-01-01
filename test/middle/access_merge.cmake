# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The loads and stores that remain in functions of access_merge.x after
# -fstore-merging, by target.

cmake_minimum_required(VERSION 3.20)

if(ARCH STREQUAL "x86_64")
    set(target -target x86_64-unknown-linux-gnu)
    set(load "\t[a-z0-9]+\t[^\n]*\\(%r[^\n]*, [^\n(]*\n")
    set(store "\tmov[a-z]*\t[^\n]*\\(%r[^\n(]*\\)\n")
elseif(ARCH STREQUAL "aarch64")
    set(target -target aarch64-none-elf)
    set(load "\tld[a-z]* ")
    set(store "\tst[a-z]* ")
else()
    set(target -mprofile=vr4300-o32)
    set(load "\tl[bhwd][a-z]*\t")
    set(store "\ts[bhwd][lr]?\t")
endif()

# NAME LOADS STORES for each function.
function(check flags)
    execute_process(COMMAND "${CC}" ${target} -O2 -fno-eval-calls ${flags} -S "${SOURCE}" -o "${OUTPUT}.s"
                    COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}.s" text)
    list(LENGTH ARGN count)
    math(EXPR last "${count} - 1")
    foreach(at RANGE 0 ${last} 3)
        list(SUBLIST ARGN ${at} 3 row)
        list(GET row 0 name)
        string(REGEX MATCH "\n${name}:\n.*\n[ \t]*[.](size|end) ${name}" body "${text}")
        string(REGEX REPLACE "\n[ \t]*[.](size|end) ${name}.*" "\n" body "${body}")
        foreach(kind load store)
            string(REGEX MATCHALL "${${kind}}" found "${body}")
            list(LENGTH found ${kind}s)
        endforeach()
        if(NOT "${name};${loads};${stores}" STREQUAL "${row}")
            message(FATAL_ERROR "${ARCH} ${flags}: ${name} has ${loads} loads and ${stores} stores, not ${row}\n${body}")
        endif()
    endforeach()
    set(text "${text}" PARENT_SCOPE)
endfunction()

set(kept read_volatile 4 0 read_low_signed 2 0 read_high 2 0 write_volatile 0 2 write_halves 0 2)
list(APPEND kept volatile_fields 2 2)
if(ARCH STREQUAL "aarch64")
    check("" set_fields 0 1) # A pair of words.
else()
    check("" set_fields 0 2)
endif()
if(ARCH STREQUAL "mips")
    # A big-endian CPU without a byte swap, whose unaligned word takes two
    # instructions.
    # Two cycles per store cancel the saved shifts and joins on VR4300.
    check("" sample 2 1 sample4 4 1)
    set(target -target mips-unknown-linux-gnu -march=mips32r2)
    check("" sample 2 2 sample4 4 4 sample_sparse 2 1 sample_volatile 2 1 sample_used 2 1)
    # Only native-order samples can take the word loop. The scalar
    # fallback must still work at every overlap and alignment.
    string(REGEX MATCH "\nfrom_be:\n.*\n[.]end from_be" packed "${text}")
    string(REGEX MATCH "\nfrom_le:\n.*\n[.]end from_le" swapped "${text}")
    if(NOT packed MATCHES "\tlw\t" OR NOT packed MATCHES "\tsw\t" OR
       NOT packed MATCHES "\tlbu\t" OR swapped MATCHES "\tsw\t")
        message(FATAL_ERROR "unexpected native-order or swapped loop\n${packed}\n${swapped}")
    endif()
    check("-fno-store-merging" sample 2 1 sample4 4 1)
    set(target -mprofile=vr4300-o32)
    check("" ${kept} read_be32 2 0 read_be64 2 0 read_halves 2 0 read_le32 4 0 read_be16 2 0
          write_be32 0 2 write_be64 0 2 write_le32 0 4 write_be16 0 2 start 0 6
          copy_field 1 1 copy_packed 2 2 write_pair 0 1 duplicate_pair 0 2 write_index 0 2
          copy_values 2 2 put_coordinates 3 3 adjust 2 2)
    check("-fno-store-merging" write_pair 0 2 duplicate_pair 0 4)
else()
    check("" ${kept} read_be32 1 0 read_le32 1 0 read_signed 1 0 read_be16 1 0 read_le16 1 0
          read_be64 1 0 read_le64 1 0 read_three 3 0 read_halves 4 0 read_across 3 1
          write_be32 0 1 write_le32 0 1 write_be16 0 1 write_be64 0 1 write_le64 0 1 write_upper 0 1
          write_three 0 2 write_uneven 0 3 write_across 1 2 write_over 0 3 write_two 0 2)
endif()
if(ARCH STREQUAL "aarch64" AND text MATCHES "\nread_be16:\n[^:]*:\n[^:]*uxth")
    message(FATAL_ERROR "a swapped halfword is extended again\n${text}")
endif()
check("-fno-store-merging" ${kept} read_be32 4 0 write_be32 0 4 write_be16 0 2)
if(ARCH STREQUAL "aarch64")
    check("-mstrict-align" ${kept} read_be32 4 0 read_be64 8 0 write_be32 0 4 write_be64 0 8)
endif()
