# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
function(reject name source diagnostic)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    execute_process(COMMAND "${CC}" -target ${TARGET} ${FLAGS} -S
        "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE error)
    if(status EQUAL 0 OR NOT error MATCHES "${diagnostic}")
        message(FATAL_ERROR "${name}: expected ${diagnostic}, got ${status}\n${error}")
    endif()
endfunction()
reject(reversed "global i32 slots[6] = { [4 ... 2] = 8 };" "reversed bounds")
reject(upper "global i32 slots[6] = { [2 ... 6] = 8 };" "out of range")
reject(lower "global i32 slots[6] = { [-1 ... 3] = 8 };" "nonnegative|out of range|not representable")
reject(nonconstant "global void fill(i32 limit) { i32 slots[6] = { [1 ... limit] = 8 }; }" "constant|translation-time")
reject(nonarray "struct Packet { i32 number; }; global struct Packet packet = { [0 ... 1] = 8 };" "array.*destination")
reject(overlap "global i32 slots[6] = { [1 ... 3] = 8, [3 ... 4] = 9 };" "duplicate|overlap|already")
reject(nested_bounds "global i32 slots[2][3] = { [0 ... 1][1 ... 3] = 8 };" "out of range")
reject(unused_helper "[[eval_only]] i32 ignored() { i32 slots[6] = { [4 ... 2] = 8 }; return 0; }" "reversed bounds")
