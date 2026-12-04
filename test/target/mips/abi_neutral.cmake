# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

set(source "${CMAKE_CURRENT_LIST_DIR}/abi_neutral.x")
if(PROFILE STREQUAL "n64")
    set(entry n64)
    set(profile mips64-n64)
    set(address 64)
    set(slot 8)
    set(word u64)
    set(features "\"fp64\"")
    set(adjust daddiu)
    set(store sd)
    set(load ld)
    set(startup_file variadic_n64_start.s)
else()
    set(entry o32)
    set(profile vr4300-o32)
    set(address 32)
    set(slot 4)
    set(word u32)
    set(features "\"fp32\"")
    set(adjust addiu)
    set(store sw)
    set(load lw)
    set(startup_file variadic_start.s)
endif()

set(name local_order)
set(alignment 8)
set(stack_base 0)
set(arguments "\"t0\", \"t2\", \"t1\", \"t3\", \"s2\", \"t4\", \"s0\", \"t5\"")
set(volatile_saved "\"s0\", \"s2\", \"s5\",")
set(preserved_views "\"s5\"")
set(volatile_floating "")
configure_file("${CMAKE_CURRENT_LIST_DIR}/abi_neutral.xm.in" "${OUTPUT}-order.xm" @ONLY)

set(name local_weak)
set(volatile_saved "\"s0\", \"s2\",")
set(preserved_views "")
configure_file("${CMAKE_CURRENT_LIST_DIR}/abi_neutral.xm.in" "${OUTPUT}-weak.xm" @ONLY)

set(name local_anchor)
set(volatile_saved "\"s0\", \"s1\", \"s2\", \"s3\", \"s4\", \"s5\", \"s6\", \"s7\",")
set(preserved_views "\"t8\"")
configure_file("${CMAKE_CURRENT_LIST_DIR}/abi_neutral.xm.in" "${OUTPUT}-anchor.xm" @ONLY)

set(name local_free)
set(alignment 16)
set(stack_base 24)
set(arguments "\"s3\", \"t3\", \"s1\", \"t1\", \"t2\", \"t0\"")
set(volatile_saved "\"s1\", \"s3\",")
set(preserved_views "\"s5\"")
set(volatile_floating "\"f20\", \"f21\", \"f22\", \"f23\", \"f24\", \"f25\",
        \"f26\", \"f27\", \"f28\", \"f29\", \"f30\", \"f31\",")
configure_file("${CMAKE_CURRENT_LIST_DIR}/abi_neutral.xm.in" "${OUTPUT}-free.xm" @ONLY)

set(flags "--model=${OUTPUT}-order.xm" "--model=${OUTPUT}-free.xm"
    "--model=${OUTPUT}-weak.xm" "--model=${OUTPUT}-anchor.xm"
    "-DORDER_ABI=\"local_order\"" "-DFREE_ABI=\"local_free\""
    "-DWEAK_ABI=\"local_weak\"" "-DANCHOR_ABI=\"local_anchor\""
    "-DENTRY_ABI=\"${entry}\"" "-DWORD=${word}" -ffixed-t6 -ffixed-t7)

