# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(root "${OUTPUT}")
file(MAKE_DIRECTORY "${root}")
file(WRITE "${root}/tune.xm" [=[
cpu "stock" {
    architecture = "aarch64";
    inherits = ["armv8-a", "cost-gcc-cortexa57"];
    per_site_indirect_prediction = true;
}
cpu "plain" { architecture = "aarch64"; inherits = "generic"; schedule = []; }
cpu "inherited" { architecture = "aarch64"; inherits = "generic"; }
]=])
set(QEMU_CPU cortex-a53)
set(OPT_LEVEL -O2)
set(off -fno-schedule-insns2)
set(stock -mtune=stock -fschedule-insns2)
set(plain -mtune=plain -fschedule-insns2)
set(fixed -fschedule-insns2 -fno-rename-registers)
set(inherited -mtune=inherited)
set(a53 -mtune=cortex-a53)
set(on -fschedule-insns2 -frename-registers)
foreach(mode off stock plain fixed inherited a53 on)
    set(OUTPUT "${root}/${mode}")
    set(options "--model=${root}/tune.xm" -fcheck-machine-writes ${${mode}})
    list(JOIN options " " FLAGS)
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
    run_checked(assembly "${CC}" -target aarch64-none-elf -O2 ${options}
                -S "${SOURCE}" -o "${OUTPUT}/code.s")
    file(READ "${OUTPUT}/code.s" asm_${mode})
    foreach(name independent fields update choose)
        string(REGEX MATCH "\n${name}:[^;]*[.]size ${name}," ${name}_${mode} "${asm_${mode}}")
        if(NOT ${name}_${mode})
            message(FATAL_ERROR "missing ${name} in ${mode}")
        endif()
    endforeach()
    # All memory, call, stack and transfer sites keep their order.
    string(REGEX MATCHALL "\t((ld[a-z]* [^,]+,|st[a-z]* [^,]+,|b[a-z.]*|ret|[a-z]+ sp)[^\n]*)" effects "${asm_${mode}}")
    string(REGEX REPLACE "ldr [wx][0-9]+," "ldr reg," effects "${effects}")
    if(mode STREQUAL "off")
        set(original "${effects}")
    elseif(NOT effects STREQUAL original AND NOT mode STREQUAL "a53")
        message(FATAL_ERROR "changed effect order in ${mode}")
    endif()
endforeach()
if(NOT asm_stock STREQUAL asm_off OR NOT asm_plain STREQUAL asm_off OR
   NOT asm_inherited STREQUAL asm_on)
    message(FATAL_ERROR "explicit or inherited schedule ignored")
endif()
if(NOT independent_off MATCHES "ldr [^\n]+\n\tadd [^\n]+, #3\n" OR
   NOT independent_fixed MATCHES "ldr [^\n]+\n\tadd [^\n]+, #1\n" OR
   NOT independent_fixed STREQUAL independent_on)
    message(FATAL_ERROR "expected the independent sum to hide a load\n${independent_fixed}")
endif()
if(NOT fields_fixed STREQUAL fields_off OR NOT fields_on MATCHES "ubfx [^\n]+\n\tubfx " OR
   NOT fields_a53 MATCHES "ubfx [^\n]+\n\tubfx ")
    message(FATAL_ERROR "expected both field extracts before their shifts\n${fields_on}")
endif()
if(NOT update_on STREQUAL update_off OR NOT choose_on MATCHES "\tbr x" OR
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
string(REGEX MATCHALL "\n\t[^.\n][^\n]*" before "${asm_on}")
string(REGEX MATCHALL "\n\t[^.\n][^\n]*" after "${described}")
if(NOT before STREQUAL after)
    message(FATAL_ERROR "debug records changed the schedule")
endif()
