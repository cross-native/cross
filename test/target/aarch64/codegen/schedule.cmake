# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(root "${OUTPUT}")
file(MAKE_DIRECTORY "${root}")
file(WRITE "${root}/tune.xm" [=[
cpu "plain" { architecture = "aarch64"; inherits = "cortex-a53"; schedule = []; }
cpu "plain57" { architecture = "aarch64"; inherits = "cortex-a57"; schedule = []; }
cpu "inherited" { architecture = "aarch64"; inherits = "cortex-a53"; }
cpu "dual" { architecture = "aarch64"; inherits = "generic"; issue_width = 2; function_alignment = 4; }
]=])
set(slow_model [=[
cpu "slow" {
    architecture = "aarch64";
    inherits = "generic";
    schedule = ["alu=2", "shift=2", "rotate=2", "variable=1", "multiply=4",
                "multiply.issue=2", "fadd=4", "load=2", "load.address=3",
                "load.store=1", "address.extra=1", "pair.alu=1", "pair.memory=1",
                "pair.branch=1", "pair.compare=1", "pair.multiply=1"];
}
]=])
string(REPLACE "alu=2" "alu=1" fast_model "${slow_model}")
string(REPLACE "slow" "late" late_model "${fast_model}")
string(REPLACE "shift=2" "shift=3" late_model "${late_model}")
string(REPLACE "slow" "single" single_model "${fast_model}")
string(REPLACE "pair.alu=1" "pair.alu=0" single_model "${single_model}")
string(REPLACE "slow" "noextra" noextra_model "${fast_model}")
string(REPLACE "address.extra=1" "address.extra=0" noextra_model "${noextra_model}")
file(APPEND "${root}/tune.xm" "${slow_model}${late_model}${single_model}${noextra_model}")
set(QEMU_CPU cortex-a53)
set(OPT_LEVEL -O2)
set(preoff -fno-schedule-insns)
set(slow -mtune=slow)
set(late -mtune=late)
set(single -mtune=single)
set(off -fno-schedule-insns2)
set(generic -fschedule-insns2 -frename-registers)
set(dual -mtune=dual)
set(noextra -mtune=noextra)
set(plain57off -mtune=plain57 -fno-schedule-insns2)
set(plain57 -mtune=plain57)
set(paired -mtune=cortex-a57.cortex-a53)
set(a57preoff -mtune=cortex-a57 -fno-schedule-insns)
set(a57bothoff -mtune=cortex-a57 -fno-schedule-insns -fno-schedule-insns2)
set(a53preoff -mtune=cortex-a53 -fno-schedule-insns)
set(a57fixed -mtune=cortex-a57 -fno-rename-registers)
set(a57off -mtune=cortex-a57 -fno-schedule-insns2)
set(a57 -mtune=cortex-a57 -fschedule-insns2)
set(a53off -mtune=cortex-a53 -fno-schedule-insns2)
set(plainoff -mtune=plain -fno-schedule-insns2)
set(plain -mtune=plain -fschedule-insns2)
set(fixed -mtune=cortex-a53 -fschedule-insns2 -fno-rename-registers)
set(inherited -mtune=inherited)
set(on -mtune=cortex-a53 -fschedule-insns2 -frename-registers)
foreach(mode preoff off slow late single noextra a57bothoff a57preoff a57off plain57off plain57 a57fixed a57
             paired a53preoff a53off plainoff plain fixed inherited on dual generic)
    set(OUTPUT "${root}/${mode}")
    set(options "--model=${root}/tune.xm" -fcheck-machine-writes ${${mode}})
    list(JOIN options " " FLAGS)
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
    run_checked(assembly "${CC}" -target aarch64-none-elf -O2 ${options}
                -S "${SOURCE}" -o "${OUTPUT}/code.s")
    file(READ "${OUTPUT}/code.s" asm_${mode})
    foreach(name independent fields update choose dot skip scaled outside outside_wide shared inside masked masked_wide dependent)
        string(REGEX MATCH "\n${name}:[^;]*[.]size ${name}," ${name}_${mode} "${asm_${mode}}")
        if(NOT ${name}_${mode})
            message(FATAL_ERROR "missing ${name} in ${mode}")
        endif()
    endforeach()
    if(mode MATCHES "^(generic|dual|on|fixed|inherited|noextra|a57|paired|a57fixed|late|single)$")
        if(NOT outside_${mode} MATCHES "\tcmp w[0-9]+, #91\n\tcsel [^\n]+, le\n\tcsel [^\n]+, hi" OR
           NOT outside_wide_${mode} MATCHES "\tcmp x[0-9]+, #307\n\tcsel [^\n]+, gt\n\tcsel [^\n]+, ls")
            message(FATAL_ERROR "missing shared comparison in ${mode}")
        endif()
    elseif(NOT outside_${mode} MATCHES "\tcmp w[0-9]+, #0\n" OR
           NOT outside_wide_${mode} MATCHES "\tcmp x[0-9]+, #0\n")
        message(FATAL_ERROR "unexpected shared comparison in ${mode}")
    endif()
    if(NOT shared_${mode} MATCHES "\tcmp w[0-9]+, #0\n" OR
       NOT inside_${mode} MATCHES "\tcmp w[0-9]+, #0\n")
        message(FATAL_ERROR "lost an independent sign test in ${mode}")
    endif()
    if(mode MATCHES "^(generic|dual|on|fixed|inherited|noextra|a57|paired|a57fixed)$")
        if(NOT masked_${mode} MATCHES "\tbic [^\n]+, asr #31\n\tcmp [^\n]+, #91\n\tbic [^\n]+, asr #31\n\tcsel " OR
           NOT masked_wide_${mode} MATCHES "\tand [^\n]+, asr #63\n\tcmp [^\n]+, #307\n\tcsel [^\n]+, ls" OR
           NOT dependent_${mode} MATCHES "\tcsel [^\n]+, lt\n\tbic [^\n]+, asr #31")
            message(FATAL_ERROR "unexpected sign mask or ordering in ${mode}")
        endif()
    elseif(masked_${mode} MATCHES "\tbic " OR masked_wide_${mode} MATCHES "\tand ")
        message(FATAL_ERROR "unexpected sign mask in ${mode}")
    endif()
    # Only the independent indexed reads in dot may exchange places.
    string(REGEX MATCHALL "\t((ld[a-z]* [^,]+,|st[a-z]* [^,]+,|b([.][a-z]+|r|l|lr)? |ret|[a-z]+ sp)[^\n]*)" effects "${asm_${mode}}")
    string(REGEX REPLACE "ldr [wx][0-9]+," "ldr reg," effects "${effects}")
    # Pricing W products can change the destinations of the unrolled
    # load pairs. Keep all addresses and writebacks in the comparison.
    string(REGEX REPLACE "ldp w[0-9]+, w[0-9]+," "ldp wreg, wreg," effects "${effects}")
    # Scheduling before allocation can also change the index register.
    string(REGEX REPLACE ", [wx][0-9]+, (uxtw|lsl) #3]" ", index, \\1 #3]" effects "${effects}")
    string(REGEX REPLACE "(\tldr reg, \\[x1, w[0-9]+, uxtw #2\\]);(\tldr reg, \\[x0, w[0-9]+, uxtw #2\\])"
                         "\\2;\\1" effects "${effects}")
    if(mode MATCHES "off$")
        set(original "${effects}")
    elseif(NOT effects STREQUAL original)
        message(FATAL_ERROR "changed effect order in ${mode}")
    endif()
