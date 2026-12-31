# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()

# Keep trip counts unknown for the generic interleaving checks below.
execute_process(
    COMMAND "${CC}" -S -O2 -funwind-tables -march=x86-64-v3 -fno-ipa-vrp -fno-ipa-ra
            "${SOURCE}" -o "${OUTPUT}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR
        "optimized vector-loop compilation failed (${result})\n"
        "${stdout}\n${stderr}")
endif()

file(READ "${OUTPUT}" assembly)
function(extract_function source_assembly symbol variable)
    string(FIND "${source_assembly}" "${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "could not find assembly body for ${symbol}")
    endif()
    string(SUBSTRING "${source_assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    if(length EQUAL -1)
        string(FIND "${tail}" ".seh_endproc" length)
    endif()
    if(length EQUAL -1)
        message(FATAL_ERROR "could not find assembly end for ${symbol}")
    endif()
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${variable} "${body}" PARENT_SCOPE)
endfunction()
foreach(opcode vpaddq vmulpd vdivpd vzeroupper)
    string(FIND "${assembly}" "	${opcode}" opcode_position)
    if(opcode_position EQUAL -1)
        message(FATAL_ERROR
            "optimized vector-loop assembly does not contain ${opcode}")
    endif()
endforeach()

# Keep a clear at the join reached from the wide update. No wide
# operation can reach the third call or the return without crossing it.
extract_function("${assembly}" scalar_boundaries boundaries)
string(REGEX MATCHALL "vzeroupper|\tcall" transfers "${boundaries}")
if(NOT boundaries MATCHES "vpaddq" OR
   NOT "${transfers}" STREQUAL "vzeroupper;\tcall;vzeroupper;\tcall;\tcall")
    message(FATAL_ERROR "unexpected upper vector clears at scalar calls\n${boundaries}")
endif()

# Each reduction folds the four main loads and the one-vector remainder
# into packed adds at the O2 preset ceiling.
string(REGEX MATCH "[a-zA-Z0-9_]+_optimized_reduction:" local_reduction "${assembly}")
string(REPLACE ":" "" local_reduction "${local_reduction}")
foreach(symbol IN ITEMS "${local_reduction}" nested_reduction)
    extract_function("${assembly}" "${symbol}" body)
    string(REGEX MATCHALL
        "vpaddq[\t ]+([0-9]+)?\\([^\n]+\\),[\t ]+%ymm[0-9]+,[\t ]+%ymm[0-9]+"
        memory_adds "${body}")
    list(LENGTH memory_adds memory_add_count)
    if(NOT memory_add_count EQUAL 5)
        message(FATAL_ERROR "${symbol} lost its interleaved memory-source adds\n${body}")
    endif()
    foreach(displacement IN ITEMS 32 64 96)
        if(NOT body MATCHES "vpaddq[\t ]+${displacement}\\(")
            message(FATAL_ERROR "${symbol} lost its ${displacement}-byte interleave displacement")
        endif()
    endforeach()
endforeach()

# The nested loop rounds the limits of its main loop and of the packed tail
# only once.
extract_function("${assembly}" nested_reduction nested_body)
foreach(mask IN ITEMS -16 -4)
    string(REGEX MATCHALL "and[ql][\t ]+[$]${mask}," mask_operations "${nested_body}")
    list(LENGTH mask_operations mask_count)
    if(NOT mask_count EQUAL 1)
        message(FATAL_ERROR "nested reduction lost its shared ${mask} mask\n${nested_body}")
    endif()
endforeach()

extract_function("${assembly}" constant_product_reduction o2_product)
if(NOT o2_product MATCHES "andq[\t ]+[$]-16,")
    message(FATAL_ERROR "long packed multiply lost its four-stream limit\n${o2_product}")
endif()

# Index-derived affine terms are carried as packed recurrences. Re-expanding
# index*constant with AVX2's qword-multiply sequence in every unrolled group is
# both slower and much larger. The byte-swap idiom should independently select
# one packed shuffle per interleaved load group.
extract_function("${assembly}" affine_xor_reduction o2_affine_xor)
if(o2_affine_xor MATCHES "vpmuludq")
    message(FATAL_ERROR
        "affine vector induction retained an AVX2 qword multiply\n"
        "${o2_affine_xor}")
endif()
# Both speed levels hoist the shuffle mask for the interleaved loads.
function(check_shuffle_mask source level expected_swaps)
    extract_function("${source}" byte_swap_reduction body)
    string(REGEX MATCH
        "vmovdqu[\t ]+[.]Lcross[.]machine[.][0-9_]+[.]swap16\\(%rip\\),[\t ]+%ymm([0-9]+)"
        mask_load "${body}")
    if(NOT mask_load)
        message(FATAL_ERROR
            "${level} byte-swap loop did not allocate one invariant shuffle mask\n"
            "${body}")
    endif()
    set(mask_register "${CMAKE_MATCH_1}")
    string(REGEX MATCHALL
        "vpshufb[\t ]+%ymm${mask_register},[\t ]+%ymm"
        register_byte_swaps "${body}")
    list(LENGTH register_byte_swaps register_byte_swap_count)
    if(NOT register_byte_swap_count EQUAL expected_swaps OR
       body MATCHES
           "vpshufb[\t ]+[.]Lcross[.]machine[.][0-9_]+[.]swap16")
        message(FATAL_ERROR
            "${level} byte-swap loop did not reuse its allocated shuffle mask\n"
            "${body}")
    endif()
endfunction()
check_shuffle_mask("${assembly}" O2 5)

# O3 also caches the upper half of the constant qword multiplier.
execute_process(
    COMMAND "${CC}" -S -O3 -funwind-tables -march=x86-64-v3
            "${SOURCE}" -o "${OUTPUT}.o3.s"
    RESULT_VARIABLE o3_status
    OUTPUT_VARIABLE o3_stdout
    ERROR_VARIABLE o3_stderr
)
if(NOT o3_status EQUAL 0)
    message(FATAL_ERROR
        "O3 vector-loop compilation failed (${o3_status})\n"
        "${o3_stdout}\n${o3_stderr}")
endif()
file(READ "${OUTPUT}.o3.s" o3_assembly)
check_shuffle_mask("${o3_assembly}" O3 5)
extract_function("${o3_assembly}" constant_product_reduction
                 o3_constant_product)
string(REGEX MATCHALL "vpbroadcastq" qword_constant_splats
       "${o3_constant_product}")
string(REGEX MATCHALL "vpsrlq[\t ]+[$]32" qword_high_shifts
       "${o3_constant_product}")
list(LENGTH qword_constant_splats qword_constant_splat_count)
list(LENGTH qword_high_shifts qword_high_shift_count)
if(NOT qword_constant_splat_count EQUAL 2 OR
   NOT qword_high_shift_count EQUAL 5)
    message(FATAL_ERROR
        "O3 AVX2 qword multiply did not cache its invariant high half\n"
        "${o3_constant_product}")
endif()

# Horizontal reduction must stay packed after the vector accumulators
# are combined. Extracting every lane into a GPR is substantially larger and
# slower, while strict floating reduction still needs one ordered add per lane.
foreach(opcode vextracti128 vpshufd)
    string(FIND "${assembly}" "\t${opcode}" opcode_position)
    if(opcode_position EQUAL -1)
        message(FATAL_ERROR
            "optimized integer reduction does not contain ${opcode}")
    endif()
endforeach()
string(FIND "${assembly}" "\tpaddq" legacy_packed_add)
if(NOT legacy_packed_add EQUAL -1)
    message(FATAL_ERROR
        "optimized AVX reduction contains a legacy SSE paddq transition\n"
        "${assembly}")
endif()
string(FIND "${assembly}" "\tpxor" legacy_packed_xor)
if(NOT legacy_packed_xor EQUAL -1)
    message(FATAL_ERROR
        "optimized AVX reduction contains a legacy SSE pxor transition\n"
        "${assembly}")
endif()
string(FIND "${assembly}" "\tvmovq" vex_scalar_extract)
if(vex_scalar_extract EQUAL -1)
    message(FATAL_ERROR
        "optimized AVX reduction does not use a VEX scalar extract\n"
        "${assembly}")
endif()
string(REGEX MATCHALL "vextractf128" floating_high_extracts "${assembly}")
string(REGEX MATCHALL "vunpckhpd" floating_odd_lanes "${assembly}")
list(LENGTH floating_high_extracts floating_high_extract_count)
list(LENGTH floating_odd_lanes floating_odd_lane_count)
# Each packed term uses two divides. Only the 256-bit terms need a
# high-half extract. The 128-bit cleanup still needs its odd lane.
string(REGEX MATCHALL "vdivpd[^\n]*%ymm" wide_divides "${assembly}")
string(REGEX MATCHALL "vdivpd[^\n]*%xmm" narrow_divides "${assembly}")
list(LENGTH wide_divides wide_count)
list(LENGTH narrow_divides narrow_count)
math(EXPR wide_terms "${wide_count} / 2")
math(EXPR floating_halves "2 * ${wide_terms} + ${narrow_count} / 2")
if(wide_terms EQUAL 0 OR NOT floating_high_extract_count EQUAL wide_terms OR
   NOT floating_odd_lane_count EQUAL floating_halves)
    message(FATAL_ERROR
        "strict floating reduction should extract each high half exactly once\n"
        "${assembly}")
endif()
if(assembly MATCHES "vpermilpd[	 ]+\\$0,")
    message(FATAL_ERROR
        "strict floating reduction retained an identity lane permutation")
endif()

# AVX1 has VEX-encoded 128-bit packed integer operations even though its
# 256-bit integer forms require AVX2. Keep the reduction tail VEX-only while
# permitting the 128-bit loop body to use SSE2, and prove the emitted feature
# combination is accepted by the target assembler.
execute_process(
    COMMAND "${CC}" -S -O2 -funwind-tables -mavx -mno-avx2
            -mprefer-vector-width=128 "${SOURCE}"
            -o "${OUTPUT}.avx-only.s"
    RESULT_VARIABLE avx_only_status
    OUTPUT_VARIABLE avx_only_stdout
    ERROR_VARIABLE avx_only_stderr
)
if(NOT avx_only_status EQUAL 0)
    message(FATAL_ERROR
        "AVX-only vector-loop compilation failed (${avx_only_status})\n"
        "${avx_only_stdout}\n${avx_only_stderr}")
endif()
file(READ "${OUTPUT}.avx-only.s" avx_only_assembly)
foreach(opcode vpshufd vpaddq vmovq)
    string(FIND "${avx_only_assembly}" "\t${opcode}" opcode_position)
    if(opcode_position EQUAL -1)
        message(FATAL_ERROR
            "AVX-only integer reduction tail does not contain ${opcode}\n"
            "${avx_only_assembly}")
    endif()
endforeach()
if(avx_only_assembly MATCHES "vpaddq[\t ]+[^\n]*%ymm")
    message(FATAL_ERROR
        "AVX-only vector loop selected an AVX2 YMM integer add\n"
        "${avx_only_assembly}")
endif()
execute_process(
    COMMAND "${CC}" -c -O2 -funwind-tables -mavx -mno-avx2
            -mprefer-vector-width=128 "${SOURCE}"
            -o "${OUTPUT}.avx-only.o"
    RESULT_VARIABLE avx_only_object_status
    OUTPUT_VARIABLE avx_only_object_stdout
    ERROR_VARIABLE avx_only_object_stderr
)
if(NOT avx_only_object_status EQUAL 0)
    message(FATAL_ERROR
        "AVX-only vector-loop object emission failed "
        "(${avx_only_object_status})\n"
        "${avx_only_object_stdout}\n${avx_only_object_stderr}")
endif()

# The immediate-shift path also needs a legacy SSE encoding without AVX.
execute_process(
    COMMAND "${CC}" -S -O2 -mno-avx -mprefer-vector-width=128 "${SOURCE}"
            -o "${OUTPUT}.sse.s"
    RESULT_VARIABLE sse_status ERROR_VARIABLE sse_errors)
if(NOT sse_status EQUAL 0)
    message(FATAL_ERROR "SSE-only vector-loop compilation failed\n${sse_errors}")
endif()
file(READ "${OUTPUT}.sse.s" sse_assembly)
if(sse_assembly MATCHES "(^|\n)[\t ]+v[a-z0-9]+[\t ]")
    message(FATAL_ERROR "SSE-only vector loop contains a VEX instruction")
endif()
execute_process(
    COMMAND "${CC}" -c -O2 -mno-avx -mprefer-vector-width=128 "${SOURCE}"
            -o "${OUTPUT}.sse.o"
    RESULT_VARIABLE sse_status ERROR_VARIABLE sse_errors)
if(NOT sse_status EQUAL 0)
    message(FATAL_ERROR "SSE-only vector-loop assembly failed\n${sse_errors}")
endif()