if(MODE STREQUAL "codegen")
    execute_process(COMMAND "${CC}" -mprofile=${profile} -mabi=${entry} -O2
        ${flags} -S "${source}" -o "${OUTPUT}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "MIPS custom ABI compile failed\n${errors}")
    endif()
    file(READ "${OUTPUT}.s" text)
    function(body name out)
        string(FIND "${text}" "\n${name}:\n" start)
        string(FIND "${text}" "\n.end ${name}\n" stop)
        if(start EQUAL -1 OR stop EQUAL -1)
            message(FATAL_ERROR "missing ${name}")
        endif()
        math(EXPR length "${stop}-${start}")
        string(SUBSTRING "${text}" ${start} ${length} code)
        set(${out} "${code}" PARENT_SCOPE)
    endfunction()
    body(constants code)
    foreach(endpoint "8|t0|1" "10|t2|2" "9|t1|3" "11|t3|4" "18|s2|5" "16|s0|7")
        string(REPLACE "|" ";" fields "${endpoint}")
        list(GET fields 0 number)
        list(GET fields 1 register)
        list(GET fields 2 value)
        if(NOT code MATCHES "\tli\t[$](${number}|${register}),${value}\n")
            message(FATAL_ERROR "constant ${value} was not formed in register ${number}\n${code}")
        endif()
    endforeach()
    if(code MATCHES "\n\tmove\t[$](8|9|10|11|t0|t1|t2|t3),")
        message(FATAL_ERROR "extraneous argument move\n${code}")
    endif()
    body(pair_result code)
    if(NOT code MATCHES "\tsub[.]d\t[$]f8,[$]f14,[$]f12")
        message(FATAL_ERROR "unexpected floating interface\n${code}")
    endif()
    body(stack_args code)
    if(code MATCHES "\t(s[wd]|sdc1)\t[$](8|9|10|11|t0|t1|t2|t3|f[0-9]+),")
        message(FATAL_ERROR "unexpected variadic register save\n${code}")
    endif()
    body(compare_swap code)
    if(NOT code MATCHES "\tll\t" OR NOT code MATCHES "\tsc\t" OR
       code MATCHES "[$](14|15|t6|t7)[,\n)]")
        message(FATAL_ERROR "unexpected atomic staging\n${code}")
    endif()
    body(touch_view code)
    if(NOT code MATCHES "\tsd\t[$](21|s5)," OR NOT code MATCHES "\tld\t[$](21|s5),")
        message(FATAL_ERROR "the preserved GPR view needs a doubleword save\n${code}")
    endif()
    body(bridge_view code)
    if(NOT code MATCHES "\tjal\ttouch_narrow\n")
        message(FATAL_ERROR "a tail transfer would lose the caller's full GPR view\n${code}")
    endif()
    body(anchor_frame code)
    if(NOT code MATCHES "\tmove\t[$](24|t8),[$](29|sp)\n")
        message(FATAL_ERROR "the CFA should be anchored in the modeled preserved GPR\n${code}")
    endif()
    foreach(function repeated_alignment loop_alignment mixed_alignment)
        body(${function} code)
        string(REGEX MATCHALL "\tand\t[$](29|sp|30|fp)," frame_alignments "${code}")
        list(LENGTH frame_alignments count)
        if(NOT count EQUAL 1 OR code MATCHES "\t(lw|ld)\t[$](29|sp),")
            message(FATAL_ERROR "expected one outgoing stack realignment\n${code}")
        endif()
    endforeach()
    body(repeated_alignment code)
    string(REGEX MATCHALL "\tjal\tcheck_call_alignment\n\t[a-z][^\n]*" calls "${code}")
    list(LENGTH calls count)
    if(NOT count EQUAL 3 OR code MATCHES "\tjal\tcheck_call_alignment\n\tnop\n")
        message(FATAL_ERROR "expected a filled delay slot on each aligned call\n${code}")
    endif()
    if(PROFILE STREQUAL "o32")
        file(WRITE "${OUTPUT}-replace.xm" "abi \"x32\" { replaces = true; inherits = \"x32\"; }\n")
        foreach(model shipped replaced)
            set(replacement)
            if(model STREQUAL "replaced")
                set(replacement "--model=${OUTPUT}-replace.xm")
            endif()
            execute_process(COMMAND "${CC}" -mprofile=${profile} -mabi=x32 -O2
                ${flags} ${replacement} -DREPLACEMENT_PROBE -S "${source}"
                -o "${OUTPUT}-${model}.s"
                RESULT_VARIABLE status ERROR_VARIABLE errors)
            if(NOT status EQUAL 0)
                message(FATAL_ERROR "x32 ${model} compile failed\n${errors}")
            endif()
        endforeach()
        execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
            "${OUTPUT}-shipped.s" "${OUTPUT}-replaced.s"
            RESULT_VARIABLE different)
        if(NOT different EQUAL 0)
            message(FATAL_ERROR "An identical x32 replacement changed the assembly")
        endif()
        file(READ "${OUTPUT}-shipped.s" text)
        body(call_replaced_endpoint code)
        if(NOT code MATCHES "\tli\t[$](8|t0),5\n" OR code MATCHES "\tmove\t[$](8|9|10|11|t0|t1|t2|t3),")
            message(FATAL_ERROR "Shipped x32 failed to form arguments in their channels\n${code}")
        endif()
        body(wide_staging_entry code)
        if(code MATCHES "\ts[wd]\t[$](1[6-9]|2[0-3]|s[0-7]),")
            message(FATAL_ERROR "Freeing endpoint registers added a callee save\n${code}")
        endif()
        execute_process(COMMAND "${CC}" -mprofile=${profile} -mabi=local_order
            "--model=${OUTPUT}-order.xm" -O1 -ffp-contract=off -S
            "${CMAKE_CURRENT_LIST_DIR}/scratch_transport.x" -o "${OUTPUT}-pressure.s"
            RESULT_VARIABLE status ERROR_VARIABLE errors)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "custom ABI indirect-call pressure failed to compile\n${errors}")
        endif()
    endif()
    return()
