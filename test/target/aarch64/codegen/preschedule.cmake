# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(root "${OUTPUT}")
file(MAKE_DIRECTORY "${root}")
file(WRITE "${root}/tune.xm" [=[
cpu "quick" {
    architecture = "aarch64";
    inherits = "generic";
    schedule = ["alu=1", "shift=2", "rotate=2", "variable=1", "multiply=1",
                "multiply.issue=1", "fadd=1", "load=1", "load.address=3",
                "load.store=1", "address.extra=1", "pair.alu=1", "pair.memory=1",
                "pair.branch=1", "pair.compare=1", "pair.multiply=1"];
}
cpu "pipelined" {
    architecture = "aarch64";
    inherits = "generic";
    schedule = ["alu=1", "shift=2", "rotate=2", "variable=1", "multiply=4",
                "multiply.issue=1", "fadd=4", "load=2", "load.address=3",
                "load.store=1", "address.extra=1", "pair.alu=1", "pair.memory=1",
                "pair.branch=1", "pair.compare=1", "pair.multiply=1"];
}
]=])
set(on -fschedule-insns)
set(off -fno-schedule-insns)
set(quick -mtune=quick)
set(pipelined -mtune=pipelined)
set(plain -mtune=cortex-a72)
set(little -mtune=cortex-a55)
set(debug -g)
# Leave four volatile integer registers or three SIMD registers.
foreach(i RANGE 4 18)
    list(APPEND integer -ffixed-x${i})
endforeach()
foreach(i RANGE 3 31)
    list(APPEND simd -ffixed-v${i})
endforeach()
set(functions place floats pressure ordered products pipeline late_pressure packed_products scalar_products scale_add sums stagger half_sum half_difference truncated_product)
foreach(mode on off quick pipelined plain debug integer simd little)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 -ffp-contract=fast -fno-schedule-insns2
        -fcheck-machine-writes "--model=${root}/tune.xm" ${${mode}}
        -S "${SOURCE}" -o "${root}/${mode}.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${root}/${mode}.s" asm)
    foreach(name IN LISTS functions)
        string(REGEX MATCH "\n${name}:[^;]*[.]size ${name}," body "${asm}")
        string(REGEX MATCHALL "\n\t[^.\n][^\n]*" words "${body}")
        if(NOT words)
            message(FATAL_ERROR "missing ${name} in ${mode}")
        endif()
        list(JOIN words "" ${name}_${mode})
    endforeach()
endforeach()
if(NOT place_on MATCHES "\tldr x[^\n]+\n\tldr w" OR
   NOT place_off MATCHES "\tldr x[^\n]+\n\tadd [^\n]+, #16" OR
   NOT floats_on MATCHES "\tldr d[^\n]+\n\tldr d" OR
   NOT floats_off MATCHES "\tldr d[^\n]+\n\tfadd " OR
   NOT products_on MATCHES "\tmul [^\n]+\n\tmovz [^\n]+\n\tmul " OR
   NOT products_off MATCHES "\tmul [^\n]+\n\teor ")
    message(FATAL_ERROR "missing latency separation before allocation")
endif()
if(NOT pipeline_on MATCHES "\tmul [^\n]+\n\tmul [^\n]+\n\tlsr [^\n]+\n\tmul " OR
   NOT pipeline_pipelined MATCHES "\tmul [^\n]+\n\tmul [^\n]+\n\tmul [^\n]+\n\tmul ")
    message(FATAL_ERROR "unexpected multiply issue interval before allocation")
endif()
foreach(name place floats products pipeline)
    foreach(mode quick plain)
        if(NOT ${name}_${mode} STREQUAL ${name}_off)
            message(FATAL_ERROR "unexpected motion in ${mode} for ${name}")
        endif()
    endforeach()
endforeach()
# A three-term signed-digit expansion costs more than a W multiply.
if(NOT scale_add_on MATCHES "\tmadd w")
    message(FATAL_ERROR "expected a multiply-add for a nontrivial multiplier")
endif()
# The third chain starts beyond the old sixteen-word integer window.
if(NOT sums_on MATCHES "\tsmull [^\n]+\n\tsmull [^\n]+\n\tsmull " OR
   NOT sums_off MATCHES "\tsmull [^\n]+\n\tsmaddl ")
    message(FATAL_ERROR "expected three independent widening products first")
endif()
# Keep both intermediate values live so allocation leaves independent
# registers. With only the physical pass, both FMADDs can start early.
execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 -ffp-contract=fast
    -fno-schedule-insns -fschedule-insns2 -fcheck-machine-writes
    -S "${SOURCE}" -o "${root}/late.s" COMMAND_ERROR_IS_FATAL ANY)
file(READ "${root}/late.s" asm)
string(REGEX MATCH "\nstagger:[^;]*[.]size stagger," body "${asm}")
if(NOT body MATCHES "\tfmadd [^\n]+\n\tfmadd " OR
   NOT stagger_off MATCHES "\tfmadd [^\n]+\n\tfmul ")
    message(FATAL_ERROR "expected independent floating products after allocation")
endif()
# With only six ordinary registers a factor spills. Leave both schedulers
# off to check reuse of the allocated register independently of ordering.
set(few -fno-schedule-insns -fno-schedule-insns2 -fcheck-machine-writes)
foreach(i RANGE 6 28)
    if(NOT i EQUAL 18)
        list(APPEND few -ffixed-x${i})
    endif()
endforeach()
set(reload -fno-cprop-registers)
foreach(mode reuse reload)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 ${few} ${${mode}}
        -S "${SOURCE}" -o "${root}/${mode}.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${root}/${mode}.s" asm)
    foreach(name sums two_sums)
        string(REGEX MATCH "\n${name}:[^;]*[.]size ${name}," body "${asm}")
        string(REGEX MATCHALL "\tldr [^\n]*[[]sp[^\n]*[]]" reads "${body}")
        list(LENGTH reads ${name}_${mode}_count)
    endforeach()
