# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The dynamic ABI on the VR4300: `across`, whose parameters outlive calls to
# a registered function, receives them in s-registers that it changes
# freely, so it neither moves nor saves them, and saves no other s-register,
# since its callers keep only what its summary leaves them; `forward`
# receives what it passes to `leaf` where leaf reads it, with words that need
# no extension; `split` returns the cells of its out parameters in
# registers, which `halves` reads, so neither touches a channel, and which
# `order` takes as `sorted_halves` passes them, so nothing moves between the
# calls; `doubled` computes the channel address it passes to a registered
# callee in its argument register, and saves no `fp`, which it keeps, like
# its kept s-registers, only as far as that o32 callee does; `capped`,
# which every call passes 9, compares with it directly, and `capped_sum`
# does not pass it; `around` keeps a value across calls of a registered
# callee that no other definition may replace without an s-register. Without
# -fipa-ra both keep the Cross convention.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile label)
    execute_process(COMMAND "${CC}" -S -fno-eval-calls -target mips-unknown-elf
                            -march=vr4300 -mabi=o32 ${ARGN} "${SOURCE}"
                            -o "${OUTPUT}/${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}/${label}.s" assembly)
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

# The body of the private function whose link name ends in `name`.
function(body name)
    string(REGEX MATCH "\n(__cross_static_[0-9]+_${name}):\n" label "${assembly}")
    if(NOT label)
        message(FATAL_ERROR "no function ${name} in\n${assembly}")
    endif()
    set(symbol "${CMAKE_MATCH_1}")
    string(FIND "${assembly}" "\n${symbol}:\n" start)
    string(FIND "${assembly}" "\n.end ${symbol}" end)
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    set(text "${text}" PARENT_SCOPE)
endfunction()

function(expect label pattern present)
    if(present AND NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${label} lacks '${pattern}'\n${text}")
    elseif(NOT present AND text MATCHES "${pattern}")
        message(FATAL_ERROR "${label} has '${pattern}'\n${text}")
    endif()
endfunction()

if(TEST_ARCH STREQUAL "aarch64")
    # AArch64 keeps its ABI's convention but knows what each callee that no
    # other definition may replace changes: forward keeps r across leaf, and
    # around keeps value across hashed, in a register that the callee leaves
    # alone, without saving x19. capped compares with the 9 that every call
    # passes, which capped_sum then does not pass. split and bump return their
    # cells in registers, so neither stores them, and halves and sorted_halves
    # keep no cells in their frames.
    execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls -target aarch64-none-elf "${SOURCE}"
                            -o "${OUTPUT}/aarch64.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "aarch64 failed to compile\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}/aarch64.s" assembly)
    function(aarch64_body name)
        string(REGEX MATCH "\n(__cross_static_[0-9]+_${name}):\n" label "${assembly}")
        set(symbol "${CMAKE_MATCH_1}")
        string(FIND "${assembly}" "\n${symbol}:\n" start)
        string(FIND "${assembly}" "\n.size ${symbol}," end)
        if(NOT label OR start EQUAL -1 OR end EQUAL -1)
            message(FATAL_ERROR "no function ${name} in\n${assembly}")
        endif()
        math(EXPR length "${end} - ${start}")
        string(SUBSTRING "${assembly}" ${start} ${length} text)
        set(text "${text}" PARENT_SCOPE)
    endfunction()
    foreach(name forward around)
        aarch64_body(${name})
        expect("aarch64 ${name}" "[xw]19" FALSE)
    endforeach()
    aarch64_body(capped)
    expect("aarch64 capped" "\tcmp w[0-9]+, #9\n" TRUE)
    aarch64_body(capped_sum)
    expect("aarch64 capped_sum" ", #0x9\n" FALSE)
    foreach(name split bump halves sorted_halves)
        aarch64_body(${name})
        expect("aarch64 ${name}" "\t(str|ldr) w|\tsub sp" FALSE)
    endforeach()
    return()
endif()

foreach(level O2 O3)
    compile(planned-${level} -${level})
    body(across)
    expect("${level} across" "\t(sd|sw)\t[$]s[0-7]," FALSE)
    expect("${level} across" "\tmove\t[$]s[0-7],[$]a[0-3]\n" FALSE)
    expect("${level} across" "\tsll\t([$][a-z0-9]+),[$][a-z0-9]+,0\n" FALSE)
    expect("${level} across" "\t[a-z]+\t[$][a-z0-9]+,[$]s[0-7]" TRUE)
    body(forward)
    expect("${level} forward" "\t(move|sll)\t" FALSE)
    body(halves)
    expect("${level} halves" "\t(addiu|lw)\t[$][atv][0-9],[$]?[0-9]*[(]?[$]sp" FALSE)
    body(split)
    expect("${level} split" "\t(sw|sll)\t" FALSE)
    body(around)
    expect("${level} around" "[$]s[0-7]" FALSE)
    body(capped)
    expect("${level} capped" "\tsltiu\t[$][a-z0-9]+,[$][a-z0-9]+,10\n" TRUE)
    body(capped_sum)
    expect("${level} capped_sum" "\tli\t[$][a-z0-9]+,9\n" FALSE)
    body(sorted_halves)
    expect("${level} sorted_halves" "\tmove\t" FALSE)
    body(doubled)
    expect("${level} doubled" "\tmove\t[$][a-z0-9]+,[$]at\n" FALSE)
    expect("${level} doubled" "\t(sd|sw)\t[$]fp," FALSE)
    expect("${level} doubled" "\taddiu\t[$]a1,[$]sp,[0-9]+\n" TRUE)
endforeach()

compile(registered -O2 -fno-ipa-ra)
body(across)
expect("-fno-ipa-ra across" "\tsd\t[$]s0," TRUE)
expect("-fno-ipa-ra across" "\t(move|sll)\t[$]s[0-7],[$]a[0-2](,0)?\n" TRUE)

# With call frame information, across marks the s-registers it changes
# undefined, since it does not save them.
compile(debug -O2 -g)
body(across)
expect("-g across" "\n[.]cfi_undefined (1[6-9]|2[0-3])\n" TRUE)