endforeach()
# The paired tune inherits the A57 schedule, but enables the in-order
# product and SIMD passes. Compare the independent integer chains.
if(NOT asm_plain57 STREQUAL asm_plain57off OR NOT independent_paired STREQUAL independent_a57 OR
   NOT fields_paired STREQUAL fields_a57 OR NOT scaled_paired STREQUAL scaled_a57 OR
   NOT asm_plain STREQUAL asm_plainoff OR
   NOT asm_inherited STREQUAL asm_on OR NOT asm_dual STREQUAL asm_on)
    message(FATAL_ERROR "unexpected explicit or inherited schedule")
endif()
if(NOT scaled_off MATCHES "\tlsrv [^\n]+\n\tmul " OR
   NOT scaled_generic MATCHES "\tmul [^\n]+\n\tlsrv " OR
   NOT scaled_generic STREQUAL scaled_on OR NOT independent_generic STREQUAL independent_on)
    message(FATAL_ERROR "expected early multiply and load scheduling\n${scaled_generic}")
endif()
if(NOT dot_generic MATCHES "\tldp " OR
   NOT dot_generic MATCHES "\tldr [^\n]+x1, [^\n]+uxtw #2[^\n]+\n\tldr [^\n]+x0, [^\n]+uxtw #2[^\n]+\n\tadd [^\n]+, #1\n" OR
   NOT skip_generic MATCHES "\tadd [^\n]+, #4\n\tcmp " OR
   NOT dot_on STREQUAL dot_generic OR NOT dot_dual STREQUAL dot_generic OR
   NOT dot_noextra MATCHES "\tadd [^\n]+, #1\n\tcmp " OR
   NOT dot_a57 MATCHES "\tadd [^\n]+, #1\n\tcmp " OR
   NOT dot_off MATCHES "\tadd [^\n]+, #1\n\tcmp ")
    message(FATAL_ERROR "unexpected loop address update\n${dot_generic}")
endif()
if(NOT independent_a53off MATCHES "ldr [^\n]+\n\tadd [^\n]+, #3\n" OR
   NOT independent_fixed MATCHES "ldr [^\n]+\n\tadd [^\n]+, #1\n" OR
   NOT independent_fixed STREQUAL independent_on)
    message(FATAL_ERROR "expected the independent sum to hide a load\n${independent_fixed}")