endforeach()
foreach(name sums two_sums)
    if(NOT ${name}_reuse_count LESS ${name}_reload_count OR NOT ${name}_reuse_count)
        message(FATAL_ERROR "missing reuse of a spilled factor in ${name}")
    endif()
endforeach()
# Two independent product chains. With scheduling, the first result
# feeds the third instruction, otherwise it feeds the second.
foreach(name packed_products scalar_products)
    foreach(mode on little off plain)
        string(REGEX MATCHALL "\t(fmadd|fmla) [^\n]+" products "${${name}_${mode}}")
        list(GET products 0 first)
        string(REGEX MATCH "[vs][0-9]+" result "${first}")
        list(GET products 1 second)
        list(GET products 2 third)
        if(mode STREQUAL "on" OR mode STREQUAL "little")
            if(second MATCHES ", ${result}[.,]" OR NOT third MATCHES ", ${result}[.,]")
                message(FATAL_ERROR "expected independent products first in ${name} with ${mode}")
            endif()
        elseif(NOT second MATCHES ", ${result}[.,]")
            message(FATAL_ERROR "unexpected product motion in ${name} with ${mode}")
        endif()
    endforeach()
endforeach()
foreach(name IN LISTS functions)
    if(NOT ${name}_debug STREQUAL ${name}_on)
        message(FATAL_ERROR "debug records changed the schedule for ${name}")
    endif()
endforeach()
# The second load moved above the arithmetic for left. At its use
# (the fifth instruction of place), loaded must name the load register.
string(REGEX MATCH "\tldr w([0-9]+)," load "${place_debug}")
set(reg "${CMAKE_MATCH_1}")
if(NOT load OR NOT place_debug MATCHES "^\n\tldr [^\n]+\n\tldr [^\n]+\n\tadd [^\n]+\n\teor [^\n]+\n\tadd w[0-9]+, w${reg}, #3")
    message(FATAL_ERROR "unexpected location of the use of loaded")
endif()
find_program(LLVM_DWARFDUMP NAMES llvm-dwarfdump REQUIRED)
execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 -ffp-contract=fast -fno-schedule-insns2
    -fcheck-machine-writes "--model=${root}/tune.xm" -g -c "${SOURCE}" -o "${root}/debug.o"
    COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${LLVM_DWARFDUMP}" --verify "${root}/debug.o" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${LLVM_DWARFDUMP}" --name=loaded "${root}/debug.o"
    OUTPUT_VARIABLE location COMMAND_ERROR_IS_FATAL ANY)
if(NOT location MATCHES "[[]0x0*(8|c|10), 0x0*(14|18|1c|20)[)]: DW_OP_reg${reg}[^0-9]")
    message(FATAL_ERROR "wrong location of loaded at its use in place: ${location}")
endif()
if(NOT pressure_on MATCHES "\tldr x[^\n]+\n\tldr x" OR
   NOT pressure_integer MATCHES "\tldr x[^\n]+\n\tadd [^\n]+, #16" OR
   NOT floats_simd MATCHES "\tldr d[^\n]+\n\tfadd " OR
   NOT pressure_simd STREQUAL pressure_on OR NOT floats_integer STREQUAL floats_on)
    message(FATAL_ERROR "unexpected register pressure in the integer or SIMD bank")
endif()
# The independent pair itself fits four registers. A later sequence
# of volatile reads in this block needs five results simultaneously.
if(NOT late_pressure_on MATCHES "\tldr x[^\n]+\n\tldr w" OR
   NOT late_pressure_integer MATCHES "\tldr x[^\n]+\n\tadd [^\n]+, #16")
    message(FATAL_ERROR "missed register pressure outside the scheduling window")
endif()
if(NOT ordered_on STREQUAL ordered_off OR NOT ordered_on MATCHES "\tstr x[^\n]+\n\tldr x")
    message(FATAL_ERROR "moved a volatile access across a store")
endif()
# Only the signed halfword products fit in a signed word by construction.
if(NOT half_sum_on MATCHES "\tsmaddl " OR NOT half_difference_on MATCHES "\tsmsubl " OR
   NOT truncated_product_on MATCHES "\tmul w")
    message(FATAL_ERROR "unexpected widening of an intermediate word product")
endif()
# With contraction disabled the second pair of products can cover the
# first pair's latency, even though the output pointers may alias.
execute_process(COMMAND "${CC}" -target aarch64-none-elf -O2 -fno-schedule-insns2
    -fcheck-machine-writes -ffp-contract=off -S "${SOURCE}" -o "${root}/separate.s"
    COMMAND_ERROR_IS_FATAL ANY)
file(READ "${root}/separate.s" separate)
string(REGEX MATCH "\nscatter:[^;]*[.]size scatter," scatter "${separate}")
if(NOT scatter MATCHES "\tfmul [^\n]+\n\tfmul [^\n]+\n\tfmul [^\n]+\n\tfmul ")
    message(FATAL_ERROR "missed independent products after a scalar store")
endif()
set(QEMU_CPU cortex-a53)
foreach(level O2 O3 Os)
    set(OUTPUT "${root}/${level}")
    set(OPT_LEVEL "-${level}")
    set(FLAGS "-ffp-contract=fast -fcheck-machine-writes -fno-schedule-insns2")
    include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
endforeach()
set(OUTPUT "${root}/spills")
set(OPT_LEVEL -O2)
list(JOIN few " " FLAGS)
include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
