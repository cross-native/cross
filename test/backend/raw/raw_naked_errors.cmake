# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(expect_failure source output)
    execute_process(
        COMMAND "${CC}" -emit-llvm ${ARGN} "${source}" -o "${output}"
        RESULT_VARIABLE status
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr
    )
    if(NOT status EQUAL 1)
        message(FATAL_ERROR "expected diagnostic exit 1 for ${source}, received ${status}\n${stdout}\n${stderr}")
    endif()
    set(LAST_STDERR "${stderr}" PARENT_SCOPE)
endfunction()

expect_failure("${SOURCE}" "${OUTPUT}-mir.ll")
foreach(pattern
        "ordinary return is not permitted in a naked function"
        "ordinary automatic and stack objects are not permitted"
        "raw stack depth is 8 bytes at [$]::_ret; expected 0"
        "restore the entry stack depth before a cross-function goto [(]8 bytes still pushed[)]"
        "restore the entry x87 stack depth before a cross-function goto"
        "raw stack instruction reads above the entry stack baseline"
        "unreachable statement .*Wunreachable-code"
        "target instruction '[$]::_ret' has no form accepting 1 operands"
        "reachable end of naked function requires an explicit target control transfer")
    if(NOT LAST_STDERR MATCHES "${pattern}")
        message(FATAL_ERROR "missing naked body diagnostic: ${pattern}\n${LAST_STDERR}")
    endif()
endforeach()

# Surviving calls are diagnosed after mandatory inlining, once MIR is valid.
expect_failure("${SOURCE}" "${OUTPUT}-call.ll" -DCALL_ONLY=1)
if(NOT LAST_STDERR MATCHES "ordinary calls are not permitted in a naked function")
    message(FATAL_ERROR "missing call diagnostic\n${LAST_STDERR}")
endif()

set(error_case 0)
foreach(pattern
        "requires the callee to return its result where the caller does"
        "parameter 'value' is in no register of its type"
        "naked does not take arguments"
        "requires argument 1 to name the register 'rdi'"
        "more incoming stack space"
        "incompatible redeclaration of function 'shifted'"
        "requires argument 1 to name the register 'rdi'"
        "cannot supply the implicit ABI value in 'al'"
        "cannot pass parameter 'fifth', which is in no one known register"
        "cannot supply the implicit ABI value in 'rcx'")
    expect_failure("${INTERFACE_SOURCE}" "${OUTPUT}-interface-${error_case}.ll"
        "-DRAW_INTERFACE_ERROR=${error_case}")
    if(NOT LAST_STDERR MATCHES "${pattern}" OR
       NOT LAST_STDERR MATCHES "raw_naked_interface_errors[.]x:[0-9]+:[0-9]+: error:")
        message(FATAL_ERROR "missing raw HIR diagnostic: ${pattern}\n${LAST_STDERR}")
    endif()
    math(EXPR error_case "${error_case} + 1")
endforeach()

# A registered callee may change the ABI's volatile registers. The
# caller's own parameter and result cover rdi and rax but not rcx.
file(WRITE "${OUTPUT}-tail.x" [=[
[[abi("sysv_abi")]] u64 plain(u64 x);
[[naked, abi("sysv_abi")]] global u64 relay(u64 x) {
    [[musttail]] return plain(x);
}
]=])
foreach(flag -Wnaked-tail-clobbers -Wno-naked-tail-clobbers)
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -O2 -S ${flag}
                    "${OUTPUT}-tail.x" -o "${OUTPUT}-tail.s"
                    RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(status OR (flag STREQUAL "-Wnaked-tail-clobbers" AND NOT errors MATCHES "warning: musttail callee 'plain' may change 'rcx'")
              OR (flag STREQUAL "-Wno-naked-tail-clobbers" AND errors MATCHES "warning:"))
        message(FATAL_ERROR "unexpected diagnostics for ${flag}\n${errors}")
    endif()
    file(READ "${OUTPUT}-tail.s" text)
    if(text MATCHES "call" OR NOT text MATCHES "jmp[ \t]+plain")
        message(FATAL_ERROR "expected a naked jump to plain\n${text}")
    endif()
endforeach()

expect_failure("${OUTPUT}-tail.x" "${OUTPUT}-got.ll" -target x86_64-unknown-linux-gnu -fPIC -fno-plt)
if(NOT LAST_STDERR MATCHES "cannot reach 'plain' through a GOT entry")
    message(FATAL_ERROR "missing naked GOT jump diagnostic
${LAST_STDERR}")
endif()

expect_failure("${CONTEXT_SOURCE}" "${OUTPUT}-context.ll")
if(NOT LAST_STDERR MATCHES "only available in a naked function")
    message(FATAL_ERROR "missing managed/raw ownership diagnostic\n${LAST_STDERR}")
endif()

expect_failure("${RECOVERY_SOURCE}" "${OUTPUT}-recovery.ll")
if(NOT LAST_STDERR MATCHES "expected ';' or function body")
    message(FATAL_ERROR "parser did not diagnose malformed result-location syntax\n${LAST_STDERR}")
endif()

# Unreachable instructions disappear independently of the warning switch.
file(WRITE "${OUTPUT}-exit.x" [=[
[[naked]] global void finish() {
    $::_ret();
    $::_ud2();
}
]=])
foreach(flag -Wunreachable-code -Wno-unreachable-code)
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -O2 -S ${flag}
                    "${OUTPUT}-exit.x" -o "${OUTPUT}-exit.s"
                    RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(status OR (flag STREQUAL "-Wunreachable-code" AND NOT errors MATCHES "warning: unreachable statement")
              OR (flag STREQUAL "-Wno-unreachable-code" AND errors MATCHES "warning:"))
        message(FATAL_ERROR "unexpected diagnostics for ${flag}\n${errors}")
    endif()
    file(READ "${OUTPUT}-exit.s" text)
    if(text MATCHES "ud2" OR NOT text MATCHES "ret")
        message(FATAL_ERROR "wrong code after a raw exit\n${text}")
    endif()
endforeach()

# HIR validates manual endpoints before raw lowering needs the stack
# layout. That second query must not repeat the planner's diagnostics.
file(WRITE "${OUTPUT}-invalid.x" [=[
[[naked]] global void invalid(u64 x "unknown_gp") {
    $::_ret();
}
]=])
expect_failure("${OUTPUT}-invalid.x" "${OUTPUT}-invalid.ll")
string(REGEX MATCHALL "unknown x86-64 register endpoint 'unknown_gp'" reports "${LAST_STDERR}")
list(LENGTH reports count)
if(NOT count EQUAL 1)
    message(FATAL_ERROR "expected one unknown-register diagnostic\n${LAST_STDERR}")
endif()
