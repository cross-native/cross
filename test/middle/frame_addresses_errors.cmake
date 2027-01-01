# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")
if(TEST_ARCH STREQUAL "mips")
    # MIPS uses a hard-bound local for the raw exit register as well.
    file(WRITE "${OUTPUT}/naked-mips.x" "[[naked, clobber(\"v0\")]] global void probe(in uptr link \"ra\") { register uptr value \"v0\" = $::stack_address(); $::_jr(link); $::_nop(); }")
    execute_process(COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 "${OUTPUT}/naked-mips.x"
        -o "${OUTPUT}/naked-mips.s" RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "MIPS naked stack read failed\n${stderr}")
    endif()
    return()
endif()

function(reject name source pattern)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    execute_process(COMMAND "${CC}" -S -target x86_64-unknown-linux-gnu
        "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(status EQUAL 0 OR NOT stderr MATCHES "${pattern}")
        message(FATAL_ERROR "${name}: expected ${pattern}\n${stderr}")
    endif()
endfunction()
foreach(intrinsic return_address stack_address)
    reject(eval_${intrinsic} "global uptr probe() { return $::eval($::${intrinsic}()); }"
        "${intrinsic} is not permitted during translation-time evaluation")
    reject(arity_${intrinsic} "global uptr probe() { return $::${intrinsic}(1); }"
        "${intrinsic} takes no arguments")
    reject(unevaluated_${intrinsic} "global uptr probe() { return sizeof($::${intrinsic}(1)); }"
        "${intrinsic} takes no arguments")
endforeach()
reject(naked_return "[[naked]] global void probe() { register uptr value \"rax\" = $::return_address(); $::_ret(); }"
    "return_address requires managed entry state")
reject(managed_rsp "[[raw_inline]] static void adjust() { register uptr sp \"rsp\"; $::_sub(sp, 8); }
    [[naked]] global void probe() { adjust(); $::_ret(); }"
    "cannot write read-only register 'rsp'")
file(WRITE "${OUTPUT}/naked.x" "[[naked]] global void probe() { register uptr value \"rax\" = $::stack_address(); $::_ret(); }")
execute_process(COMMAND "${CC}" -S -O2 -target x86_64-unknown-linux-gnu "${OUTPUT}/naked.x"
    -o "${OUTPUT}/naked.s" RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "raw stack address failed\n${stderr}")
endif()
file(READ "${OUTPUT}/naked.s" assembly)
if(NOT assembly MATCHES "movq[^\n]*%rsp[^\n]*%rax" OR assembly MATCHES "(pushq|subq|%rbp)")
    message(FATAL_ERROR "raw stack read requires exactly its declared registers\n${assembly}")
endif()
