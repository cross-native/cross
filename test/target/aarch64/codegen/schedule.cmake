# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(root "${OUTPUT}")
file(MAKE_DIRECTORY "${root}")
file(WRITE "${root}/tune.xm" [=[
cpu "plain" { architecture = "aarch64"; inherits = "cortex-a53"; schedule = []; }
cpu "inherited" { architecture = "aarch64"; inherits = "cortex-a53"; }
cpu "dual" { architecture = "aarch64"; inherits = "generic"; issue_width = 2; }
]=])
set(QEMU_CPU cortex-a53)
set(OPT_LEVEL -O2)
set(off -fno-schedule-insns2)
set(generic -fschedule-insns2 -frename-registers)
set(dual -mtune=dual)
set(a57off -mtune=cortex-a57 -fno-schedule-insns2)
set(a57 -mtune=cortex-a57 -fschedule-insns2)
set(a53off -mtune=cortex-a53 -fno-schedule-insns2)
set(plain -mtune=plain -fschedule-insns2)
set(fixed -mtune=cortex-a53 -fschedule-insns2 -fno-rename-registers)
set(inherited -mtune=inherited)
set(on -mtune=cortex-a53 -fschedule-insns2 -frename-registers)
foreach(mode off a57off a57 a53off plain fixed inherited on dual generic)
    set(OUTPUT "${root}/${mode}")
    set(options "--model=${root}/tune.xm" -fcheck-machine-writes ${${mode}})
    list(JOIN options " " FLAGS)
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
    run_checked(assembly "${CC}" -target aarch64-none-elf -O2 ${options}
                -S "${SOURCE}" -o "${OUTPUT}/code.s")
    file(READ "${OUTPUT}/code.s" asm_${mode})
    foreach(name independent fields update choose dot skip scaled)
        string(REGEX MATCH "\n${name}:[^;]*[.]size ${name}," ${name}_${mode} "${asm_${mode}}")
        if(NOT ${name}_${mode})
            message(FATAL_ERROR "missing ${name} in ${mode}")
        endif()
    endforeach()
    # All memory, call, stack and transfer sites keep their order.
    string(REGEX MATCHALL "\t((ld[a-z]* [^,]+,|st[a-z]* [^,]+,|b[a-z.]*|ret|[a-z]+ sp)[^\n]*)" effects "${asm_${mode}}")
    string(REGEX REPLACE "ldr [wx][0-9]+," "ldr reg," effects "${effects}")
    if(mode MATCHES "off$")
        set(original "${effects}")
    elseif(NOT effects STREQUAL original)
        message(FATAL_ERROR "changed effect order in ${mode}")
    endif()
endforeach()
if(NOT asm_a57 STREQUAL asm_a57off OR NOT asm_plain STREQUAL asm_a53off OR
   NOT asm_inherited STREQUAL asm_on OR NOT asm_dual STREQUAL asm_on)
    message(FATAL_ERROR "unexpected explicit or inherited schedule")
endif()
if(NOT scaled_off MATCHES "\tlsrv [^\n]+\n\tmul " OR
   NOT scaled_generic MATCHES "\tmul [^\n]+\n\tlsrv " OR
   NOT scaled_generic STREQUAL scaled_on OR NOT independent_generic STREQUAL independent_on)
    message(FATAL_ERROR "expected early multiply and load scheduling\n${scaled_generic}")
endif()
if(NOT dot_generic MATCHES "\tldp " OR
   NOT dot_generic MATCHES "\tldr [^\n]+uxtw #2[^\n]+\n\tldr [^\n]+uxtw #2[^\n]+\n\tadd [^\n]+, #1\n" OR
   NOT skip_generic MATCHES "\tadd [^\n]+, #1\n\tcmp " OR
   NOT dot_on MATCHES "\tadd [^\n]+, #1\n\tcmp " OR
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
if(NOT update_on STREQUAL update_a53off OR NOT choose_on MATCHES "\tbr x" OR
   NOT update_on MATCHES "\tstlr " OR NOT update_on MATCHES "\tldar ")
    message(FATAL_ERROR "missing indirect branch or changed ordered accesses")
endif()
# Debug anchors on expanded constants and elided copies must follow
# their source word without changing any instruction in the schedule.
run_checked(debug "${CC}" -target aarch64-none-elf -O2 ${options} -g
            -S "${SOURCE}" -o "${OUTPUT}/debug.s")
file(READ "${OUTPUT}/debug.s" described)
string(FIND "${described}" "\n.section .debug_" cut)
if(NOT cut EQUAL -1)
    string(SUBSTRING "${described}" 0 ${cut} described)
endif()
string(REGEX MATCHALL "\n\t[^.\n][^\n]*" before "${asm_generic}")
string(REGEX MATCHALL "\n\t[^.\n][^\n]*" after "${described}")
if(NOT before STREQUAL after)
    message(FATAL_ERROR "debug records changed the schedule")
endif()

foreach(level O3 Os)
    set(OUTPUT "${root}/${level}")
    set(OPT_LEVEL "-${level}")
    set(FLAGS -fcheck-machine-writes)
    set(QEMU_CPU cortex-a57)
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
endforeach()
