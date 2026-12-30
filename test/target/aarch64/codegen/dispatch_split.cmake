# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(directory "${OUTPUT}")
file(MAKE_DIRECTORY "${directory}")
set(CALLEE_SOURCE "${directory}/tick.x")
file(WRITE "${CALLEE_SOURCE}" "global u32 tick(u32 x) { return x >> 1u32; }\n")
file(WRITE "${directory}/load.xm" [=[
cpu "slow-issue" {
    architecture = "aarch64";
    inherits = "generic";
    instruction "ldr" { latency = 1; issue = 2; }
}
]=])
foreach(mode enabled no_ipa no_allocation slow_issue Os Oz)
    set(OPT_LEVEL -O2)
    set(options -fcheck-machine-writes)
    # Leave four nonvolatile registers for the dispatch and its handlers.
    foreach(n RANGE 23 28)
        list(APPEND options "-ffixed-x${n}")
    endforeach()
    if(mode MATCHES "^O")
        set(OPT_LEVEL -${mode})
    elseif(mode STREQUAL no_ipa)
        list(APPEND options -fno-ipa-ra)
    elseif(mode STREQUAL no_allocation)
        list(APPEND options -fno-register-allocation)
    elseif(mode STREQUAL slow_issue)
        list(APPEND options "--model=${directory}/load.xm" -mtune=slow-issue)
    endif()
    set(OUTPUT "${directory}/${mode}")
    file(MAKE_DIRECTORY "${OUTPUT}")
    execute_process(COMMAND "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${options}
        -S "${SOURCE}" -o "${OUTPUT}/split.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/split.s" assembly)
    string(REGEX MATCH "\nprocess:[^;]*[.]size[ \t]+process" body "${assembly}")
    # The index can stay in a volatile register across the private call.
    # Split it only for the two external calls on the other path, which the
    # source expects less. Without the callee's registers it takes a saved one.
    if(OPT_LEVEL STREQUAL "-O2" AND body MATCHES "ubfx x[0-9]+, [^\n]+\n\tldr w[0-9]+, \\[x[0-9]+, x[0-9]+, lsl #2\\]\n\tcmp ")
        if(mode STREQUAL no_allocation)
            message(FATAL_ERROR "Unexpected register index in ${mode}\n${body}")
        endif()
    elseif(mode STREQUAL enabled)
        message(FATAL_ERROR "Expected an indexed load without a spill\n${body}")
    endif()
    if(mode STREQUAL enabled)
        string(REGEX MATCH "\nroute:[^;]*[.]size[ \t]+route" route "${assembly}")
        if(NOT route MATCHES "ldr x[0-9]+, \\[x(19|2[0-2]), [wx]")
            message(FATAL_ERROR "Expected a preserved dispatch base\n${route}")
        endif()
    endif()
    list(JOIN options " " FLAGS)
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
endforeach()

# Enough handlers for the fetches and the final jump to form separate
# joins. A budget for one operation cannot cover both address loads.
set(labels "layered::op0")
set(handlers "")
foreach(i RANGE 1 127)
    string(APPEND labels ", layered::op${i}")
    string(APPEND handlers "op${i}: a += ${i}u32; goto table[*pc++];\n")
endforeach()
set(SOURCE "${directory}/layered.x")
file(WRITE "${SOURCE}" "
[[noinline, runtime_only]]
global u32 layered(const u8 *pc, u32 a, u32 b) {
    static const label table[] = { ${labels} };
    goto table[*pc++];
op0:
    return a + b;
${handlers}
}
global u32 test_main() {
    u8 stream[4] = {1, 64, 127, 0};
    return layered(stream, 5, 3) == 200u32 ? 0u32 : 1u32;
}
")
foreach(mode enabled limited)
    set(options -fcheck-machine-writes)
    if(mode STREQUAL limited)
        list(APPEND options -fthread-jumps-limit=1)
    endif()
    set(OUTPUT "${directory}/layered-${mode}")
    file(MAKE_DIRECTORY "${OUTPUT}")
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 ${options}
        -S "${SOURCE}" -o "${OUTPUT}/layered.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/layered.s" assembly)
    string(REGEX MATCHALL "\tbr x" jumps "${assembly}")
    list(LENGTH jumps count)
    if((mode STREQUAL enabled AND NOT count EQUAL 128) OR
       (mode STREQUAL limited AND NOT count LESS 128))
        message(FATAL_ERROR "Unexpected number of dispatch sites in ${mode}: ${count}")
    endif()
    set(OPT_LEVEL -O2)
    list(JOIN options " " FLAGS)
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
endforeach()

# Each copy of this shared fetch costs two loads and BR. The function
# budget of 1024 words allows at most 341 copies plus the original site.
set(labels "stream::stop")
set(handlers "")
foreach(i RANGE 1 383)
    string(APPEND labels ", stream::op${i}")
    string(APPEND handlers "op${i}: a += ${i}u32; goto next;\n")
endforeach()
file(WRITE "${directory}/stream.x" "
[[noinline, runtime_only]]
global u32 stream(const u16 *pc, u32 a) {
    static const label table[] = { ${labels} };
next:
    goto table[*pc++];
stop:
    return a;
${handlers}
}
")
execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 -fcheck-machine-writes
    -S "${directory}/stream.x" -o "${directory}/stream.s" COMMAND_ERROR_IS_FATAL ANY)
file(READ "${directory}/stream.s" assembly)
string(REGEX MATCHALL "\tbr x" jumps "${assembly}")
list(LENGTH jumps count)
if(count GREATER 342 OR count LESS 128)
    message(FATAL_ERROR "Unexpected number of budgeted dispatch sites: ${count}")
endif()
