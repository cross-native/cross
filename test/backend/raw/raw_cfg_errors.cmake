# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

execute_process(
    COMMAND "${CC}" -emit-llvm "${SOURCE}" -o "${OUTPUT}"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
)
if(status EQUAL 0)
    message(FATAL_ERROR "invalid raw CFG source unexpectedly compiled")
endif()
foreach(pattern
        "inconsistent raw stack depth at label 'join'"
        "inconsistent raw stack depth at label 'loop'"
        "unknown same-function raw label 'raw_missing_label::missing'"
        "raw instruction reads undefined machine resource 'flags'")
    if(NOT stderr MATCHES "${pattern}")
        message(FATAL_ERROR "missing raw CFG diagnostic: ${pattern}\n${stderr}")
    endif()
endforeach()

execute_process(
    COMMAND "${CC}" -emit-llvm "${HIR_SOURCE}" -o "${OUTPUT}-hir.ll"
    RESULT_VARIABLE hir_status
    OUTPUT_VARIABLE hir_stdout
    ERROR_VARIABLE hir_stderr
)
if(hir_status EQUAL 0 OR NOT hir_stderr MATCHES "duplicate label 'again'")
    message(FATAL_ERROR "missing HIR label diagnostic\n${hir_stderr}")
endif()

foreach(target x86_64-unknown-linux-gnu mips-unknown-elf)
    if(target MATCHES "^mips")
        set(register t4)
        set(finish "register u32 link \"ra\"; $::_jr(link);")
    else()
        set(register r10d)
        set(finish "$::_ret();")
    endif()
    file(WRITE "${OUTPUT}-incompatible.x" "
[[naked]] global void sink(in u32 value \"${register}\") {
    global label inside:
    ${finish}
}
[[naked]] global void source() { goto sink::inside; }
")
    execute_process(COMMAND "${CC}" -S -target "${target}" "${OUTPUT}-incompatible.x" -o "${OUTPUT}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(status EQUAL 0 OR NOT errors MATCHES "cross-function goto requires a global label in a naked function with a compatible interface")
        message(FATAL_ERROR "${target} accepted incompatible endpoints or gave the wrong diagnostic: ${errors}")
    endif()
endforeach()
