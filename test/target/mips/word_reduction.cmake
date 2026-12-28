# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(check_variant name expect)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls --print-machine-after=final
                ${ARGN} "${SOURCE}" -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE issued)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} failed\n${issued}")
    endif()
    # Full products replace a whole carry chain. The cost override
    # below changes the loop recurrence, not the straight-line pair.
    set(pairs 0)
    if(name MATCHES "^mips(el)?-r2$" OR name STREQUAL "expensive")
        set(pairs 1)
    endif()
    foreach(op madd maddu msub)
        string(REGEX MATCHALL "mips\\.issued\\.${op} " words "${issued}")
        list(LENGTH words count)
        set(want ${expect})
        if(op STREQUAL "madd")
            math(EXPR want "${expect} + ${pairs}")
        elseif(op STREQUAL "maddu")
            set(want ${pairs})
        endif()
        if(NOT count EQUAL want)
            message(FATAL_ERROR "${name}: expected ${want} ${op}, found ${count}")
        endif()
    endforeach()
endfunction()

foreach(arch mips mipsel)
    check_variant(${arch}-r2 1 -target ${arch}-unknown-elf -march=mips32r2 -mabi=o32)
    check_variant(${arch}-r6 0 -target ${arch}-unknown-elf -march=mips32r6 -mabi=o32)
    check_variant(${arch}-r3000 0 -target ${arch}-unknown-elf -march=r3000 -mabi=o32)
    check_variant(${arch}-disabled 0 -target ${arch}-unknown-elf
                  -march=mips32r2 -mabi=o32 -fno-machine-combine)
endforeach()
foreach(arch mips64 mips64el)
    check_variant(${arch}-n64 1 -target ${arch}-unknown-elf -march=mips64 -mabi=n64)
endforeach()
check_variant(allegrex 1 -mprofile=psp-allegrex)

file(WRITE "${OUTPUT}-cost.xm" [=[
cpu "test-word-accumulator-cost" {
    architecture = "mips";
    inherits = "mips32r2";
    instruction "madd" { latency = 12; }
    instruction "msub" { latency = 12; }
}
]=])
check_variant(expensive 0 -target mips-unknown-elf -march=mips32r2 -mabi=o32
              "--model=${OUTPUT}-cost.xm" -mtune=test-word-accumulator-cost)

function(check_index name expect)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls -target mips-unknown-elf
                -march=r3000 -mabi=o32 ${ARGN} "${SOURCE}" -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE diagnostic)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} failed\n${diagnostic}")
    endif()
    file(READ "${OUTPUT}-${name}.s" assembly)
    string(FIND "${assembly}" "\nstrided_dot:" first)
    string(FIND "${assembly}" "\n.end strided_dot" last)
    if(first LESS 0 OR last LESS first)
        message(FATAL_ERROR "${name}: missing strided_dot")
    endif()
    math(EXPR length "${last} - ${first}")
    string(SUBSTRING "${assembly}" ${first} ${length} body)
    if(expect AND NOT body MATCHES "[\t ]subu[\t ]")
        message(FATAL_ERROR "${name}: missing the per-term subtract")
    elseif(NOT expect AND body MATCHES "[\t ]subu[\t ]")
        message(FATAL_ERROR "${name}: retained the per-term subtract")
    endif()
endfunction()

check_index(stride 0)
check_index(stride-pointer 0 -fno-combine-addresses)
check_index(stride-disabled 1 -fno-ivopts -fno-combine-addresses)

function(check_pointer arch cpu suffix expect)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls -fno-unroll-loops
                -target ${arch}-unknown-elf -march=${cpu} -mabi=o32
                --print-machine-after=form-hilo-reductions ${ARGN} "${SOURCE}"
                -o "${OUTPUT}-${arch}-${cpu}-${suffix}.s"
        RESULT_VARIABLE status ERROR_VARIABLE machine)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${arch}-${cpu}-${suffix} failed\n${machine}")
    endif()
    string(REGEX MATCH "function strided_base_dot\n[^#]*" body "${machine}")
    if(body STREQUAL "")
        message(FATAL_ERROR "${arch}-${cpu}-${suffix}: missing strided_base_dot")
    endif()
    if(expect AND NOT body MATCHES "mips\\.pointer\\.offset [^\n]+, 96:s32")
        message(FATAL_ERROR "${arch}-${cpu}-${suffix}: missing the byte stride")
    elseif(NOT expect AND body MATCHES "mips\\.pointer\\.offset [^\n]+, 96:s32")
        message(FATAL_ERROR "${arch}-${cpu}-${suffix}: unexpected byte stride")
    endif()
endfunction()

function(check_halfword_phi arch cpu suffix expect)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls -target ${arch}-unknown-elf
                -march=${cpu} -mabi=o32 --print-machine-after=fold-narrow-extensions
                ${ARGN} "${SOURCE}" -o "${OUTPUT}-${arch}-${cpu}-phi-${suffix}.s"
        RESULT_VARIABLE status ERROR_VARIABLE machine)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${arch}-${cpu}-${suffix} failed\n${machine}")
    endif()
    string(REGEX MATCH "function visit_links\n[^#]*" body "${machine}")
    if(NOT body MATCHES ":i16 = mips\\.phi ")
        message(FATAL_ERROR "${arch}-${cpu}-${suffix}: missing the halfword PHI")
    endif()
    if(expect AND NOT body MATCHES "mips\\.zext [^\n]+:i16")
        message(FATAL_ERROR "${arch}-${cpu}-${suffix}: missing the halfword extension")
    elseif(NOT expect AND body MATCHES "mips\\.zext [^\n]+:i16")
        message(FATAL_ERROR "${arch}-${cpu}-${suffix}: retained the halfword extension")
    endif()
endfunction()

foreach(arch mips mipsel)
    foreach(cpu r3000 vr4300 mips32r2)
        check_pointer(${arch} ${cpu} pointer 1)
        check_pointer(${arch} ${cpu} disabled 0 -fno-ivopts)
        check_pointer(${arch} ${cpu} size 1 -Os)
        check_halfword_phi(${arch} ${cpu} folded 0)
        check_halfword_phi(${arch} ${cpu} disabled 1 -fno-machine-combine)
    endforeach()
endforeach()
