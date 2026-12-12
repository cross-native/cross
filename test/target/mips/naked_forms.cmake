# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Checks the exception returns, coprocessor 0 selects, and exception
# instructions of naked_forms.x, their encodings, the diagnostics of
# naked_forms_errors.x, the delay slots and unreachable statements of
# naked code, and how managed code meets naked interfaces.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE ERROR_SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must be defined")
    endif()
endforeach()
find_program(LLVM_OBJDUMP NAMES llvm-objdump)

function(compile name)
    execute_process(COMMAND "${CC}" -S ${ARGN} "${SOURCE}"
                            -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${errors}")
    endif()
    file(READ "${OUTPUT}-${name}.s" text)
    set(text "${text}" PARENT_SCOPE)
    execute_process(COMMAND "${CC}" -c ${ARGN} "${SOURCE}"
                            -o "${OUTPUT}-${name}.o"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} object failed\n${errors}")
    endif()
    set(words "")
    if(LLVM_OBJDUMP)
        execute_process(COMMAND "${LLVM_OBJDUMP}" -d "${OUTPUT}-${name}.o"
                        OUTPUT_VARIABLE dump)
        set(byte "[0-9a-f][0-9a-f] ")
        string(REGEX MATCHALL "\n +[0-9a-f]+: ${byte}${byte}${byte}${byte}"
               lines "${dump}")
        foreach(line IN LISTS lines)
            string(REGEX REPLACE "\n +[0-9a-f]+: " "" bytes "${line}")
            string(REPLACE " " "" bytes "${bytes}")
            string(APPEND words " ${bytes}")
        endforeach()
    endif()
    set(words "${words}" PARENT_SCOPE)
endfunction()

function(expect name text pattern)
    if(NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${name} lacks '${pattern}'\n${text}")
    endif()
endfunction()

foreach(level O0 O2)
    # MIPS I: RFE fills the delay slot of the jump that resumes.
    compile(r3000-${level} -target mips-unknown-elf -march=r3000 -mabi=o32
            -DR3000=1 -${level})
    expect(r3000 "${text}" "\tjr\t[$]k1\n\trfe\n")
    expect(r3000 "${text}" "\tsyscall\n")
    expect(r3000 "${text}" "\tsyscall\t7\n")
    expect(r3000 "${text}" "\tbreak\n")
    expect(r3000 "${text}" "\tbreak\t3\n")
    if(LLVM_OBJDUMP)
        # jr $k1; rfe, and the codes of syscall 7 and break 3.
        foreach(word 03600008 42000010 000001cc 0003000d)
            expect(r3000-words "${words}" " ${word}")
        endforeach()
    endif()

    # MIPS32: register selects and WAIT.
    compile(mips32-${level} -target mips-unknown-elf -march=mips32 -mabi=o32
            -${level})
    expect(mips32 "${text}" "\tmfc0\t[$]k0,[$]16,1\n")
    expect(mips32 "${text}" "\tmtc0\t[$]k0,[$]16,2\n")
    expect(mips32 "${text}" "\twait\n")
    expect(mips32 "${text}" "\tsyscall\t5\n")
    expect(mips32 "${text}" "\tbreak\t4\n")
    if(LLVM_OBJDUMP)
        # mfc0 $k0,$16,1; mtc0 $k0,$16,2; wait; eret.
        foreach(word 401a8001 409a8002 42000020 42000018)
            expect(mips32-words "${words}" " ${word}")
        endforeach()
    endif()
endforeach()

# Each case: its NAKED_ERROR, the CPU, and the diagnostic.
foreach(case
        "0|vr4300|target instruction '[$]::_rfe' is unavailable with feature 'mips3'"
        "0|mips32|target instruction '[$]::_rfe' is unavailable with feature 'mips32'"
        "1|vr4300|target instruction '[$]::_mfc0' requires feature 'mips32'"
        "2|vr4300|target instruction '[$]::_wait' requires feature 'mips32'"
        "3|vr4300|target instruction '[$]::_beq' transfers control and is only available in a naked function"
        "4|vr4300|must name one target register"
        "5|r3000|MIPS naked function has an interface outside registers that hold its values"
        "6|vr4300|a naked function value needs a register; declare more registers"
        "7|vr4300|incompatible redeclaration of function 'pick': it passes 'value' in 'a0', the naked interface in 't4'"
        "8|vr4300|incompatible redeclaration of function 'spill': the naked definition may change 's0', which the declaration keeps"
        "9|vr4300|musttail in a naked function requires argument 1 to name the register 'a0' that holds parameter 'a'"
        "10|vr4300|musttail in a naked function requires a directly named callee"
        "11|vr4300|musttail in a naked function cannot pass unnamed variadic arguments"
        "12|r3000|naked parameter 'wide' is in no register of its type"
        "13|vr4300|incompatible redeclaration of function 'plain_body'"
        "14|vr4300|musttail in a naked function requires argument 1 to name the register 'a0' that holds parameter 'value'"
        "15|vr4300|naked parameter 'value' is in no register of its type"
        "16|vr4300|musttail in a naked function cannot pass argument 1 without the extension that its ABI gives parameter 'value'"
        "17|vr4300|musttail in a naked function requires a callee whose parameters are all 'in'"
        "20|vr4300|incompatible redeclaration of function 'low_half': it returns the result in 'v0' as its ABI places it, the naked interface as raw bits"
        "21|vr4300|incompatible redeclaration of function 'widen': it passes 'value' in 'a0' as raw bits, the naked interface as its ABI places it"
        "22|vr4300|naked parameter 'count' is in no register of its type")
    string(REGEX MATCH "^([0-9]+)[|]([a-z0-9]+)[|](.*)$" ignored "${case}")
    set(index "${CMAKE_MATCH_1}")
    set(cpu "${CMAKE_MATCH_2}")
    set(pattern "${CMAKE_MATCH_3}")
    execute_process(COMMAND "${CC}" -S -O2 -target mips-unknown-elf -march=${cpu}
                            "-DNAKED_ERROR=${index}" "${ERROR_SOURCE}"
                            -o "${OUTPUT}-error-${index}-${cpu}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(status EQUAL 0 OR NOT errors MATCHES "${pattern}" OR
       NOT errors MATCHES "naked_forms_errors[.]x:[0-9]+:[0-9]+: error:")
        message(FATAL_ERROR "error case ${index} (${cpu}) lacks '${pattern}'\n${errors}")
    endif()
endforeach()
# Cases on vr4300 with another option: the NAKED_ERROR, the option, and the
# diagnostic.
foreach(case
        "18|-mabi=o32|musttail in a naked function cannot reach 'take_word': the callee requires more incoming stack space than the caller provides"
        "19|-mabicalls|a naked function cannot reach symbols through the GOT under -mabicalls")
    string(REGEX MATCH "^([0-9]+)[|]([^|]+)[|](.*)$" ignored "${case}")
    set(index "${CMAKE_MATCH_1}")
    set(pattern "${CMAKE_MATCH_3}")
    execute_process(COMMAND "${CC}" -S -O2 -target mips-unknown-elf -march=vr4300 ${CMAKE_MATCH_2}
                            "-DNAKED_ERROR=${index}" "${ERROR_SOURCE}"
                            -o "${OUTPUT}-error-${index}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(status EQUAL 0 OR NOT errors MATCHES "naked_forms_errors[.]x:[0-9]+:[0-9]+: error: ${pattern}")
        message(FATAL_ERROR "error case ${index} lacks '${pattern}'\n${errors}")
    endif()
endforeach()

# The call's only input travels from the ABI register to the manual one.
file(WRITE "${OUTPUT}-input.x" "
[[naked]] global u32 pick(in u32 input \"t4\") -> \"t6\" {
    register u32 value \"t6\";
    register u32 link \"ra\";
    value = input;
    $::_jr(link);
}
global u32 caller(in u32 input) { return pick(input); }
")
set(SOURCE "${OUTPUT}-input.x")
compile(input -mprofile=vr4300-o32 -O2)
expect(input "${text}" "move[\t ]+[$]t4,[$]a0")
if(text MATCHES "lw[\t ]+[$]t4,[^\n]*[$]sp")
    message(FATAL_ERROR "naked input reloaded from a temporary cell")
endif()
# The naked interface asks for no more stack alignment than its ABI gives.
if(text MATCHES "li[\t ]+[$][a-z0-9]+,-16\n")
    message(FATAL_ERROR "the caller of a naked routine realigned its stack\n${text}")
endif()

# In one group, a plain declaration reaches a naked definition whose
# interface is the ABI's.
file(WRITE "${OUTPUT}-group-a.x" "
[[naked, clobber(\"v0\")]]
global i32 status(in u32 *buffer \"a0\") -> \"v0\" {
    register i32 result \"v0\";
    register label link \"ra\";
    result = 0i32;
    goto link;
}
")
file(WRITE "${OUTPUT}-group-b.x" "
i32 status(u32 *buffer);
global i32 user(u32 *buffer) { return status(buffer) + 1i32; }
")
file(WRITE "${OUTPUT}-group.exports" "user\n")
execute_process(COMMAND "${CC}" -S -mprofile=vr4300-o32 -O2 -fwhole-program
                        "-fwhole-program-exports=${OUTPUT}-group.exports"
                        "${OUTPUT}-group-b.x" "${OUTPUT}-group-a.x" -o "${OUTPUT}-group.s"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "group compilation failed\n${errors}")
endif()
file(READ "${OUTPUT}-group.s" text)
expect(group "${text}" "jal[\t ]+status")

# Naked branches and jumps take the last independent instruction before
# them into their delay slots; an explicit $::_nop() stays in place.
file(WRITE "${OUTPUT}-slots.x" "
[[naked, clobber(\"t2\")]]
global void branch_slot(in u32 *cells \"a0\", in u32 x \"a1\") {
    register u32 t2 \"t2\";
    register void *link \"ra\";
    t2 = 5u32;
    if (x == 0u32) goto done;
    cells[1] = t2;
done:
    $::_jr(link);
}
[[naked, clobber()]]
global void jump_slot(in u32 *cells \"a0\", in u32 x \"a1\") {
    register void *link \"ra\";
    cells[3] = x;
    $::_jr(link);
}
[[naked, clobber()]]
global void label_slot(in u32 *cells \"a0\", in u32 x \"a1\") {
    register label link \"ra\";
    cells[2] = x;
    goto link;
}
[[naked, clobber()]]
global void kept_nop(in u32 *cells \"a0\", in u32 x \"a1\") {
    register void *link \"ra\";
    cells[1] = x;
    $::_nop();
    $::_jr(link);
}
")
set(SOURCE "${OUTPUT}-slots.x")
compile(slots -target mips-unknown-elf -march=vr4300 -mabi=o32 -O2)
expect(slots "${text}" "\tbeq[^\n]*\n\tli\t[$]t2,5\n")
expect(slots "${text}" "\tjr\t[$]ra\n\tsw\t[$]a1,12[(][$]a0[)]\n")
expect(slots "${text}" "\tjr\t[$]ra\n\tsw\t[$]a1,8[(][$]a0[)]\n")
expect(slots "${text}" "\tsw\t[$]a1,4[(][$]a0[)]\n\tnop\n\tjr\t[$]ra\n\tnop\n")

# A statement after a raw return is unreachable; one after a conditional
# branch is not.
file(WRITE "${OUTPUT}-unreachable.x" "
[[naked, clobber(\"t0\")]]
global void after_return(in u32 *p \"a0\") {
    register void *link \"ra\";
    register u32 t0 \"t0\";
    $::_jr(link);
    t0 = 1u32;
    p[0] = t0;
}
[[naked, clobber(\"t0\")]]
global void after_branch(in u32 *p \"a0\", in u32 x \"a1\") {
    register void *link \"ra\";
    register u32 t0 \"t0\";
    t0 = 0u32;
    $::_beqz(x, done);
    t0 = 1u32;
done:
    p[0] = t0;
    $::_jr(link);
}
")
execute_process(COMMAND "${CC}" -S -target mips-unknown-elf -march=vr4300 -mabi=o32 -O2
                        "${OUTPUT}-unreachable.x" -o "${OUTPUT}-unreachable.s"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
string(REGEX MATCHALL "warning:" reports "${errors}")
list(LENGTH reports count)
if(NOT status EQUAL 0 OR NOT count EQUAL 1 OR
   NOT errors MATCHES "unreachable[.]x:7:5: warning: unreachable statement \\[-Wunreachable-code\\]" OR
   NOT errors MATCHES "unreachable[.]x:6:5: note: control does not continue past this statement")
    message(FATAL_ERROR "expected one unreachable statement after the raw return\n${errors}")
endif()

# Raw transfers export the last value written, including one written in a
# nested scope. Overwritten writes and paths with no exit are still unused.
file(WRITE "${OUTPUT}-observed.x" [=[
[[naked, clobber("t4", "t5")]]
global void resume() {
    { register u32 replaced "t4"; replaced = 1u32; }
    { register u32 restored "t4"; restored = 2u32; }
    $::_eret();
}
[[naked, clobber("t4", "t5")]]
global void enter() {
    register u32 payload "t5";
    payload = 3u32;
    goto resume;
}
[[naked, clobber("t4")]]
global void conditional(in u32 flag "a0") {
    { register u32 before "t4"; before = 3u32; }
    $::_beqz(flag, finish);
    { register u32 after "t4"; after = 4u32; }
finish:
    $::_eret();
}
[[naked, clobber("t4")]]
global void wait_loop(in u32 choice "a0") {
    if (choice == 0u32) {
        register u32 discarded "t4";
        discarded = 4u32;
        for (;;) {}
    }
    register label destination "ra";
    register u32 outgoing "t4";
    outgoing = 7u32;
    goto destination;
}
]=])
execute_process(COMMAND "${CC}" -S -mprofile=vr4300-o32 -O2 -Wall
                        "${OUTPUT}-observed.x" -o "${OUTPUT}-observed.s"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
string(REGEX MATCHALL "set but not used" reports "${errors}")
list(LENGTH reports count)
if(NOT status EQUAL 0 OR NOT count EQUAL 2 OR
   NOT errors MATCHES "'replaced' set but not used" OR
   NOT errors MATCHES "'discarded' set but not used")
    message(FATAL_ERROR "incorrect naked register warnings\n${errors}")
endif()

# The loader of a TLS object needs the thread pointer and the high
# displacement at once. The store needs both while the data stays live.
file(WRITE "${OUTPUT}-addresses.x" [=[
[[thread_local, tls_model("local-exec")]] global u32 cursor;
[[naked, clobber("t6", "t7")]]
global u32 read_tls() -> "v0" {
    register u32 value "v0";
    register label done "ra";
    value = cursor;
    cursor = value;
    goto done;
}
global u32 array[2];
[[naked, clobber("t6")]]
global u32 first() -> "v0" {
    register u32 *base "t6";
    register u32 value "v0";
    register label done "ra";
    base = &array[0];
    value = *base;
    goto done;
}
]=])
set(SOURCE "${OUTPUT}-addresses.x")
compile(addresses -target mips-unknown-elf -march=mips32r2 -mabi=o32 -O2)
expect(tls "${text}" "rdhwr[\t ]+[$](t6|t7|v0),[$]29")
expect(address "${text}" "lui[\t ]+[$]t6,%hi[(]array[)]")
expect(address "${text}" "addiu[\t ]+[$]t6,[$]t6,%lo[(]array[)]")

file(WRITE "${OUTPUT}-pressure.x" [=[
global u32 [[atomic]] cell;
[[naked, clobber("t6")]]
global u32 short_contract(in u32 mask "a0") -> "v0" {
    register u32 result "v0";
    register label done "ra";
    result = $::atomic_fetch_or(&cell, mask, $::memory::seq_cst);
    goto done;
}
]=])
execute_process(COMMAND "${CC}" -S -mprofile=vr4300-o32 -O2
                        "${OUTPUT}-pressure.x" -o "${OUTPUT}-pressure.s"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(status EQUAL 0 OR NOT errors MATCHES "a naked function value needs a register")
    message(FATAL_ERROR "expected an allocation failure for an undersized contract\n${errors}")
endif()

# A tail jump can neither save nor restore the callee's extra clobbers.
file(WRITE "${OUTPUT}-clobbers.x" [=[
[[naked, clobber("t5")]] void take(u32 key "a0");
[[naked, clobber()]] global void unprotected(u32 key "a0") {
    [[musttail]] return take(key);
}
[[naked, clobber("t5")]] global void covered(u32 key "a0") {
    [[musttail]] return take(key);
}
]=])
foreach(flag -Wnaked-tail-clobbers -Wno-naked-tail-clobbers -Werror=naked-tail-clobbers)
    execute_process(COMMAND "${CC}" -S -mprofile=vr4300-o32 -O2 ${flag}
                            "${OUTPUT}-clobbers.x" -o "${OUTPUT}-clobbers.s"
                    RESULT_VARIABLE status ERROR_VARIABLE errors)
    string(REGEX MATCHALL "outside the naked function's clobber contract" reports "${errors}")
    list(LENGTH reports count)
    if(flag MATCHES "Wno")
        if(status OR count)
            message(FATAL_ERROR "disabled naked tail warning\n${errors}")
        endif()
    elseif(NOT count EQUAL 1 OR NOT errors MATCHES "clobbers[.]x:3:[0-9]+: .*'take' may change 't5'" OR
           (flag MATCHES "Werror" AND NOT status) OR (NOT flag MATCHES "Werror" AND status))
        message(FATAL_ERROR "expected one naked tail diagnostic under ${flag}\n${errors}")
    endif()
endforeach()

set(SOURCE "${OUTPUT}-zero.x")
file(WRITE "${SOURCE}" [=[
// No temporary is available to hold either zero.
[[naked, clobber()]]
global void clear_fields(in u32 *base "a0") {
    register label link "ra";
    base[3] = 0u32;
    *(u8 *)base = 0u8;
    goto link;
}
]=])
foreach(cpu r3000 vr4300 mips32r2)
    compile(clear-${cpu} -target mips-unknown-elf -march=${cpu} -mabi=o32 -O2)
    expect(${cpu} "${text}" "\tsw\t[$]zero,12[(][$]a0[)]")
    expect(${cpu} "${text}" "\tsb\t[$]zero,0[(][$]a0[)]")
endforeach()