endif()

file(READ "${CMAKE_CURRENT_LIST_DIR}/${startup_file}" startup)
string(APPEND startup "
    .text
    .globl check_stack
check_stack:
    andi $5,$29,15
    jr $31
    nop

    .globl misaligned_bridge
misaligned_bridge:
    move $8,$29
    ${adjust} $29,$29,-32
    ori $29,$29,8
    ${store} $8,16($29)
    ${store} $31,0($29)
    jal bridge_stack
    nop
    ${load} $31,0($29)
    ${load} $29,16($29)
    jr $31
    move $2,$5

    .globl check_call_alignment
check_call_alignment:
    ${load} $2,24($29)
    andi $5,$29,15
    addu $5,$5,$2
    jr $31
    addu $5,$5,$19

    .globl misaligned_repeated
misaligned_repeated:
    move $8,$29
    ${adjust} $29,$29,-48
    ori $29,$29,8
    ${store} $8,16($29)
    ${store} $31,0($29)
    ${store} $16,24($29)
    ${store} $18,32($29)
    jal repeated_alignment
    li $8,5
    sw $5,8($29)
    jal loop_alignment
    li $8,4
    lw $3,8($29)
    addu $5,$5,$3
    ${load} $18,32($29)
    ${load} $16,24($29)
    ${load} $31,0($29)
    ${load} $29,16($29)
    jr $31
    move $2,$5
")
set(SOURCE "${source}")
set(STARTUP "${OUTPUT}-start.s")
file(WRITE "${STARTUP}" "${startup}")
if(PROFILE STREQUAL "n64")
    string(JOIN " " EXTRA_FLAGS ${flags})
    string(REPLACE "\"" "\\\"" EXTRA_FLAGS "${EXTRA_FLAGS}")
    set(LINKER "${CMAKE_CURRENT_LIST_DIR}/bare-n64.ld")
    set(MIPS64_ABI local_order)
    include("${CMAKE_CURRENT_LIST_DIR}/n64_runtime.cmake")
else()
    set(CC_FLAGS "-mprofile=${profile};-mabi=local_order;${flags}")
    set(MIPS_CPUS vr4300)
    set(MIPS_ENDIANS b)
    set(MIPS_SINGLE_CASE ON)
    set(EXPECTED P)
    include("${CMAKE_CURRENT_LIST_DIR}/../../language/semantics/mips.cmake")

    set(CC_FLAGS "-mprofile=${profile};-mabi=local_order;--model=${OUTPUT}-order.xm;-O1;-ffp-contract=off")
    set(SOURCE "${CMAKE_CURRENT_LIST_DIR}/scratch_transport.x")
    string(APPEND OUTPUT "-pressure")
    set(STARTUP "${OUTPUT}-start.s")
    file(READ "${CMAKE_CURRENT_LIST_DIR}/../../support/mips_entry_start.s" startup)
    string(REPLACE "move $16,$29" "move $23,$29" startup "${startup}")
    string(REPLACE "bne $29,$16,fail" "bne $29,$23,fail" startup "${startup}")
    string(REPLACE "bne $2,$0,fail" "bne $5,$0,fail" startup "${startup}")
    file(WRITE "${STARTUP}" "${startup}")
    include("${CMAKE_CURRENT_LIST_DIR}/../../language/semantics/mips.cmake")
endif()
