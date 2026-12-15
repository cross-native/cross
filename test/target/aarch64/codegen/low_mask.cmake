# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(directory "${OUTPUT}")
file(MAKE_DIRECTORY "${directory}")
file(WRITE "${directory}/slow.xm" [=[
cpu "slow-inverted" {
    architecture = "aarch64";
    inherits = "generic";
    instruction "bic" { latency = 12; }
    instruction "orn" { latency = 12; }
    instruction "eon" { latency = 12; }
}
]=])
foreach(mode enabled disabled slow Os Oz)
    set(options -fcheck-machine-writes)
    set(OPT_LEVEL -O2)
    if(mode STREQUAL disabled)
        list(APPEND options -fno-machine-combine)
    elseif(mode STREQUAL slow)
        list(APPEND options "--model=${directory}/slow.xm" -mtune=slow-inverted)
    elseif(mode MATCHES "^O")
        set(OPT_LEVEL -${mode})
    endif()
    set(OUTPUT "${directory}/${mode}")
    file(MAKE_DIRECTORY "${OUTPUT}")
    execute_process(COMMAND "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${options}
        -S "${SOURCE}" -o "${OUTPUT}/mask.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}/mask.s" assembly)
    foreach(name keep set_low flip share)
        string(REGEX MATCH "\n${name}:[^;]*[.]size[ \t]+${name}" body "${assembly}")
        if(mode MATCHES "^(disabled|slow)$" OR name STREQUAL share)
            if(body MATCHES "\t(bic|orn|eon) ")
                message(FATAL_ERROR "Unexpected inverted mask in ${mode}\n${body}")
            endif()
        elseif(NOT body MATCHES "\t(bic|orn|eon) " OR body MATCHES "\tsub ")
            message(FATAL_ERROR "Missing inverted mask in ${mode}\n${body}")
        endif()
    endforeach()
    list(JOIN options " " FLAGS)
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
endforeach()
