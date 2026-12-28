# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The assembly of vector_forms.x: vectorized loops with their horizontal
# reductions (addp, addv, faddp under -ffast-math), counts that subtract
# masks, unsigned bounds compared as such (cmhi) rather than through the
# sign bias that MIR applies, searches that test any lane (umaxp) in their
# branch, selects (bsl, bit, bif), shifts by lanes, and straight-line
# floating expressions; scalar loops under -fno-tree-loop-vectorize and
# -fno-tree-slp-vectorize, and without the simd extension; fmla under
# -ffp-contract=fast; and the lanes,
# constants, conversions, comparisons with zero, and underaligned accesses
# (ld1 under -mstrict-align) of source vectors. Each output assembles to
# identical objects with the Cross as and llvm-mc.

cmake_minimum_required(VERSION 3.20)

foreach(required CC AS SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile name)
    execute_process(COMMAND "${CC}" -target aarch64-none-elf ${ARGN} -S "${SOURCE}"
                            -o "${OUTPUT}/${name}.s"
                    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: cc ${ARGN} failed\n${out}${err}")
    endif()
    file(READ "${OUTPUT}/${name}.s" text)
    set(${name} "${text}" PARENT_SCOPE)
endfunction()

# The text of `function` from its label to its .size directive.
function(body text function out)
    string(FIND "${text}" "\n${function}:\n" begin)
    if(begin EQUAL -1)
        message(FATAL_ERROR "no function ${function}")
    endif()
    string(SUBSTRING "${text}" ${begin} -1 rest)
    string(FIND "${rest}" ".size ${function}," end)
    string(SUBSTRING "${rest}" 0 ${end} result)
    set(${out} "${result}" PARENT_SCOPE)
endfunction()

function(expect name function pattern)
    body("${${name}}" ${function} text)
    if(NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${name}: ${function} lacks /${pattern}/\n${text}")
    endif()
endfunction()

function(reject name function pattern)
    body("${${name}}" ${function} text)
    if(text MATCHES "${pattern}")
        message(FATAL_ERROR "${name}: ${function} has /${pattern}/\n${text}")
    endif()
endfunction()

set(r "[0-9]+")
compile(O3 -O3)
# Exercise two-way writeback and its single-pass tail as well as the
# wider O3 group below.
compile(O2 -O2 -funroll-factor=2)
compile(single -O2 -fvector-interleave=1 -funroll-factor=2)
compile(nopeel -O2 -fvector-interleave=1 -funroll-factor=2 -fno-peel-loops)
compile(O0 -O0)
compile(scalar -O3 -fno-tree-loop-vectorize -fno-tree-early-exit-vectorize)
compile(noslp -O3 -fno-tree-slp-vectorize)
compile(contract -O2 -ffp-contract=fast)
compile(fast -O3 -ffast-math)
compile(strict -O2 -mstrict-align)
compile(nosimd -O3 -mno-simd -DSCALAR_ONLY)

# Reductions: four interleaved 2d sums and addp; a sum of 4s lanes in addv.
expect(O3 vf_sum64 "\tadd v${r}\\.2d, v${r}\\.2d, v${r}\\.2d\n")
expect(O3 vf_sum64 "\taddp d${r}, v${r}\\.2d\n\tumov x${r}, v${r}\\.d\\[0\\]\n")
expect(O3 vf_sum32 "\taddv s${r}, v${r}\\.4s\n")
expect(O2 vf_sum32 "\taddv s${r}, v${r}\\.4s\n")
reject(scalar vf_sum32 "v${r}\\.4s")
reject(nosimd vf_sum32 "v${r}\\.")
# A count subtracts the all-ones lanes of its mask.
expect(O3 vf_count "\tcmeq v${r}\\.4s, v${r}\\.4s, v${r}\\.4s\n\tsub v${r}\\.4s, v${r}\\.4s, v${r}\\.4s\n")
# Unsigned bounds: cmhi, without the exclusive or of the sign bias.
expect(O3 vf_clamp "\tcmhi v${r}\\.2d, v${r}\\.2d, v${r}\\.2d\n")
expect(O3 vf_clamp "\t(bsl|bit|bif) v${r}\\.16b, v${r}\\.16b, v${r}\\.16b\n")
reject(O3 vf_clamp "\teor v")
# The low set bit in the packed comparison mask gives the first
# matching lane. The loop cannot search past the backing object.
expect(O3 vf_find "\tcmeq v${r}\\.4s, v${r}\\.4s, v${r}\\.4s\n")
expect(O3 vf_find "\tshrn v${r}\\.8b, v${r}\\.8h, #4\n")
expect(O3 vf_find "\tfmov x${r}, d${r}\n")
expect(O3 vf_find "\trbit x${r}, x${r}\n")
expect(O3 vf_find "\tclz x${r}, x${r}\n")
expect(O3 vf_find "\tcmp x${r}, #256\n")
reject(scalar vf_find "shrn")
expect(O3 vf_find_pointer "\tshrn v${r}\\.8b, v${r}\\.8h, #4\n")
reject(scalar vf_find_pointer "shrn")
reject(nosimd vf_find_pointer "v${r}\\.")
reject(nosimd vf_find "v${r}\\.")
# A shift right by lanes shifts left by their negation.
expect(O3 vf_shift "\tneg v${r}\\.4s, v${r}\\.4s\n\tushl v${r}\\.4s, v${r}\\.4s, v${r}\\.4s\n")
# Reassociated floating sums end in faddp.
expect(fast vf_dot "\tfaddp d${r}, v${r}\\.2d\n")
reject(O3 vf_dot "faddp")
# Straight-line expressions in one vector.
expect(O3 vf_slp "\tfmul v${r}\\.4s, v${r}\\.4s, v${r}\\.4s\n")
expect(O3 vf_slp "\tfdiv v${r}\\.4s, v${r}\\.4s, v${r}\\.4s\n")
reject(noslp vf_slp "v${r}\\.4s")
reject(nosimd vf_slp "v${r}\\.")
# Contraction.
expect(contract vf_fma "\tfmla v${r}\\.4s, v${r}\\.4s, v${r}\\.4s\n")
expect(O2 vf_fma "\tfmul v${r}\\.4s, v0\\.4s, v1\\.4s\n\tfadd v0\\.4s, v${r}\\.4s, v2\\.4s\n")
reject(O0 vf_fma "fmla")
# Products that accumulate (-fmachine-combine).
expect(O2 vf_accumulate "\tmla v${r}\\.4s, v1\\.4s, v2\\.4s\n")
expect(O2 vf_deduct "\tmls v${r}\\.4s, v1\\.4s, v2\\.4s\n")
reject(O0 vf_accumulate "mla")
# Logic, comparisons with zero, shifts by constants.
expect(O2 vf_add_blocks "\tldp q${r}, q${r}, \\[x${r}\\], #32\n")
expect(O2 vf_add_blocks "\tstp q${r}, q${r}, \\[x${r}\\], #32\n")
# The entry and latch both test their count directly. Entry polarity
# depends on whether the loop or the empty-input return is adjacent.
body("${O2}" vf_add_blocks add_blocks)
string(REGEX MATCHALL "\tcbn?z x${r}," counter_tests "${add_blocks}")
list(LENGTH counter_tests counter_test_count)
if(NOT counter_test_count EQUAL 2)
    message(FATAL_ERROR "vf_add_blocks must test its count directly at entry and latch\n${add_blocks}")
endif()
reject(O2 vf_add_blocks "\tcmp |\tadd x")
expect(O3 vf_add_blocks "\tldp q${r}, q${r}, \\[x${r}\\], #64\n")
expect(O3 vf_add_blocks "\tldp q${r}, q${r}, \\[x${r}, #-32\\]\n")
expect(O3 vf_add_blocks "\tstp q${r}, q${r}, \\[x${r}\\], #64\n")
expect(O3 vf_add_blocks "\ttbz x${r}, #0,")
expect(single vf_dot "\ttbz x${r}, #0,")
# Disabling peeling keeps the scalar tail's loop test.
set(tail_latch "\tcmp x${r}, x${r}\n\tb\\.cc ")
expect(nopeel vf_dot "${tail_latch}")
reject(single vf_dot "${tail_latch}")
reject(single vf_dot "\tfmul v")
# Two packed products feed the strict scalar accumulation in lane order.
expect(O2 vf_dot "\tldp q${r}, q${r}")
expect(O2 vf_dot "\tfmul v${r}\\.2d")
expect(O2 vf_dot "\tfadd d${r}, d${r}, d${r}")
reject(O2 vf_dot "faddp")
reject(O2 vf_add_blocks "\tmov x${r}, x${r}")
string(REGEX MATCHALL "\tfadd v" adds "${add_blocks}")
list(LENGTH adds count)
if(NOT count EQUAL 2)
    message(FATAL_ERROR "expected two native vector additions in vf_add_blocks, found ${count}")
endif()
expect(O2 vf_divide_one "\tfdiv d0, d0, d1\n\tret")
expect(O2 vf_product_one "\tmul w0, w0, w1\n\tret")
expect(O2 vf_select "\tbsl v0\\.16b, v1\\.16b, v2\\.16b\n\tret")
expect(O2 vf_bit_select "\tbit v0\\.16b, v1\\.16b, v2\\.16b\n\tret")
expect(O2 vf_inverted_mask "\tbif v0\\.16b, v1\\.16b, v2\\.16b\n\tret")
expect(O2 vf_insert_false "\tbif v0\\.16b, v1\\.16b, v2\\.16b\n\tret")
expect(O2 vf_negative "\tcmlt v0\\.4s, v0\\.4s, #0\n")
expect(O2 vf_zero "\tcmeq v0\\.4s, v0\\.4s, #0\n")
expect(O2 vf_bits "\tcmtst v0\\.4s, v0\\.4s, v1\\.4s\n")
expect(O2 vf_nonzero "\tcmtst v0\\.4s, v0\\.4s, v0\\.4s\n")
expect(O2 vf_shifts "\tshl v${r}\\.4s, v0\\.4s, #3\n")
expect(O2 vf_shifts "\tushr v${r}\\.4s, v0\\.4s, #7\n")
# Constants and lanes.
expect(O2 vf_splat "\tdup v0\\.4s, w0\n")
expect(O2 vf_small "\tmovi v0\\.4s, #0x4d\n")
expect(O2 vf_half "\tfmov v0\\.4s, #0\\.5\n")
expect(O2 vf_lane "\tumov w0, v0\\.s\\[3\\]\n")
expect(O2 vf_insert "\tins v0\\.s\\[1\\], w0\n")
expect(O2 vf_total "\taddv s${r}, v0\\.4s\n")
# Conversions.
expect(O2 vf_widen "\tuxtl v0\\.2d, v0\\.2s\n")
expect(O2 vf_narrow "\txtn v0\\.2s, v0\\.2d\n")
expect(O2 vf_float "\tscvtf v0\\.4s, v0\\.4s\n")
expect(O2 vf_double "\tfcvtl v0\\.2d, v0\\.2s\n")
# A vector below its alignment: one access of its bytes under
# -mstrict-align.
expect(O2 vf_loose "\tldr q0, \\[x0\\]\n")
expect(strict vf_loose "\tld1 {v0\\.16b}, \\[x0\\]\n")
# Products by a splat or a lane, stores and loads of one lane, and of
# every lane, and of a constant vector.
expect(O2 vf_scale "\tfmul v0\\.4s, v0\\.4s, v1\\.s\\[0\\]\n")
reject(O2 vf_scale "dup ")
reject(O0 vf_scale "fmul v${r}\\.4s, v${r}\\.4s, v${r}\\.s\\[")
expect(O2 vf_scale_lane "\tfmul v0\\.4s, v0\\.4s, v1\\.s\\[1\\]\n")
expect(contract vf_scale_fma "\tfmla v0\\.2d, v1\\.2d, v2\\.d\\[0\\]\n")
expect(O2 vf_store_lane "\tst1 {v0\\.s}\\[2\\], \\[x0\\]\n")
reject(O2 vf_store_lane "dup |umov ")
expect(O2 vf_store_lanes "\tstr d0, \\[x0\\]\n")
reject(O2 vf_store_lanes "fmov ")
expect(strict vf_store_lanes "\tstp s0, s${r}, \\[x0\\]\n")
expect(O2 vf_replicate "\tld1r {v0\\.4s}, \\[x0\\]\n")
expect(O2 vf_xor_lanes "\tdup d${r}, v0\\.d\\[1\\]\n\teor v${r}\\.8b, v0\\.8b, v${r}\\.8b\n\tfmov x${r}, d${r}\n\teor x${r}, x${r}, x${r}, lsr #32\n")
reject(O2 vf_xor_lanes "umov ")
expect(O2 vf_min_lanes "\tuminv s${r}, v0\\.4s\n\tumov w0, v${r}\\.s\\[0\\]\n")
expect(O2 vf_max_halves "\tsmaxv h${r}, v0\\.8h\n\tumov w${r}, v${r}\\.h\\[0\\]\n\tsxth w0, w${r}\n")
expect(O2 vf_min_pair "\tsminp v${r}\\.2s, v0\\.2s, v0\\.2s\n")
reject(O2 vf_min_lanes "csel ")
expect(O2 vf_constants "\tadrp x${r}, \\.Lcross\\.a64\\.[_a-z0-9.]+\\.literal\\.0\n\tldr q0, \\[x${r}, :lo12:")
reject(O2 vf_constants "ins |dup ")

find_program(PYTHON NAMES python3 python)
find_program(LLVM_MC NAMES llvm-mc)
foreach(name O3 O2 nopeel O0 scalar noslp contract fast strict nosimd)
    execute_process(COMMAND "${AS}" -target aarch64-none-elf "${OUTPUT}/${name}.s"
                            -o "${OUTPUT}/${name}.o"
                    RESULT_VARIABLE status ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "as rejected the ${name} assembly\n${err}")
    endif()
    if(PYTHON AND LLVM_MC)
        execute_process(COMMAND "${LLVM_MC}" --triple=aarch64 --filetype=obj "${OUTPUT}/${name}.s"
                                -o "${OUTPUT}/${name}.mc.o"
                        RESULT_VARIABLE status ERROR_VARIABLE err)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "llvm-mc rejected the ${name} assembly\n${err}")
        endif()
        execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/../assembler/compare.py"
                                "${OUTPUT}/${name}.o" "${OUTPUT}/${name}.mc.o"
                        RESULT_VARIABLE status OUTPUT_VARIABLE differences)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "the ${name} object differs from llvm-mc's:\n${differences}")
        endif()
    endif()
endforeach()