endif()
if(NOT fields_fixed STREQUAL fields_a53off OR NOT fields_on MATCHES "ubfx [^\n]+\n\tubfx ")
    message(FATAL_ERROR "expected both field extracts before their shifts\n${fields_on}")
endif()
# Either scheduler can cover the four-cycle load on its own.
if(NOT independent_a57bothoff MATCHES "ldr [^\n]+\n\tadd [^\n]+, #3\n" OR
   NOT independent_a57preoff MATCHES "\teor [^\n]+\n\tadd [^\n]+, #3\n" OR
   NOT independent_a57off MATCHES "\teor [^\n]+\n\tadd [^\n]+, #3\n" OR
   NOT independent_a57 STREQUAL independent_a57off OR
   NOT independent_a57 STREQUAL independent_a57fixed OR
   NOT fields_a57fixed STREQUAL fields_a57off OR NOT fields_a57 STREQUAL fields_on)
    message(FATAL_ERROR "unexpected A57 load or field scheduling")
endif()
if(NOT update_on STREQUAL update_a53off OR NOT choose_on MATCHES "\tbr x" OR
   NOT update_on MATCHES "\tstlr " OR NOT update_on MATCHES "\tldar ")
    message(FATAL_ERROR "missing indirect branch or changed ordered accesses")
endif()
# Debug anchors on expanded constants and elided copies must follow
# their source word during post-allocation scheduling. Isolate that
# pass here. preschedule.cmake checks the virtual scheduler separately.
run_checked(debug "${CC}" -target aarch64-none-elf -O2 ${options} ${preoff} -g
            -S "${SOURCE}" -o "${OUTPUT}/debug.s")
file(READ "${OUTPUT}/debug.s" described)
string(FIND "${described}" "\n.section .debug_" cut)
if(NOT cut EQUAL -1)
    string(SUBSTRING "${described}" 0 ${cut} described)
endif()
string(REGEX MATCHALL "\n\t[^.\n][^\n]*" before "${asm_preoff}")
string(REGEX MATCHALL "\n\t[^.\n][^\n]*" after "${described}")
if(NOT before STREQUAL after)
    message(FATAL_ERROR "debug records changed the schedule")
endif()

foreach(level O3 Os)
    set(OPT_LEVEL "-${level}")
    foreach(cpu generic cortex-a53 cortex-a57)
        set(OUTPUT "${root}/${level}-${cpu}")
        set(FLAGS "-fcheck-machine-writes -mtune=${cpu}")
        set(QEMU_CPU cortex-a57)
        include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
        if(level STREQUAL "Os")
            set(on_flags -fschedule-insns2)
            set(off_flags -fno-schedule-insns2)
            foreach(mode on off)
                run_checked(size "${CC}" -target aarch64-none-elf -Os "-mtune=${cpu}"
                            ${${mode}_flags} -S "${SOURCE}" -o "${OUTPUT}/${mode}.s")
                file(READ "${OUTPUT}/${mode}.s" size_${mode})
            endforeach()
            if(NOT size_on STREQUAL size_off)
                message(FATAL_ERROR "unexpected scheduling for size with ${cpu}")
            endif()
        endif()
    endforeach()
endforeach()

# Retain indexed accesses. Advancing the index pushes the flag user
# from word 12 to 13, across a three-wide group but within a group of five.
file(APPEND "${root}/tune.xm" [=[
cpu "wide" { architecture = "aarch64"; inherits = "generic"; issue_width = 5; }
]=])
set(wide -mtune=wide)
set(SOURCE "${CMAKE_CURRENT_LIST_DIR}/schedule_indexed.x")
set(OUTPUT "${root}/indexed")
set(OPT_LEVEL -O2)
set(FLAGS "-fno-ivopts -fcheck-machine-writes")
include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
foreach(mode generic dual wide noextra preoff)
    run_checked(indexed "${CC}" -target aarch64-none-elf -O2 -fno-ivopts "--model=${root}/tune.xm"
                ${${mode}} -S "${SOURCE}" -o "${OUTPUT}/${mode}.s")
    file(READ "${OUTPUT}/${mode}.s" code)
    string(REGEX MATCH "\nlimits:[^;]*[.]size limits," body "${code}")
    if(mode STREQUAL "generic")
        if(NOT body MATCHES "\tcmp [^\n]+\n\tcsel [^\n]+\n\tstrb [^\n]+\\[x[0-9]+\\]\n\tcmp [^\n]+\n\tstrb ")
            message(FATAL_ERROR "expected independent store after flag user\n${body}")
        endif()
    elseif(NOT body MATCHES "\tcmp [^\n]+\n\tstrb [^\n]+\\[x[0-9]+\\]\n\tcsel ")
        message(FATAL_ERROR "unexpected store motion in ${mode}\n${body}")
    endif()
endforeach()
