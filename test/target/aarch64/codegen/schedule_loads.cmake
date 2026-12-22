# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(root "${OUTPUT}")
file(MAKE_DIRECTORY "${root}")
set(model [=[
cpu "quick" {
    architecture = "aarch64";
    inherits = "generic";
    schedule = ["alu=1", "shift=2", "rotate=2", "variable=1", "multiply=4",
                "multiply.issue=2", "fadd=4", "load=1", "load.address=1",
                "load.store=1", "address.extra=1", "pair.alu=1", "pair.memory=1",
                "pair.branch=1", "pair.compare=1", "pair.multiply=1"];
}
]=])
string(REPLACE "quick" "late" late_model "${model}")
string(REPLACE "load.address=1" "load.address=3" late_model "${late_model}")
file(WRITE "${root}/tune.xm" "${model}${late_model}")
set(QEMU_CPU cortex-a53)
set(off -fno-schedule-insns2)
set(quick -mtune=quick -fschedule-insns2)
set(late -mtune=late -fschedule-insns2)
foreach(OPT_LEVEL -O2 -O3 -Os -Oz)
    foreach(mode off default quick late)
        set(OUTPUT "${root}/${OPT_LEVEL}-${mode}")
        set(options "--model=${root}/tune.xm" -fcheck-machine-writes ${${mode}})
        list(JOIN options " " FLAGS)
        include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
        run_checked(assembly "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${options}
                    -S "${SOURCE}" -o "${OUTPUT}/code.s")
        file(READ "${OUTPUT}/code.s" code)
        foreach(name chain ordered relaxed store)
            string(REGEX MATCH "\n${name}:\n[^;]*[.]size ${name}," body "${code}")
            if(NOT body)
                message(FATAL_ERROR "missing ${name}")
            endif()
            string(REGEX MATCHALL "\t(ld|st)r [^\n]*" accesses "${body}")
            if(mode STREQUAL "off")
                set(original_${name} "${accesses}")
            elseif(name STREQUAL "chain" AND OPT_LEVEL MATCHES "^-O[23]$" AND
                   (mode STREQUAL "default" OR mode STREQUAL "late"))
                list(GET accesses 1 second)
                if(NOT second MATCHES "\\[x1\\]" OR accesses STREQUAL original_chain)
                    message(FATAL_ERROR "expected independent read in ${mode}\n${body}")
                endif()
            elseif(NOT accesses STREQUAL original_${name})
                message(FATAL_ERROR "unexpected memory order in ${mode}\n${body}")
            endif()
        endforeach()
    endforeach()
endforeach()
