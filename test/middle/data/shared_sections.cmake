# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Objects of several kinds in one named section: every directive of the
# section agrees, so an assembler accepts it.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

set(target_x86_64 x86_64-unknown-linux-gnu)
set(target_aarch64 aarch64-unknown-linux-gnu)
set(target_mips mips-unknown-elf)
set(target_powerpc powerpc-unknown-elf)
set(target "${target_${TEST_ARCH}}")

function(compile name)
    execute_process(COMMAND "${CC}" -target ${target} ${ARGN} "${SOURCE}" -o "${OUTPUT}-${name}"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${target}: compilation failed\n${out}\n${err}")
    endif()
endfunction()

function(expect name section properties)
    file(READ "${OUTPUT}-${name}" assembly)
    string(REGEX MATCHALL "[.]section \"${section}\"[^\n]*" found "${assembly}")
    list(REMOVE_DUPLICATES found)
    if(NOT found STREQUAL ".section \"${section}\",${properties}")
        message(FATAL_ERROR "${target}: ${section} is '${found}', expected ${properties}")
    endif()
endfunction()

compile(object.o -O2 -c)
compile(plain.s -O2 -S)
expect(plain.s .mixed "\"aw\",@progbits")
expect(plain.s .empty "\"aw\",@nobits")
expect(plain.s .fixed "\"a\",@progbits")
compile(kept.s -O2 -fzero-init-in-data -S)
expect(kept.s .empty "\"aw\",@progbits")

file(WRITE "${OUTPUT}-thread.x" "[[section(\".own\")]] global u32 plain = 1;
[[section(\".own\"), thread_local]] global u32 local = 2;
")
execute_process(COMMAND "${CC}" -target ${target} -S "${OUTPUT}-thread.x" -o "${OUTPUT}-thread.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(status EQUAL 0 OR NOT err MATCHES
        "thread[.]x:2:[0-9]+: error: section '[.]own' cannot hold both thread-local and other objects")
    message(FATAL_ERROR "${target}: a thread-local object shared a section\n${out}\n${err}")
endif()
