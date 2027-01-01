# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# At -O2, walk of goto_promotion.x, whose loop leaves through a direct goto,
# keeps its locals in registers on x86-64, AArch64, and the VR4300, and
# accesses no stack slot; at -O0 its locals stay in their slots.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(function_body name symbol result)
    execute_process(
        COMMAND "${CC}" -S -fno-reorder-blocks-and-partition ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}.${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

set(stack "\\(%rsp\\)|\\[sp[],]|\\(\\$(sp|29)\\)")
set(configs_x86_64 "x86_64|-target\;x86_64-unknown-linux-gnu")
set(configs_aarch64 "aarch64|-target\;aarch64-none-elf")
set(configs_mips "mips|-mprofile=vr4300-o32")
foreach(config IN LISTS configs_${TEST_ARCH})
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    function_body(${name} walk body -O2 ${fields})
    if(body MATCHES "${stack}")
        message(FATAL_ERROR "${name} walk accesses a stack slot at -O2\n${body}")
    endif()
    function_body(${name}_O0 walk body -O0 ${fields})
    if(NOT body MATCHES "${stack}")
        message(FATAL_ERROR "${name} walk keeps its locals out of their slots at -O0\n${body}")
    endif()
    function_body(${name}_dispatch dispatch body -O2 ${fields})
    if(body MATCHES "${stack}")
        message(FATAL_ERROR "${name} dispatch accesses a stack slot at -O2\n${body}")
    endif()
    function_body(${name}_mixed accumulate_stream body -O2 -fcheck-machine-writes ${fields})
    if(body MATCHES "${stack}")
        message(FATAL_ERROR "${name} mixed handler entries kept the accumulator in memory")
    endif()
    function_body(${name}_stacked stacked body -O2 ${fields})
    if(NOT body MATCHES "[.]label[.][^\n]*:\n[^\t\n]*[.]label[.][^\n]*:\n[^\t\n]*[.]label[.][^\n]*:\n")
        message(FATAL_ERROR "${name} keeps the labels of one handler apart\n${body}")
    endif()
    function_body(${name}_size accumulate_stream small -Os -fcheck-machine-writes ${fields})
    if(small MATCHES "${stack}")
        message(FATAL_ERROR "${name} mixed handler entries kept the accumulator in memory at -Os")
    endif()
    if(name STREQUAL mips)
        # Promotion produces one dispatch. Each of the three paths can
        # then issue the bare jump in place of its branch to the join.
        string(REGEX MATCHALL "\tjr[ \t]+[^\n]+" jumps "${body}")
        list(FILTER jumps EXCLUDE REGEX "[$]ra")
        list(LENGTH jumps count)
        if(NOT count EQUAL 3)
            message(FATAL_ERROR "VR4300 expected three threaded dispatches after promotion")
        endif()
        function_body(${name}_shared accumulate_stream body -O2 -fno-thread-jumps
                      -fcheck-machine-writes ${fields})
        string(REGEX MATCHALL "\tjr[ \t]+[^\n]+" jumps "${body}")
        list(FILTER jumps EXCLUDE REGEX "[$]ra")
        list(LENGTH jumps count)
        if(NOT count EQUAL 1 OR body MATCHES "${stack}")
            message(FATAL_ERROR "VR4300 expected one shared dispatch after promotion")
        endif()
    endif()
    function_body(${name}_separate accumulate_stream body -O2 -fno-tree-copy-prop ${fields})
    if(NOT body MATCHES "${stack}")
        message(FATAL_ERROR "${name} unexpectedly promoted the separate dispatches")
    endif()
    foreach(calls 1 4)
        set(extra)
        if(calls EQUAL 4)
            set(extra -fno-tree-tail-merge)
        endif()
        function_body(${name}_${calls} interpret body -O2 -fno-eval-calls ${extra} ${fields})
        if(name STREQUAL mips AND calls EQUAL 1)
            string(REGEX MATCHALL "\tjr[ \t]+[^\n]+" jumps "${body}")
            list(FILTER jumps EXCLUDE REGEX "[$]ra")
            list(LENGTH jumps count)
            if(NOT count EQUAL 1)
                message(FATAL_ERROR "VR4300 expected one dispatch site\n${body}")
            endif()
        endif()
        string(REGEX MATCHALL "advance" sites "${body}")
        list(LENGTH sites count)
        if(NOT count EQUAL calls)
            message(FATAL_ERROR "${name} expected ${calls} slow path calls\n${body}")
        endif()
    endforeach()
endforeach()

if(TEST_ARCH STREQUAL "mips")
    return()
endif()

# A tune can keep a single site even on an ISA that permits copying.
set(model "${OUTPUT}.xm")
file(WRITE "${model}" [=[
cpu "shared" {
    architecture = "x86-64";
    inherits = "generic";
    per_site_indirect_prediction = false;
}
cpu "shared" {
    architecture = "aarch64";
    inherits = "cortex-a57";
    per_site_indirect_prediction = false;
}
cpu "one-copy" {
    architecture = "aarch64";
    inherits = "cortex-a57";
    switch_dispatch_growth = 7;
}
cpu "no-tables" {
    architecture = "aarch64";
    inherits = "cortex-a57";
    switch_dispatch_cost = 0;
}
cpu "cheap-miss" {
    architecture = "aarch64";
    inherits = "cortex-a57";
    indirect_miss_cost = 2;
}
cpu "slow-test" {
    architecture = "aarch64";
    inherits = "generic";
    instruction "cbz" { latency = 10; }
    instruction "cbnz" { latency = 10; }
}
cpu "wide-load" {
    architecture = "aarch64";
    inherits = "generic";
    instruction "ldr" { issue = 4; }
}
cpu "slow-load" {
    architecture = "aarch64";
    inherits = "cortex-a53";
    instruction "ldr" { issue = 4; }
}
]=])

function(check_jumps tag symbol expected)
    function_body(${arch}_${tag} ${symbol} body -O2 -target ${triple} "--model=${model}"
                  -fcheck-machine-writes -fno-eval-calls ${ARGN})
    string(REGEX MATCHALL "${pattern}" jumps "${body}")
    list(LENGTH jumps count)
    if(NOT count EQUAL expected)
        message(FATAL_ERROR "${arch} ${tag} expected ${expected} indirect jumps\n${body}")
    endif()
endfunction()

set(tuned_architectures_x86_64 x86_64)
set(tuned_architectures_aarch64 aarch64)
foreach(arch IN LISTS tuned_architectures_${TEST_ARCH})
    if(arch STREQUAL x86_64)
        set(triple x86_64-unknown-linux-gnu)
        set(pattern "jmp[ \t]+[*]")
    else()
        set(triple aarch64-none-elf)
        set(pattern "\tbr[ \t]+x")
    endif()
    check_jumps(speed process 4 -fthread-jumps)
    check_jumps(size process 1 -Os)
    check_jumps(limited process 1 -fthread-jumps-limit=0)
    check_jumps(disabled process 1 -fno-thread-jumps)
    check_jumps(shared process 1 -mtune=shared)
endforeach()

if(TEST_ARCH STREQUAL "x86_64")
    function_body(temporary write_word body -O2 -target x86_64-unknown-linux-gnu
                  -mabi=sysv_abi -fcheck-machine-writes)
    if(body MATCHES "[(]%r[bs]p[)]")
        message(FATAL_ERROR "handler-local union went through the frame\n${body}")
    endif()
    foreach(level O2 Os)
        function_body(cells_${level} run_cells body -${level} -target x86_64-unknown-linux-gnu
                      -mabi=sysv_abi -fcheck-machine-writes)
        if(body MATCHES "[(]%rsp[)]")
            message(FATAL_ERROR "handler-local records went through the frame at -${level}\n${body}")
        endif()
    endforeach()

    # The cursor update and its phi can share a register across the call.
    function_body(cursor scan body -O2 -target x86_64-unknown-linux-gnu -fno-eval-calls
                  -fcheck-machine-writes)
    if(NOT body MATCHES "call[ \t]+advance" OR body MATCHES "4\\(%" OR
       NOT body MATCHES "addq[ \t]+\\$4,")
        message(FATAL_ERROR "scan did not reuse the updated cursor\n${body}")
    endif()

    # An independently live index still belongs in the addressing mode.
    function_body(carried pick body -O2 -target x86_64-unknown-linux-gnu -fno-eval-calls
                  -fcheck-machine-writes)
    if(NOT body MATCHES "call[ \t]+advance" OR
       NOT body MATCHES "movl[ \t]+\\(%[a-z0-9]+,%[a-z0-9]+,4\\)")
        message(FATAL_ERROR "pick did not retain the indexed load\n${body}")
    endif()
    return()
endif()

set(arch aarch64)
# The longer tail has a load with writeback, a mask and table addressing.
# The poll and range check lead to a shared table. The original
# dispatch stays reachable from the poll handler and function entry.
check_jumps(table guarded_switch 9 -mtune=cortex-a57)
check_jumps(table_debug guarded_switch 9 -mtune=cortex-a57 -g)
check_jumps(table_one guarded_switch 2 -mtune=one-copy)
check_jumps(table_off guarded_switch 1 -mtune=no-tables)
check_jumps(table_shared guarded_switch 1 -mtune=shared)
check_jumps(table_cheap guarded_switch 1 -mtune=cheap-miss)
check_jumps(table_limit guarded_switch 1 -fthread-jumps-limit=0)
check_jumps(table_disabled guarded_switch 1 -fno-thread-jumps)

check_jumps(big interpret 4 -mtune=cortex-a57)
check_jumps(little interpret 4 -mtune=cortex-a53)
check_jumps(small_budget interpret 1 -fthread-jumps-limit=3)
check_jumps(expensive interpret 1 -mtune=slow-load)
check_jumps(cheap_miss interpret 1 -mtune=cheap-miss)
check_jumps(inherited scatter 5 -mtune=cortex-a72)

# Cross-jumping must keep the individual paths into the computed jump.
check_jumps(scatter scatter 5 -mtune=cortex-a57)
check_jumps(scatter_little scatter 5 -mtune=cortex-a53)
check_jumps(scatter_shared scatter 1 -mtune=shared)
check_jumps(scatter_size scatter 1 -Os)
check_jumps(scatter_disabled scatter 1 -fno-thread-jumps)

# Compete for a small register set. The shared table load should
# remain independent of the stack on the returning paths.
set(pressure)
foreach(reg RANGE 6 28)
    if(NOT reg EQUAL 18)
        list(APPEND pressure -ffixed-x${reg})
    endif()
endforeach()
function_body(pressure fold body -O2 -target aarch64-none-elf -fno-eval-calls
              -fthread-jumps-limit=0 -fcheck-machine-writes ${pressure})
string(FIND "${body}" "\tldrb " fetch)
string(FIND "${body}" "\tbr " jump)
if(fetch LESS 0 OR jump LESS fetch)
    message(FATAL_ERROR "Missing dispatch in fold\n${body}")
endif()
math(EXPR length "${jump} - ${fetch}")
string(SUBSTRING "${body}" ${fetch} ${length} dispatch)
if(dispatch MATCHES "\\[sp")
    message(FATAL_ERROR "Dispatch reloads from the stack\n${body}")
endif()

# Under pressure, keep the array bases through the indirect jump.
# Raising only load issue cost makes the dependent-load premium zero.
set(limited -O2 -target aarch64-none-elf -fno-eval-calls -fno-ipa-ra
            -fthread-jumps-limit=0 -fcheck-machine-writes "--model=${model}")
foreach(reg RANGE 24 28)
    list(APPEND limited -ffixed-x${reg})
endforeach()
function_body(split lookup body ${limited})
if(body MATCHES "ldr x[0-9]+, \\[sp" OR
   NOT body MATCHES "str w[0-9]+, \\[sp, #48\\]\n\tbl mix\n\tldr w[0-9]+, \\[sp, #48\\]")
    message(FATAL_ERROR "Expected a word split across the first call\n${body}")
endif()
function_body(no_split lookup body ${limited} -mtune=wide-load)
if(NOT body MATCHES "ldr x[0-9]+, \\[sp")
    message(FATAL_ERROR "Expected the original allocation without a load premium\n${body}")
endif()

# A returning handler can reuse the guarded header's register.
set(guard -O2 -target aarch64-none-elf -fno-eval-calls -fno-ipa-ra
          -fthread-jumps-limit=0 -fcheck-machine-writes "--model=${model}")
function_body(join guarded body ${guard} -fcprop-registers)
function_body(separate guarded original ${guard} -fno-cprop-registers)
set(transfer "eor w[^\n]+\n\tmov w")
if(body MATCHES "${transfer}" OR NOT original MATCHES "${transfer}")
    message(FATAL_ERROR "Unexpected dispatch join copies\n${body}\n${original}")
endif()

# Reusing the predicate flags can expose a late compare against zero.
function_body(test_zero guarded fused ${guard} -fcompare-branch-fusion)
function_body(test_pair guarded separate ${guard} -fno-compare-branch-fusion)
function_body(test_slow guarded slow ${guard} -mtune=slow-test)
if(NOT fused MATCHES "cbn?z w" OR fused MATCHES "cmp w[0-9]+, #0" OR
   NOT separate MATCHES "cmp w[0-9]+, #0" OR NOT slow MATCHES "cmp w[0-9]+, #0")
    message(FATAL_ERROR "Unexpected zero test\n${fused}\n${separate}\n${slow}")
endif()
