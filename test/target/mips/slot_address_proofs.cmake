# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)
set(flags -target "${TARGET}" -march=${CPU} -mabi=o32
    "${BRANCH_FLAG}" -O2 -fno-code-hoisting -fno-tree-pre -fno-if-conversion
    -fno-unroll-loops)
execute_process(COMMAND "${CC}" ${flags} -S "${SOURCE}" -o -
    OUTPUT_VARIABLE assembly COMMAND_ERROR_IS_FATAL ANY)

function(body name out)
    string(FIND "${assembly}" "\n${name}:\n" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "missing ${name}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 code)
    string(FIND "${code}" "\n.end ${name}" end)
    string(SUBSTRING "${code}" 0 ${end} code)
    set(${out} "${code}" PARENT_SCOPE)
endfunction()

set(ordinary "\t(b(eq|ne|gez|gtz|lez|ltz)|bc1[tf])\t[^\n]+\n\tlw\t")
body(both_read common)
string(REGEX MATCHALL "\tlw\t" common_loads "${common}")
list(LENGTH common_loads count)
if(CPU STREQUAL "r3000")
    if(NOT count EQUAL 2 OR common MATCHES "${ordinary}")
        message(FATAL_ERROR "R3000 must retain the loads and their load delays\n${common}")
    endif()
elseif(NOT count EQUAL 1 OR NOT common MATCHES "${ordinary}")
    message(FATAL_ERROR "the common load did not fill the ordinary slot\n${common}")
endif()

foreach(name store_first call_first different_base different_index one_past misaligned)
    body(${name} actual)
    if(actual MATCHES "${ordinary}")
        message(FATAL_ERROR "${name} speculates an unproved load\n${actual}")
    endif()
endforeach()

if(MODE STREQUAL "ordinary" AND NOT CPU STREQUAL "r3000")
    body(earlier_read previous)
    if(NOT previous MATCHES "${ordinary}[^\n]*,4\\(")
        message(FATAL_ERROR "the earlier field read did not prove the slot load\n${previous}")
    endif()
    body(bounded indexed)
    if(NOT indexed MATCHES "${ordinary}[^\n]*%lo\\(words")
        message(FATAL_ERROR "the bounded indexed load did not fill the slot\n${indexed}")
    endif()
    # The same field is still safe, but its bypass is now much more
    # frequent than the path that reads it.
    get_filename_component(dir "${SOURCE}" DIRECTORY)
    execute_process(COMMAND "${CC}" ${flags} -fno-reorder-blocks-and-partition
        "-fprofile-sample-use=${dir}/slot_address_proofs.prof" -S "${SOURCE}" -o -
        OUTPUT_VARIABLE assembly COMMAND_ERROR_IS_FATAL ANY)
    body(earlier_read cold)
    if(NOT cold MATCHES "\tlw\t[^\n]*,4\\(" OR cold MATCHES "${ordinary}[^\n]*,4\\(")
        message(FATAL_ERROR "the rare field read should keep its place\n${cold}")
    endif()

    if(CPU STREQUAL "vr4300")
        # A likely read can still miss on the bypass if the only
        # earlier witness is in a different data cache line.
        file(WRITE "${OUTPUT}.far.x" [=[
struct FarPair { u32 first; u32 pad[16]; u32 last; };
global u32 far_read(in const struct FarPair *p, in u32 other) {
    u32 tag = p->first;
    if (tag == 0) return other;
    return tag + p->last;
}
]=])
        file(WRITE "${OUTPUT}.far.prof" [=[
far_read:10000:1000
 0: 1000
 1: 1000
 2: 5
 3: 995
]=])
        execute_process(COMMAND "${CC}" ${flags} -S "${OUTPUT}.far.x" -o -
            OUTPUT_VARIABLE assembly COMMAND_ERROR_IS_FATAL ANY)
        body(far_read far)
        if(NOT far MATCHES "${ordinary}[^\n]*,68\\(")
            message(FATAL_ERROR "the earlier read should prove the distant field safe\n${far}")
        endif()
        execute_process(COMMAND "${CC}" ${flags} -fno-reorder-blocks-and-partition
            "-fprofile-sample-use=${OUTPUT}.far.prof" -S "${OUTPUT}.far.x" -o -
            OUTPUT_VARIABLE assembly COMMAND_ERROR_IS_FATAL ANY)
        body(far_read far_profiled)
        if(NOT far_profiled MATCHES "\tlw\t[^\n]*,68\\(" OR
           far_profiled MATCHES "${ordinary}[^\n]*,68\\(")
            message(FATAL_ERROR "a sampled bypass should not fetch the distant field\n${far_profiled}")
        endif()
    endif()
endif()
