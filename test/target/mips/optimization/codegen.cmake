# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile_variant name)
    execute_process(
        COMMAND "${CC}" -S -O2 -funwind-tables -mprofile=vr4300-o32 -fno-unroll-loops
                ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "${name} MIPS optimization compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(compile_size_variant name)
    execute_process(
        COMMAND "${CC}" -S -Oz -funwind-tables -mprofile=vr4300-o32 -fno-unroll-loops
                -fno-merge-function-tails ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "${name} MIPS size compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(compile_reassociation_variant name balance)
    execute_process(
        COMMAND "${CC}" -S -O3 -funwind-tables -mprofile=vr4300-o32
                "-mrisc-cisc-balance=${balance}" ${ARGN} "${SOURCE}"
                -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "${name} MIPS reassociation compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(compile_unroll_variant name balance)
    execute_process(
        COMMAND "${CC}" -S -O3 -funwind-tables -mprofile=vr4300-o32 -funroll-loops
                -funroll-factor=4 "-mrisc-cisc-balance=${balance}"
                ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "${name} MIPS unroll compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body output symbol result)
    file(READ "${output}" assembly)
    string(FIND "${assembly}" "${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${output} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    if(length EQUAL -1)
        message(FATAL_ERROR "${output} does not terminate ${symbol}")
    endif()
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

compile_variant(enabled)
compile_variant(no_iv -fno-ivopts)
compile_variant(no_tail -fno-optimize-sibling-calls)
compile_variant(no_fusion -fno-compare-branch-fusion)
compile_variant(no_rotation -fno-tree-loop-rotate)
compile_variant(grouped_select -fif-conversion-limit=12)
compile_variant(grouped_select_no_fusion -fif-conversion-limit=12
                -fno-compare-select-fusion)
compile_variant(no_delay -fno-delayed-branch)
compile_variant(no_schedule -fno-schedule-insns)
compile_variant(no_schedule_rename -fno-schedule-insns -fno-rename-registers)
compile_variant(no_machine_combine -fno-machine-combine)
compile_variant(no_machine_dce -fno-machine-dce)
compile_variant(no_address_combine -fno-combine-addresses)
compile_variant(no_slsr -fno-tree-slsr)
compile_variant(no_ccp -fno-tree-ccp)
compile_variant(no_licm -fno-move-loop-invariants)
compile_variant(no_ipa_ra -fno-ipa-ra)
compile_variant(cisc -mrisc-cisc-balance=100)
compile_variant(fix4300 -mfix4300)
compile_variant(fix4300_no_schedule -mfix4300 -fno-schedule-insns -fno-schedule-insns2)
compile_variant(r4000 -march=r4000 -mtune=r4000)
compile_variant(r4000_no_schedule -march=r4000 -mtune=r4000 -fno-schedule-insns)
compile_variant(r3000 -march=r3000 -mtune=r3000)
compile_variant(r3000_saves -march=r3000 -mtune=r3000 -fno-ipa-ra)
compile_variant(r3000_no_delay -march=r3000 -mtune=r3000 -fno-delayed-branch)
compile_variant(no_cprop -fno-cprop-registers)
compile_variant(no_bit_ccp -fno-tree-bit-ccp)
compile_variant(no_if_conversion -fno-if-conversion)
compile_variant(no_reassoc -fno-tree-reassoc)
compile_variant(console -mprofile=n64 -ffp-exception-behavior=strict)
compile_variant(no_ivopts -fno-ivopts)
compile_variant(no_memory_if_conversion -fif-conversion-memory-limit=0)
compile_variant(force_memory_if_conversion -fif-conversion-memory-limit=12)
compile_variant(force_ordinary_if_conversion -fif-conversion-limit=12)
compile_variant(no_reorder -fno-reorder-blocks)
compile_variant(no_extent_bounds -fno-loop-bounds-from-extents)
compile_size_variant(size)
compile_size_variant(size_no_machine_combine -fno-machine-combine)
compile_size_variant(size_no_address_combine -fno-combine-addresses)
compile_size_variant(size_no_delay -fno-delayed-branch)
compile_size_variant(size_r3000 -march=r3000 -mtune=r3000)
compile_size_variant(size_no_licm -fno-move-loop-invariants)
compile_reassociation_variant(reassoc_risc 0)
compile_reassociation_variant(reassoc_risc_off 0 -fno-tree-reassoc)
compile_reassociation_variant(reassoc_cisc 100 -fno-unroll-loops)
compile_reassociation_variant(reassoc_cisc_off 100 -fno-unroll-loops
                              -fno-tree-reassoc)
compile_unroll_variant(unroll_risc 0)
compile_unroll_variant(unroll_cisc 100)
compile_unroll_variant(unroll_risc_no_delay 0 -fno-delayed-branch)
compile_unroll_variant(unroll_risc_no_iv 0 -fno-ivopts)
compile_unroll_variant(unroll_risc_no_reorder 0 -fno-reorder-blocks
                       -fno-tree-loop-rotate -foptimize-for=size)
compile_unroll_variant(unroll_risc_no_reorder_no_delay 0
                       -fno-reorder-blocks -fno-delayed-branch
                       -fno-tree-loop-rotate -foptimize-for=size)
# Record loops at the preset's own unrolling.
foreach(record_variant "record" "record_no_iv;-fno-ivopts"
                       "record_no_iv_slsr;-fno-ivopts;-fno-tree-slsr"
                       "record_no_address_combine;-fno-combine-addresses")
    list(POP_FRONT record_variant record_name)
    set(record_flags ${record_variant})
    execute_process(
        COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 ${record_flags} "${SOURCE}"
                -o "${OUTPUT}.${record_name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "${record_name} MIPS record compilation failed\n${stdout}\n${stderr}")
    endif()
endforeach()
execute_process(
    COMMAND "${CC}" -S -O2 -funwind-tables -target mipsel-unknown-elf -mabi=o32
            -march=vr4300 -fno-unroll-loops "${SOURCE}"
            -o "${OUTPUT}.little.s"
    RESULT_VARIABLE little_status
    OUTPUT_VARIABLE little_stdout
    ERROR_VARIABLE little_stderr)
if(NOT little_status EQUAL 0)
    message(FATAL_ERROR
        "little-endian MIPS optimization compilation failed\n"
        "${little_stdout}\n${little_stderr}")
endif()

function_body("${OUTPUT}.enabled.s" mips_affine_sum affine)
foreach(pattern
        "[	 ]ld[	 ][^\n]*,0\\(\\$[a-z0-9]+\\)"
        "[	 ]ld[	 ][^\n]*,8\\(\\$[a-z0-9]+\\)"
        "[	 ]addiu[	 ]+\\$[a-z0-9]+,\\$[a-z0-9]+,16")
    if(NOT affine MATCHES "${pattern}")
        message(FATAL_ERROR
            "affine pointer induction is missing '${pattern}'\n${affine}")
    endif()
endforeach()
function_body("${OUTPUT}.no_iv.s" mips_affine_sum scalar_affine)
if(NOT scalar_affine MATCHES "[	 ]sll[	 ][^\n]*,3")
    message(FATAL_ERROR
        "-fno-ivopts did not preserve scaled indexed addressing\n${scalar_affine}")
endif()

function_body("${OUTPUT}.enabled.s" mips_tail_wrapper tail)
if(NOT tail MATCHES "[	 ]j[	 ]+mips_tail_leaf" OR
   tail MATCHES "[	 ]jal[	 ]+mips_tail_leaf")
    message(FATAL_ERROR "sibling-call lowering is missing\n${tail}")
endif()
function_body("${OUTPUT}.no_tail.s" mips_tail_wrapper ordinary_call)
if(NOT ordinary_call MATCHES "[	 ]jal[	 ]+mips_tail_leaf")
    message(FATAL_ERROR
        "-fno-optimize-sibling-calls did not preserve a call\n${ordinary_call}")
endif()

function_body("${OUTPUT}.enabled.s" mips_passed_on passed_on)
string(FIND "${passed_on}" "jal\tmips_passed_on_leaf" call_position)
string(SUBSTRING "${passed_on}" 0 ${call_position} before_call)
if(call_position EQUAL -1 OR
   before_call MATCHES "[	 ]move[	 ]+\\$a[01]," OR
   NOT before_call MATCHES "[	 ]move[	 ]+\\$(s[0-7]|v[01]|t[0-9]),\\$a0")
    message(FATAL_ERROR
        "a passed-on parameter moved back into its argument register\n${passed_on}")
endif()

# The instruction computing the last argument in its register fills the
# call's delay slot.
function_body("${OUTPUT}.enabled.s" mips_argument_slot argument_slot)
if(NOT argument_slot MATCHES "jal\tmips_passed_on_leaf\n\tsubu\t\\$a1,")
    message(FATAL_ERROR
        "the last argument's computation did not fill the call's delay slot\n${argument_slot}")
endif()

# MFC1 sign-extends a converted word on MIPS III, so nothing extends it again.
file(WRITE "${OUTPUT}.float_word.x"
     "[[abi(\"o32\")]] global i32 mips_float_word(in f32 x) { return (i32)x; }\n")
execute_process(
    COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 "${OUTPUT}.float_word.x"
            -o "${OUTPUT}.float_word.s"
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "float_word compilation failed\n${stderr}")
endif()
function_body("${OUTPUT}.float_word.s" mips_float_word float_word)
if(NOT float_word MATCHES "mfc1\t" OR float_word MATCHES "sll\t\\$[a-z0-9]+,\\$[a-z0-9]+,0\n")
    message(FATAL_ERROR "a converted word was extended again after MFC1\n${float_word}")
endif()

function_body("${OUTPUT}.enabled.s" mips_constant_pairs constant_pairs)
string(REGEX MATCHALL "li\t\\$a1,-1000\n" constant_pair_loads "${constant_pairs}")
list(LENGTH constant_pair_loads constant_pair_count)
if(NOT constant_pair_count EQUAL 2 OR
   constant_pairs MATCHES "li\t\\$s[0-7],-1000\n")
    message(FATAL_ERROR
        "the calls shared a constant argument in a saved register\n${constant_pairs}")
endif()

# A constant argument is materialized in its register at each call rather
# than held in a saved register across the loop.
function_body("${OUTPUT}.enabled.s" mips_constant_argument constant_argument)
if(NOT constant_argument MATCHES "li\t\\$a1,1000\n" OR
   constant_argument MATCHES "li\t\\$s[0-7],1000\n")
    message(FATAL_ERROR
        "a constant argument stayed in a saved register across the loop\n${constant_argument}")
endif()

function_body("${OUTPUT}.enabled.s" mips_shared_epilogue shared_epilogue)
if(shared_epilogue MATCHES
       "[	 ]b[	 ]+\\.Lcross[.]mips[.][0-9_]+[.]return" OR
   NOT shared_epilogue MATCHES
       "\\.Lcross[.]mips[.][0-9_]+[.]return:\n" OR
   NOT shared_epilogue MATCHES "[.]cfi_restore")
    message(FATAL_ERROR
        "a final return should fall through to its CFI epilogue\n"
        "${shared_epilogue}")
endif()
function_body("${OUTPUT}.enabled.s" mips_multiple_epilogues multiple_epilogues)
string(REGEX MATCHALL
       "[	 ]b[	 ]+\\.Lcross[.]mips[.][0-9_]+[.]return"
       epilogue_branches "${multiple_epilogues}")
list(LENGTH epilogue_branches epilogue_branch_count)
if(NOT epilogue_branch_count EQUAL 1)
    message(FATAL_ERROR
        "only non-final returns should branch to the shared epilogue\n"
        "${multiple_epilogues}")
endif()

function_body("${OUTPUT}.enabled.s" mips_equal_branch fused)
if(NOT fused MATCHES
   "[	 ]b(eq|ne)l?[	 ]+\\$[a-z0-9]+,\\$[a-z0-9]+," OR
   fused MATCHES "[	 ]sltiu[	 ]")
    message(FATAL_ERROR "direct comparison branch is missing\n${fused}")
endif()
function_body("${OUTPUT}.no_fusion.s" mips_equal_branch separate_compare)
if(NOT separate_compare MATCHES "[	 ]xor[	 ]" OR
   NOT separate_compare MATCHES "[	 ]sltiu[	 ]")
    message(FATAL_ERROR
        "-fno-compare-branch-fusion did not preserve the comparison value\n${separate_compare}")
endif()

function_body("${OUTPUT}.enabled.s" mips_rotated_outer rotated_outer)
function_body("${OUTPUT}.no_fusion.s" mips_rotated_outer separate_rotated_compare)
function_body("${OUTPUT}.no_rotation.s" mips_rotated_outer unrotated_outer)
if(rotated_outer MATCHES "[\t ]xor[\t ]" OR
   NOT rotated_outer MATCHES
       "[\t ]b(eq|ne)l?[\t ]+\\$[a-z0-9]+,\\$[a-z0-9]+," OR
   NOT separate_rotated_compare MATCHES "[\t ]xor[\t ]" OR
   NOT separate_rotated_compare MATCHES "[\t ]sltu[\t ]" OR
   rotated_outer STREQUAL unrotated_outer)
    message(FATAL_ERROR
        "rotated two-PHI edges did not retain direct comparison branches\n"
        "enabled:\n${rotated_outer}\nno fusion:\n${separate_rotated_compare}\n"
        "no rotation:\n${unrotated_outer}")
endif()

function_body("${OUTPUT}.enabled.s" mips_delay_branch scheduled_delay)
function_body("${OUTPUT}.no_delay.s" mips_delay_branch empty_delay)
if(NOT scheduled_delay MATCHES
   "[	 ]b(eq|ne)[^\n]*\n[	 ]+(addiu|addu|subu)[	 ]")
    message(FATAL_ERROR "a safe branch delay slot was not filled\n${scheduled_delay}")
endif()
if(NOT empty_delay MATCHES "[	 ]b(eq|ne)[^\n]*\n[	 ]+nop")
    message(FATAL_ERROR
        "-fno-delayed-branch did not leave the delay slot empty\n${empty_delay}")
endif()

# A store fills its own arm's jump slot, and an arm of one store runs in
# the branch's branch-likely slot.
function_body("${OUTPUT}.enabled.s"
              mips_successor_delay scheduled_store_arm)
function_body("${OUTPUT}.enabled.s"
              mips_successor_compare forwarded_store_arm)
function_body("${OUTPUT}.no_delay.s"
              mips_successor_compare empty_store_arm)
if(NOT scheduled_store_arm MATCHES
       "[\t ]b[\t ]+\\.Lcross[.]mips[.][0-9_]+[.]bb[.][0-9]+\n[\t ]+sw[\t ]" OR
   NOT forwarded_store_arm MATCHES
       "[\t ]b(eq|ne)z?l[\t ][^\n]*\n[\t ]+sw[\t ]" OR
   empty_store_arm MATCHES "[\t ]b[a-z]*[\t ][^\n]*\n[\t ]+sw[\t ]")
    message(FATAL_ERROR
        "a store did not fill its arm's delay slot or -fno-delayed-branch "
        "was ignored\n"
        "scheduled:\n${scheduled_store_arm}\nforwarded:\n${forwarded_store_arm}\n"
        "disabled:\n${empty_store_arm}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_successor_call_delay scheduled_successor)
function_body("${OUTPUT}.no_delay.s"
              mips_successor_call_delay empty_successor)
if(NOT scheduled_successor MATCHES
       "[\t ]b[\t ]+\\.Lcross[.]mips[.][0-9_]+[.]tmp[.][0-9]+\n[\t ]+xori[\t ]" OR
   NOT scheduled_successor MATCHES
       "[\t ]xori[^\n]*\n\\.Lcross[.]mips[.][0-9_]+[.]tmp[.][0-9]+:\n[\t ]+(jr|b)[\t ][^\n]*\n[\t ]+addiu[\t ]" OR
   NOT empty_successor MATCHES
       "[\t ]b[\t ]+\\.Lcross[.]mips[.][0-9_]+[.]bb[.][0-9]+\n[\t ]+nop")
    message(FATAL_ERROR
        "an unconditional edge did not execute a safe successor operation "
        "in its delay slot or -fno-delayed-branch was ignored\n"
        "scheduled:\n${scheduled_successor}\ndisabled:\n${empty_successor}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_successor_call_compare scheduled_successor_compare)
function_body("${OUTPUT}.no_delay.s"
              mips_successor_call_compare empty_successor_compare)
if(NOT scheduled_successor_compare MATCHES
       "[\t ]b[\t ]+\\.Lcross[.]mips[.][0-9_]+[.]tmp[.][0-9]+\n[\t ]+sltu?[\t ]" OR
   NOT scheduled_successor_compare MATCHES
       "[\t ]sltu?[^\n]*\n\\.Lcross[.]mips[.][0-9_]+[.]tmp[.][0-9]+:\n[\t ]+b(eq|ne)z?l?[\t ]" OR
   NOT empty_successor_compare MATCHES
       "[\t ]b[\t ]+\\.Lcross[.]mips[.][0-9_]+[.]bb[.][0-9]+\n[\t ]+nop")
    message(FATAL_ERROR
        "a fused successor comparison did not fill an unconditional edge "
        "delay slot or -fno-delayed-branch was ignored\n"
        "scheduled:\n${scheduled_successor_compare}\n"
        "disabled:\n${empty_successor_compare}")
endif()

function_body("${OUTPUT}.unroll_risc.s"
              mips_copy_edge_delay scheduled_copy_edge)
function_body("${OUTPUT}.unroll_risc_no_delay.s"
              mips_copy_edge_delay empty_copy_edge)
# The backedge now targets a block containing its two PHI moves. Match
# that edge in both builds even when layout changes the branch polarity.
function(check_copy_edge_slot body slot)
    string(REGEX MATCHALL
        "\\.Lcross[.]mips[.][0-9_]+[.]bb[.][0-9]+:\n[\t ]+move[^\n]*\n[\t ]+move[\t ]"
        edges "${body}")
    foreach(edge IN LISTS edges)
        string(REGEX MATCH "^[^:]+" label "${edge}")
        if(body MATCHES "[\t ]b(eq|ne)[\t ][^\n]*,${label}\n[\t ]+${slot}")
            return()
        endif()
    endforeach()
    message(FATAL_ERROR "expected a branch to the PHI copies with ${slot} in its delay slot\n${body}")
endfunction()
check_copy_edge_slot("${scheduled_copy_edge}" "addiu?[\t ]")
check_copy_edge_slot("${empty_copy_edge}" "nop")

function_body("${OUTPUT}.enabled.s"
              mips_fp_latency_schedule scheduled_fp)
# Renaming lets the scheduler after allocation overlap the products too.
function_body("${OUTPUT}.no_schedule_rename.s"
              mips_fp_latency_schedule serial_fp)
if(NOT scheduled_fp MATCHES
       "[\t ]mul[.]d[^\n]*\n[\t ]+ldc1[^\n]*\n[\t ]+ldc1[^\n]*\n[\t ]+mul[.]d" OR
   scheduled_fp MATCHES "[\t ]sdc1[\t ]+\\$f(0|2|4)," OR
   NOT serial_fp MATCHES
       "[\t ]mul[.]d[^\n]*\n[\t ]+add[.]d")
    message(FATAL_ERROR
        "MIPS FP latency scheduling did not overlap independent products "
        "without spills or honor -fno-schedule-insns\n"
        "scheduled:\n${scheduled_fp}\nserial:\n${serial_fp}")
endif()
# The VR4300 interlocks the transfer, so its reader follows it.
if(NOT scheduled_fp MATCHES
       "[\t ]dmtc1[\t ]+\\$zero,\\$f[0-9]+\n[\t ]+add[.]d" OR
   scheduled_fp MATCHES
       "[\t ]li[\t ][^\n]*,0\n[\t ]+dmtc1")
    message(FATAL_ERROR
        "MIPS zero floating constant did not use the architectural zero "
        "register or did not reach its reader at once\n${scheduled_fp}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_fp_mul_pair fp_result_pair)
if(fp_result_pair MATCHES
       "[\t ]dmtc1[^\n]*\n[\t ]+nop" OR
   (fp_result_pair MATCHES "[\t ]dmtc1" AND NOT fp_result_pair MATCHES
       "[\t ]dmtc1[^\n]*\n[\t ]+(move|mul[.]d)") OR
   NOT fp_result_pair MATCHES
       "[\t ]add[.]d[\t ]+\\$f0," OR
   fp_result_pair MATCHES
       "[\t ]mov[.]d[\t ]+\\$f0,")
    message(FATAL_ERROR
        "MIPS floating result recoloring or dependency-aware transfer "
        "scheduling regressed\n${fp_result_pair}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_fp_fixed_result fp_fixed_result)
if(NOT fp_fixed_result MATCHES "[\t ]c[.]lt[.]d[\t ]" OR
   NOT fp_fixed_result MATCHES "[\t ]mov[.]d[\t ]+\\$f0,")
    message(FATAL_ERROR
        "MIPS fixed-F0 floating operations were unsafely recolored\n"
        "${fp_fixed_result}")
endif()

# Forming a word in two instructions and moving it to the FPU takes as much
# space as LUI, LWC1 and a four-byte literal. A pair of one-word
# constants and two transfers similarly tie a pooled double.
foreach(mode IN ITEMS Os Oz O2 disabled)
    set(flags "-${mode}")
    if(mode STREQUAL "disabled")
        set(flags -Os -fno-machine-combine)
    endif()
    set(out "${OUTPUT}.literal.${mode}.s")
    execute_process(COMMAND "${CC}" -S -target mips-unknown-elf -march=mips32r2 -mabi=o32
                    -fcheck-machine-writes -fno-eval-calls ${flags}
                    "${CMAKE_CURRENT_LIST_DIR}/../float_literals.x" -o "${out}"
                    RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "floating literals ${mode} failed\n${stderr}")
    endif()
    function_body("${out}" single_literal single)
    function_body("${out}" double_literal pair)
    if(mode MATCHES "^O[sz]$")
        if(NOT single MATCHES "lwc1" OR NOT pair MATCHES "ldc1")
            message(FATAL_ERROR "missed literal load at ${mode}")
        endif()
    elseif(single MATCHES "lwc1" OR pair MATCHES "ldc1")
        message(FATAL_ERROR "unexpected literal load at ${mode}")
    endif()
endforeach()

function_body("${OUTPUT}.size.s" mips_fp_literal pooled_literal)
function_body("${OUTPUT}.size_no_machine_combine.s"
              mips_fp_literal materialized_literal)
file(READ "${OUTPUT}.size.s" size_assembly)
file(READ "${OUTPUT}.size_no_machine_combine.s"
          materialized_assembly)
if(NOT pooled_literal MATCHES
       "[\t ]lui[\t ][^\n]*%hi[(]\\.Lcross[.]mips[.][0-9_]+[.]float[.][0-9]+[)]" OR
   NOT pooled_literal MATCHES
       "[\t ]ldc1[\t ][^\n]*%lo[(]\\.Lcross[.]mips[.][0-9_]+[.]float[.][0-9]+[)]" OR
   NOT size_assembly MATCHES
       "\\.Lcross[.]mips[.][0-9_]+[.]float[.][0-9]+:\n[\t ]+\\.quad[\t ]" OR
   NOT materialized_literal MATCHES "[\t ]dsll[\t ]" OR
   materialized_assembly MATCHES
       "\\.Lcross[.]mips[.][0-9_]+[.]float[.][0-9]+:")
    message(FATAL_ERROR
        "MIPS size-mode floating literal pooling or "
        "-fno-machine-combine regressed\n"
        "pooled:\n${pooled_literal}\nmaterialized:\n${materialized_literal}")
endif()

function_body("${OUTPUT}.size.s"
              mips_integer_literal pooled_integer)
function_body("${OUTPUT}.size_no_machine_combine.s"
              mips_integer_literal materialized_integer)
if(NOT pooled_integer MATCHES
       "[\t ]lui[\t ][^\n]*%hi[(]\\.Lcross[.]mips[.][0-9_]+[.]integer[.][0-9]+[)]" OR
   NOT pooled_integer MATCHES
       "[\t ]ld[\t ][^\n]*%lo[(]\\.Lcross[.]mips[.][0-9_]+[.]integer[.][0-9]+[)]" OR
   NOT size_assembly MATCHES
       "\\.Lcross[.]mips[.][0-9_]+[.]integer[.][0-9]+:\n[\t ]+\\.quad[\t ]" OR
   NOT materialized_integer MATCHES "[\t ]dsll[\t ]" OR
   materialized_assembly MATCHES
       "\\.Lcross[.]mips[.][0-9_]+[.]integer[.][0-9]+:")
    message(FATAL_ERROR
        "MIPS size-mode integer literal pooling or "
        "-fno-machine-combine regressed\n"
        "pooled:\n${pooled_integer}\n"
        "materialized:\n${materialized_integer}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_fp_delay_slot fp_delay_slot)
function_body("${OUTPUT}.no_delay.s"
              mips_fp_delay_slot fp_empty_delay)
if(NOT fp_delay_slot MATCHES
       "[\t ]b(eq|ne)[^\n]*\n[\t ]+add[.]d[\t ]" OR
   fp_empty_delay MATCHES
       "[\t ]b(eq|ne)[^\n]*\n[\t ]+add[.]d[\t ]")
    message(FATAL_ERROR
        "MIPS floating arithmetic did not fill a safe branch delay slot or "
        "-fno-delayed-branch was ignored\n"
        "scheduled:\n${fp_delay_slot}\ndisabled:\n${fp_empty_delay}")
endif()

function_body("${OUTPUT}.fix4300.s"
              mips_fp_mul_delay_slot fixed_fp_multiply)
if(fixed_fp_multiply MATCHES
       "[\t ]b(eq|ne)[^\n]*\n[\t ]+mul[.]d[\t ]" OR
   fixed_fp_multiply MATCHES
       "[\t ]mul[.]d[^\n]*\n[\t ]+nop")
    message(FATAL_ERROR
        "-mfix4300 split a multiply workaround across a branch or failed "
        "to use intervening work\n"
        "${fixed_fp_multiply}")
endif()

function_body("${OUTPUT}.fix4300_no_schedule.s"
              mips_fp_mul_pair consecutive_fp_multiplies)
if(NOT consecutive_fp_multiplies MATCHES
       "[\t ]mul[.]d[^\n]*\n[\t ]+nop\n[\t ]+mul[.]d")
    message(FATAL_ERROR
        "-mfix4300 did not separate consecutive floating multiplies\n"
        "${consecutive_fp_multiplies}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_integer_immediates integer_immediates)
foreach(pattern
        "[	 ]addiu[	 ]+\\$[a-z0-9]+,\\$[a-z0-9]+,17"
        "[	 ]xori[	 ]+\\$[a-z0-9]+,\\$[a-z0-9]+,255"
        "[	 ]srl[	 ]+\\$[a-z0-9]+,\\$[a-z0-9]+,13"
        "[	 ]addiu[	 ]+\\$[a-z0-9]+,\\$[a-z0-9]+,-32768"
        "[	 ]andi[	 ]+\\$[a-z0-9]+,\\$[a-z0-9]+,65535")
    if(NOT integer_immediates MATCHES "${pattern}")
        message(FATAL_ERROR
            "MIPS integer immediate selection is missing '${pattern}'\n"
            "${integer_immediates}")
    endif()
endforeach()
function_body("${OUTPUT}.no_machine_combine.s"
              mips_integer_immediates register_constants)
if(register_constants MATCHES
       "[	 ](addiu|xori|andi)[	 ]+\\$[a-z0-9]+,\\$[a-z0-9]+,(17|255|-32768|65535)" OR
   register_constants MATCHES
       "[	 ]srl[	 ]+\\$[a-z0-9]+,\\$[a-z0-9]+,13")
    message(FATAL_ERROR
        "-fno-machine-combine did not preserve register constants\n"
        "${register_constants}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_shared_index_scale shared_index_scale)
function_body("${OUTPUT}.no_address_combine.s"
              mips_shared_index_scale separate_index_scales)
string(REGEX MATCHALL "[\t ]sll[\t ][^\n]*,3"
       shared_index_shifts "${shared_index_scale}")
string(REGEX MATCHALL "[\t ]sll[\t ][^\n]*,3"
       separate_index_shifts "${separate_index_scales}")
list(LENGTH shared_index_shifts shared_index_shift_count)
list(LENGTH separate_index_shifts separate_index_shift_count)
if(NOT shared_index_shift_count EQUAL 1 OR
   NOT separate_index_shift_count EQUAL 2)
    message(FATAL_ERROR
        "MIPS address combining did not share a repeated scaled index or "
        "-fno-combine-addresses was ignored\n"
        "combined:\n${shared_index_scale}\n"
        "separate:\n${separate_index_scales}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_ipa_call_loop precise_private_call)
function_body("${OUTPUT}.no_ipa_ra.s"
              mips_ipa_call_loop conservative_private_call)
if(precise_private_call MATCHES
       "[\t ](sd|ld|sw|lw)[\t ]+\\$s[0-7],[0-9]+\\(\\$sp\\)" OR
   NOT precise_private_call MATCHES "[\t ]jal[\t ]" OR
   NOT conservative_private_call MATCHES
       "[\t ](sd|ld|sw|lw)[\t ]+\\$s[0-7],[0-9]+\\(\\$sp\\)")
    message(FATAL_ERROR
        "MIPS private-call clobber summaries or -fno-ipa-ra regressed\n"
        "precise:\n${precise_private_call}\n"
        "conservative:\n${conservative_private_call}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_small_constant_multiply reduced_multiply)
function_body("${OUTPUT}.no_slsr.s"
              mips_small_constant_multiply hardware_multiply)
if(NOT reduced_multiply MATCHES
       "[\t ]dsll[\t ][^\n]*,4" OR
   NOT reduced_multiply MATCHES "[\t ]daddu[\t ]" OR
   reduced_multiply MATCHES "[\t ]dmult[\t ]" OR
   NOT hardware_multiply MATCHES "[\t ]dmult[\t ]" OR
   NOT hardware_multiply MATCHES "[\t ]mflo[\t ]")
    message(FATAL_ERROR
        "MIR constant-multiply strength reduction is missing or "
        "-fno-tree-slsr was ignored\n"
        "reduced:\n${reduced_multiply}\nhardware:\n${hardware_multiply}")
endif()

# A signed product reduces in the unsigned type of its width, where shifts
# and additions wrap as the multiplication does.
function_body("${OUTPUT}.enabled.s"
              mips_signed_constant_multiply signed_multiply)
if(NOT signed_multiply MATCHES "[\t ]dsll[\t ][^\n]*,4" OR
   NOT signed_multiply MATCHES "[\t ]daddu[\t ]" OR
   signed_multiply MATCHES "[\t ]dmult[\t ]")
    message(FATAL_ERROR
        "MIR strength reduction did not reduce a signed multiplication\n"
        "${signed_multiply}")
endif()

function_body("${OUTPUT}.no_ccp.s"
              mips_untyped_constant_multiply independent_slsr)
function_body("${OUTPUT}.cisc.s"
              mips_small_constant_multiply cisc_multiply)
if(NOT independent_slsr MATCHES "[\t ]dsll[\t ][^\n]*,4" OR
   NOT independent_slsr MATCHES "[\t ]daddu[\t ]" OR
   independent_slsr MATCHES "[\t ]dmult[\t ]" OR
   NOT cisc_multiply MATCHES "[\t ]dmult[\t ]")
    message(FATAL_ERROR
        "MIR SLSR depends on CCP or ignored the RISC/CISC endpoint\n"
        "without CCP:\n${independent_slsr}\nCISC:\n${cisc_multiply}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_hilo_latency scheduled_hilo)
function_body("${OUTPUT}.no_schedule.s"
              mips_hilo_latency adjacent_hilo)
function_body("${OUTPUT}.r4000.s"
              mips_hilo_latency r4000_hilo)
if(NOT scheduled_hilo MATCHES
       "[\t ]mult[\t ][^\n]*\n[\t ]+srl[\t ][^\n]*\n[\t ]+mflo[\t ]" OR
   NOT adjacent_hilo MATCHES
       "[\t ]mult[\t ][^\n]*\n[\t ]+mflo[\t ]" OR
   NOT r4000_hilo MATCHES
       "[\t ]mult[\t ][^\n]*\n[\t ]+mflo[\t ]")
    message(FATAL_ERROR
        "MIPS HI/LO splitting did not fill multiply latency or honor "
        "-fno-schedule-insns/R4000 erratum policy\n"
        "scheduled:\n${scheduled_hilo}\nadjacent:\n${adjacent_hilo}\n"
        "R4000:\n${r4000_hilo}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_projected_parameter projected_parameter)
function_body("${OUTPUT}.no_cprop.s"
              mips_projected_parameter assembled_parameter)
if(NOT projected_parameter MATCHES
       "[\t ]addiu[\t ][^\n]*,\\$a1,17" OR
   projected_parameter MATCHES "[\t ]move[\t ][^\n]*,\\$a1" OR
   projected_parameter MATCHES "[\t ](d?sll|d?srl|or)[\t ]" OR
   NOT assembled_parameter MATCHES "[\t ]addiu[\t ][^\n]*,\\$a1,17")
    message(FATAL_ERROR
        "MIPS ABI boundary projection did not compute directly from the low "
        "o32 endpoint with or without copy propagation\n"
        "projected:\n${projected_parameter}\nordinary:\n${assembled_parameter}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_shared_zero_extension factored_extension)
function_body("${OUTPUT}.no_bit_ccp.s"
              mips_shared_zero_extension separate_extensions)
string(REGEX MATCHALL "dsll32" factored_left_shifts
       "${factored_extension}")
string(REGEX MATCHALL "dsll32" separate_left_shifts
       "${separate_extensions}")
list(LENGTH factored_left_shifts factored_extension_count)
list(LENGTH separate_left_shifts separate_extension_count)
if(NOT factored_extension_count EQUAL 3 OR
   NOT separate_extension_count EQUAL 4)
    message(FATAL_ERROR
        "MIR bitwise factoring did not share a zero extension or honor "
        "-fno-tree-bit-ccp\n"
        "factored:\n${factored_extension}\n"
        "separate:\n${separate_extensions}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_mixed_xor_return mixed_return)
function_body("${OUTPUT}.enabled.s"
              mips_mixed_xor_return_commuted mixed_return_commuted)
function_body("${OUTPUT}.little.s"
              mips_mixed_xor_return mixed_return_little)
function_body("${OUTPUT}.no_machine_combine.s"
              mips_mixed_xor_return ordinary_mixed_return)
# Each o32 result piece comes from the piece of the parameter that holds
# its bits; neither the parameter nor the result is assembled in one
# doubleword.
foreach(body mixed_return mixed_return_commuted)
    if(NOT ${body} MATCHES
           "[\t ]xor[\t ]+\\$v1,(\\$a1,\\$a2|\\$a2,\\$a1)\n" OR
       NOT ${body} MATCHES "[\t ]move[\t ]+\\$v0,\\$a0\n" OR
       ${body} MATCHES "[\t ](d?s[lr]l(32)?|or)[\t ]")
        message(FATAL_ERROR
            "MIPS mixed-width return was not placed piece by piece for "
            "big-endian o32\n${${body}}")
    endif()
endforeach()
if(NOT mixed_return_little MATCHES "[\t ]xor[\t ]+\\$v0,\\$a0,\\$a2\n" OR
   NOT mixed_return_little MATCHES "[\t ]move[\t ]+\\$v1,\\$a1\n" OR
   mixed_return_little MATCHES "[\t ](d?s[lr]l(32)?|or)[\t ]")
    message(FATAL_ERROR
        "MIPS mixed-width return lost little-endian o32 piece order\n"
        "${mixed_return_little}")
endif()
string(REGEX MATCHALL "dsll32" mixed_return_left_shifts
       "${mixed_return}")
string(REGEX MATCHALL "dsll32" ordinary_mixed_return_left_shifts
       "${ordinary_mixed_return}")
list(LENGTH mixed_return_left_shifts mixed_return_extension_count)
list(LENGTH ordinary_mixed_return_left_shifts
     ordinary_mixed_return_extension_count)
if(NOT mixed_return_extension_count EQUAL 0 OR
   NOT ordinary_mixed_return_extension_count EQUAL 3)
    message(FATAL_ERROR
        "-fno-machine-combine did not preserve the materialized mixed-width "
        "return\ncombined:\n${mixed_return}\n"
        "ordinary:\n${ordinary_mixed_return}")
endif()

# u64 boundaries: parameter halves and middle bits come from one o32
# endpoint, results return piece by piece in both byte orders, and a call's
# doubleword result forms in its register from the two result words.
function_body("${OUTPUT}.enabled.s" mips_parameter_halves parameter_halves)
function_body("${OUTPUT}.no_cprop.s" mips_parameter_halves
              parameter_halves_whole)
function_body("${OUTPUT}.enabled.s" mips_parameter_middle parameter_middle)
function_body("${OUTPUT}.little.s" mips_parameter_middle
              parameter_middle_little)
function_body("${OUTPUT}.enabled.s" mips_result_halves result_halves)
function_body("${OUTPUT}.little.s" mips_result_halves result_halves_little)
function_body("${OUTPUT}.no_machine_combine.s" mips_result_halves
              result_halves_whole)
function_body("${OUTPUT}.enabled.s" mips_result_widened result_widened)
function_body("${OUTPUT}.enabled.s" mips_call_result call_result)
function_body("${OUTPUT}.enabled.s" mips_tail_doubleword tail_doubleword)
if(NOT parameter_halves MATCHES "[\t ]xor[\t ]+\\$v0,(\\$a0,\\$a1|\\$a1,\\$a0)\n" OR
   parameter_halves MATCHES "[\t ](d?s[lr]l(32)?|or)[\t ]" OR
   NOT parameter_halves_whole MATCHES "[\t ]xor[\t ]+\\$v0,(\\$a0,\\$a1|\\$a1,\\$a0)\n" OR
   NOT parameter_middle MATCHES "[\t ]srl[\t ]+\\$v0,\\$a1,16\n" OR
   parameter_middle MATCHES "[\t ](andi|dsll32|dsrl)[\t ]" OR
   NOT parameter_middle_little MATCHES "[\t ]srl[\t ]+\\$v0,\\$a0,16\n" OR
   NOT result_halves MATCHES "[\t ]move[\t ]+\\$v0,\\$a0\n" OR
   NOT result_halves MATCHES "[\t ]move[\t ]+\\$v1,\\$a1\n" OR
   result_halves MATCHES "[\t ](d?s[lr]l(32)?|or)[\t ]" OR
   NOT result_halves_little MATCHES "[\t ]move[\t ]+\\$v0,\\$a1\n" OR
   NOT result_halves_little MATCHES "[\t ]move[\t ]+\\$v1,\\$a0\n" OR
   NOT result_halves_whole MATCHES "[\t ]dsll32[\t ]" OR
   NOT result_widened MATCHES "[\t ]sra[\t ]+\\$v0,\\$a0,31\n" OR
   NOT result_widened MATCHES "[\t ]move[\t ]+\\$v1,\\$a0\n" OR
   NOT call_result MATCHES
       "[\t ]jal[\t ]+mips_result_halves\n[^\n]*\n[\t ]+dsll32[\t ]+\\$[a-z0-9]+,\\$v0,0\n[\t ]+dsll32[\t ]+(\\$[a-z0-9]+),\\$v1,0\n[\t ]+dsrl32[\t ]+\\$[a-z0-9]+,\\$[a-z0-9]+,0\n[\t ]+or[\t ]+" OR
   NOT tail_doubleword MATCHES "[\t ]j[\t ]+mips_result_halves\n" OR
   tail_doubleword MATCHES "[\t ]jal[\t ]")
    message(FATAL_ERROR
        "MIPS u64 boundary pieces regressed or -fno-cprop-registers or "
        "-fno-machine-combine was ignored\n"
        "halves:\n${parameter_halves}\nwhole:\n${parameter_halves_whole}\n"
        "middle:\n${parameter_middle}\n${parameter_middle_little}\n"
        "result:\n${result_halves}\n${result_halves_little}\n"
        "${result_halves_whole}\nwidened:\n${result_widened}\n"
        "call:\n${call_result}\ntail:\n${tail_doubleword}")
endif()

# Narrow sign extensions: no reader observes a mask before them, and the
# second shift fills the return's delay slot.
function_body("${OUTPUT}.enabled.s" mips_narrow_widened narrow_widened)
function_body("${OUTPUT}.enabled.s" mips_narrow_result narrow_result)
function_body("${OUTPUT}.enabled.s" mips_expected_tail expected_tail)
function_body("${OUTPUT}.enabled.s" mips_top_byte top_byte)
if(NOT top_byte MATCHES "[\t ]sra[\t ]+\\$v0,\\$a0,24\n" OR
   top_byte MATCHES "[\t ](srl|sll)[\t ]")
    message(FATAL_ERROR
        "MIPS sign extension of a top byte is not one shift\n${top_byte}")
endif()
if(NOT expected_tail MATCHES "[\t ]j[\t ]+mips_narrow_widened\n" OR
   expected_tail MATCHES "[\t ]jal[\t ]")
    message(FATAL_ERROR
        "MIPS tail call through an expectation became a call\n${expected_tail}")
endif()
if(narrow_widened MATCHES "[\t ]andi[\t ]" OR
   NOT narrow_widened MATCHES
       "[\t ]sll[\t ]+\\$v0,\\$a0,24\n[\t ]+jr[\t ]+\\$ra\n[\t ]+sra[\t ]+\\$v0,\\$v0,24\n" OR
   narrow_result MATCHES "[\t ]andi[\t ]" OR
   NOT narrow_result MATCHES
       "[\t ]jr[\t ]+\\$ra\n[\t ]+sra[\t ]+\\$v0,\\$v0,24\n")
    message(FATAL_ERROR
        "MIPS narrow sign extension kept a mask or an empty delay slot\n"
        "widened:\n${narrow_widened}\nresult:\n${narrow_result}")
endif()

# u64 call boundaries: each argument piece is an operand taken from the
# value that holds its bits, each result piece a definition; the
# doubleword is assembled only with -fno-machine-combine.
function_body("${OUTPUT}.enabled.s" mips_piece_caller piece_caller)
function_body("${OUTPUT}.little.s" mips_piece_caller piece_caller_little)
function_body("${OUTPUT}.no_machine_combine.s" mips_piece_caller
              piece_caller_whole)
function_body("${OUTPUT}.enabled.s" mips_piece_stack piece_stack)
function_body("${OUTPUT}.enabled.s" mips_piece_outgoing piece_outgoing)
function_body("${OUTPUT}.enabled.s" mips_piece_x32_caller piece_x32)
function_body("${OUTPUT}.r3000.s" mips_piece_caller piece_caller_r3000)
# PHI copies: two rotating doubles copy once each per pass, with no swap
# through a scratch; a constant counter and a value from the parameters
# enter their loop without a swap; a heading carried across private calls
# is not split around them. A rotation copies once per pass, before the
# loop computes the new value, and a counter's increment follows its last
# use, so the latch copies nothing back.
function_body("${OUTPUT}.size.s" mips_rotate_doubles rotate_doubles)
function_body("${OUTPUT}.enabled.s" mips_entry_counter entry_counter)
function_body("${OUTPUT}.size.s" mips_entry_counter entry_counter_size)
function_body("${OUTPUT}.size.s" mips_carried_call carried_call)
string(REGEX MATCHALL "[\t ]mov\\.d[\t ]" rotate_moves "${rotate_doubles}")
list(LENGTH rotate_moves rotate_move_count)
string(REGEX MATCHALL "[\t ](sw|lw)[\t ]" carried_memory "${carried_call}")
list(LENGTH carried_memory carried_memory_count)
if(rotate_doubles MATCHES "[\t ]mov\\.d[\t ]+\\$f2," OR
   rotate_move_count GREATER 2 OR
   NOT entry_counter MATCHES "[\t ]bnel?[\t ][^\n]*\n[\t ]+daddiu[\t ]" OR
   entry_counter MATCHES "[\t ]move[\t ]+\\$at," OR
   entry_counter_size MATCHES "[\t ]move[\t ]+\\$at," OR
   NOT carried_memory_count EQUAL 2)
    message(FATAL_ERROR
        "MIPS PHI copies swapped through a scratch or split a loop-carried "
        "value\nrotate:\n${rotate_doubles}\nentry:\n${entry_counter}\n"
        "${entry_counter_size}\ncarried:\n${carried_call}")
endif()
# MIPS I: the epilogue reloads $ra first and its restores fill each
# other's load delays; a load whose register the next instruction reads
# keeps its NOP.
function_body("${OUTPUT}.r3000_saves.s" mips_successor_call_compare
              r3000_restores)
function_body("${OUTPUT}.r3000.s" mips_load_use r3000_load_use)
string(REGEX MATCH "\\.return:\n.*\n[\t ]+jr[\t ]+\\$ra\n" r3000_epilogue
       "${r3000_restores}")
string(REGEX REPLACE "\\.cfi_restore [0-9]+\n" "" r3000_epilogue
       "${r3000_epilogue}")
if(NOT r3000_epilogue MATCHES
       "\\.return:\n[\t ]+lw[\t ]+\\$ra,[0-9]+\\(\\$sp\\)\n[\t ]+lw[\t ]+\\$s[0-7],[0-9]+\\(\\$sp\\)\n[\t ]+lw[\t ]+\\$s[0-7],[0-9]+\\(\\$sp\\)\n[\t ]+jr[\t ]+\\$ra\n" OR
   NOT r3000_load_use MATCHES
       "[\t ]lw[\t ]+(\\$[a-z0-9]+),0\\(\\$a0\\)\n[\t ]+nop\n[\t ]+beq[\t ]")
    message(FATAL_ERROR
        "MIPS I epilogue restores paid load-delay NOPs, or a used load lost "
        "its NOP\n${r3000_restores}\n${r3000_load_use}")
endif()
function_body("${OUTPUT}.enabled.s" mips_piece_store piece_store)
function_body("${OUTPUT}.no_delay.s" mips_piece_store piece_store_no_delay)
if(NOT piece_store MATCHES
       "[\t ]jal[\t ]+mips_piece_callee\n[\t ]+li[\t ]+\\$a2,7\n" OR
   NOT piece_store_no_delay MATCHES
       "[\t ]li[\t ]+\\$a2,7\n[\t ]+jal[\t ]+mips_piece_callee\n[\t ]+nop\n")
    message(FATAL_ERROR
        "a call's delay slot did not take an earlier constant argument or "
        "-fno-delayed-branch was ignored\n${piece_store}\n"
        "${piece_store_no_delay}")
endif()
function_body("${OUTPUT}.enabled.s" mips_unread_parameter unread_parameter)
function_body("${OUTPUT}.no_machine_dce.s" mips_unread_parameter
              unread_parameter_kept)
if(unread_parameter MATCHES "[\t ]sll[\t ]+\\$[a-z0-9]+,\\$a1,0\n" OR
   NOT unread_parameter MATCHES "[\t ]sll[\t ]+\\$[a-z0-9]+,\\$a0,0\n" OR
   NOT unread_parameter_kept MATCHES "[\t ]sll[\t ]+\\$[a-z0-9]+,\\$a1,0\n")
    message(FATAL_ERROR
        "MIPS canonicalized an unread x32 parameter or ignored "
        "-fno-machine-dce\n${unread_parameter}\n${unread_parameter_kept}")
endif()
function_body("${OUTPUT}.enabled.s" mips_turn_rate turn_rate)
function_body("${OUTPUT}.little.s" mips_turn_rate turn_rate_little)
function_body("${OUTPUT}.no_ccp.s" mips_turn_rate turn_rate_masked)
if(NOT turn_rate MATCHES "[\t ]srl[\t ]+\\$[a-z0-9]+,\\$a1,16\n" OR
   turn_rate MATCHES "[\t ](d?s[lr]l32|dsrl|or)[\t ]" OR
   NOT turn_rate_little MATCHES "[\t ]srl[\t ]+\\$[a-z0-9]+,\\$a0,16\n" OR
   turn_rate_little MATCHES "[\t ](d?s[lr]l32|dsrl|or)[\t ]")
    message(FATAL_ERROR
        "MIPS truncated shift under a dropped mask still reads the "
        "doubleword\nbig:\n${turn_rate}\nlittle:\n${turn_rate_little}\n"
        "-fno-tree-ccp:\n${turn_rate_masked}")
endif()
foreach(body piece_caller piece_caller_little piece_stack piece_outgoing
             piece_x32)
    if(${body} MATCHES "[\t ](d?s[lr]l32|dsrl|dsll|or)[\t ]")
        message(FATAL_ERROR
            "MIPS u64 call boundary assembled or split a doubleword\n"
            "${${body}}")
    endif()
endforeach()
string(REGEX MATCHALL "[\t ]sw[\t ]+\\$[a-z0-9]+,(16|20)\\(\\$sp\\)"
       piece_outgoing_stores "${piece_outgoing}")
string(REGEX MATCHALL "[\t ]lw[\t ]+\\$[atv][0-9],[0-9]+\\(\\$sp\\)"
       piece_stack_loads "${piece_stack}")
list(LENGTH piece_outgoing_stores piece_outgoing_store_count)
list(LENGTH piece_stack_loads piece_stack_load_count)
if(NOT piece_caller MATCHES "[\t ]jal[\t ]+mips_piece_callee\n[\t ]+move[\t ]+\\$a2,\\$a0\n" OR
   NOT piece_caller MATCHES "[\t ]xor[\t ]+\\$v0,(\\$v0,\\$v1|\\$v1,\\$v0)\n" OR
   NOT piece_caller_little MATCHES "[\t ]xor[\t ]+\\$v0,(\\$v0,\\$v1|\\$v1,\\$v0)\n" OR
   NOT piece_caller_whole MATCHES "[\t ]dsrl32[\t ]" OR
   NOT piece_caller_r3000 MATCHES "[\t ]jal[\t ]+mips_piece_callee\n" OR
   NOT piece_outgoing_store_count EQUAL 2 OR
   NOT piece_stack_load_count EQUAL 2 OR
   NOT piece_x32 MATCHES "[\t ]sll[\t ]+\\$v0,\\$v0,0\n" OR
   NOT piece_x32 MATCHES "[\t ]sll[\t ]+\\$v1,\\$v1,0\n")
    message(FATAL_ERROR
        "MIPS u64 call pieces regressed or -fno-machine-combine was ignored\n"
        "caller:\n${piece_caller}\nlittle:\n${piece_caller_little}\n"
        "whole:\n${piece_caller_whole}\nr3000:\n${piece_caller_r3000}\n"
        "stack:\n${piece_stack}\noutgoing:\n${piece_outgoing}\n"
        "x32:\n${piece_x32}")
endif()
# The loop test can run the next multiply in its slot on MIPS I too.
# Check either branch orientation and keep a disabled control.
function_body("${OUTPUT}.size.s" mips_lcg_count lcg_count)
function_body("${OUTPUT}.size_r3000.s" mips_lcg_count lcg_count_r3000)
function_body("${OUTPUT}.size_no_delay.s" mips_lcg_count lcg_count_empty)
if(NOT lcg_count MATCHES "[\t ]b(eq|ne)l?[\t ][^\n]*\n[\t ]+mult[\t ]" OR
   NOT lcg_count_r3000 MATCHES "[\t ]b(eq|ne)l?[\t ][^\n]*\n[\t ]+mult[\t ]" OR
   lcg_count_empty MATCHES "[\t ]b(eq|ne)l?[\t ][^\n]*\n[\t ]+mult[\t ]")
    message(FATAL_ERROR
        "a loop test's slot did not start the next multiply, or "
        "-fno-delayed-branch was ignored\n"
        "Oz:\n${lcg_count}\nR3000:\n${lcg_count_r3000}\n"
        "without:\n${lcg_count_empty}")
endif()
# A scaled index splits into a shift that the loop branch's slot runs and an
# unscaled add; -fno-combine-addresses keeps the scaled form.
function_body("${OUTPUT}.size.s" mips_chase chase)
function_body("${OUTPUT}.size_no_address_combine.s" mips_chase chase_fused)
if(NOT chase MATCHES "[\t ]bnel[\t ][^\n]*\n[\t ]+sll[\t ][^\n]*,2\n" OR
   NOT chase_fused MATCHES "[\t ]bne[\t ][^\n]*\n[\t ]+nop\n")
    message(FATAL_ERROR
        "a scaled index's shift did not fill the loop branch's slot, or "
        "-fno-combine-addresses was ignored\n"
        "split:\n${chase}\nfused:\n${chase_fused}")
endif()

function_body("${OUTPUT}.enabled.s" mips_affine_exit unit_exit)
function_body("${OUTPUT}.no_iv.s" mips_affine_exit ordered_exit)
function_body("${OUTPUT}.no_delay.s" mips_affine_exit unscheduled_exit)
if(unit_exit MATCHES "[\t ]sltu[\t ]" OR
   NOT unit_exit MATCHES "[\t ]bnel?[\t ]" OR
   NOT ordered_exit MATCHES "[\t ]sltu[\t ]")
    message(FATAL_ERROR
        "MIR unit induction exit selection did not replace unsigned-less "
        "or honor -fno-ivopts\n"
        "selected:\n${unit_exit}\nordinary:\n${ordered_exit}")
endif()
if(NOT unit_exit MATCHES
       "[\t ]bnel[^\n]*\n[\t ]+mult[\t ]" OR
   NOT unscheduled_exit MATCHES
       "[\t ]bne[^\n]*\n[\t ]+nop\n" OR
   unscheduled_exit MATCHES "[\t ]bnel[\t ]")
    message(FATAL_ERROR
        "MIPS successor scheduling did not start HI/LO work in an annulled "
        "taken-edge slot or honor -fno-delayed-branch\n"
        "scheduled:\n${unit_exit}\nunscheduled:\n${unscheduled_exit}")
endif()

function_body("${OUTPUT}.no_licm.s" mips_affine_exit rematerialized_exit)
set(affine_constant
    "(li[\t ][^\n]*,1664525|lui[\t ][^\n]*,25\n[\t ]+ori[\t ][^\n]*,26125)")
if(NOT unit_exit MATCHES "[\t ]${affine_constant}" OR
   unit_exit MATCHES "\\.bb\\.[0-9]+:\n[\t ]+${affine_constant}" OR
   # Its taken slot starts the constant that each iteration forms again.
   NOT rematerialized_exit MATCHES "[\t ]bnel[^\n]*\n[\t ]+lui[\t ][^\n]*,25\n" OR
   NOT rematerialized_exit MATCHES "\\.tmp\\.[0-9]+:\n[\t ]+ori[\t ][^\n]*,26125\n")
    message(FATAL_ERROR
        "target-costed MIR LICM did not hoist a two-instruction MIPS "
        "constant or honor -fno-move-loop-invariants\n"
        "enabled:\n${unit_exit}\ndisabled:\n${rematerialized_exit}")
endif()

function_body("${OUTPUT}.enabled.s" mips_narrow_mask narrow_big)
if(NOT narrow_big MATCHES "[	 ]lw[	 ][^\n]*,4\\(\\$[a-z0-9]+\\)" OR
   narrow_big MATCHES "[	 ]ld[	 ]")
    message(FATAL_ERROR
        "big-endian masked truncation was not narrowed to a native "
        "sign-canonical word at +4\n${narrow_big}")
endif()
function_body("${OUTPUT}.little.s" mips_narrow_mask narrow_little)
if(NOT narrow_little MATCHES "[	 ]lw[	 ][^\n]*,0\\(\\$[a-z0-9]+\\)" OR
   narrow_little MATCHES "[	 ]ld[	 ]")
    message(FATAL_ERROR
        "little-endian masked truncation was not narrowed to a native "
        "sign-canonical word at +0\n${narrow_little}")
endif()
function_body("${OUTPUT}.no_bit_ccp.s" mips_narrow_mask wide_load)
if(NOT wide_load MATCHES "[	 ]ld[	 ][^\n]*,0\\(\\$[a-z0-9]+\\)")
    message(FATAL_ERROR
        "-fno-tree-bit-ccp did not preserve the wide load\n${wide_load}")
endif()
function_body("${OUTPUT}.enabled.s" mips_volatile_narrow_mask volatile_load)
if(NOT volatile_load MATCHES "[	 ]ld[	 ][^\n]*,0\\(\\$[a-z0-9]+\\)")
    message(FATAL_ERROR
        "bit propagation changed a volatile load width\n${volatile_load}")
endif()

function_body("${OUTPUT}.reassoc_risc.s"
              mips_reassociation_pressure reassoc_risc)
function_body("${OUTPUT}.reassoc_risc_off.s"
              mips_reassociation_pressure reassoc_risc_off)
if(NOT reassoc_risc STREQUAL reassoc_risc_off)
    message(FATAL_ERROR
        "the RISC endpoint accepted a pressure-increasing reassociation\n"
        "enabled:\n${reassoc_risc}\ndisabled:\n${reassoc_risc_off}")
endif()
function_body("${OUTPUT}.reassoc_cisc.s"
              mips_reassociation_without_unroll reassoc_cisc)
function_body("${OUTPUT}.reassoc_cisc_off.s"
              mips_reassociation_without_unroll reassoc_cisc_off)
if(reassoc_cisc STREQUAL reassoc_cisc_off)
    message(FATAL_ERROR
        "-ftree-reassoc depended on loop unrolling or ignored the CISC endpoint")
endif()

function_body("${OUTPUT}.grouped_select.s"
              mips_grouped_select grouped_select)
function_body("${OUTPUT}.grouped_select_no_fusion.s"
              mips_grouped_select separate_selects)
string(REGEX MATCHALL "[	 ]beq[	 ]" grouped_select_branches
             "${grouped_select}")
string(REGEX MATCHALL "[	 ]beq[	 ]" separate_select_branches
             "${separate_selects}")
list(LENGTH grouped_select_branches grouped_select_branch_count)
list(LENGTH separate_select_branches separate_select_branch_count)
if(NOT grouped_select_branch_count EQUAL 1 OR
   NOT separate_select_branch_count EQUAL 2)
    message(FATAL_ERROR
        "same-condition MIPS selects did not share exactly one branch\n"
        "enabled (${grouped_select_branch_count}):\n${grouped_select}\n"
        "disabled (${separate_select_branch_count}):\n${separate_selects}")
endif()

function_body("${OUTPUT}.unroll_risc.s"
              mips_matrix_rows rows_risc)
function_body("${OUTPUT}.unroll_cisc.s"
              mips_matrix_rows rows_cisc)
if(NOT rows_risc MATCHES
       "[\t ]li[\t ]+\\\$[a-z0-9]+,-2\n" OR
   NOT rows_cisc MATCHES
       "[\t ]li[\t ]+\\\$[a-z0-9]+,-4\n")
    message(FATAL_ERROR
        "row stores did not select factors two and four\n"
        "RISC:\n${rows_risc}\nCISC:\n${rows_cisc}")
endif()

# The serial 64-bit store recurrence may fit four lanes on either tune.
# Check the register cost of the selected group at each endpoint.
function_body("${OUTPUT}.unroll_risc.s"
              mips_store_pressure pressure_risc)
function_body("${OUTPUT}.unroll_cisc.s"
              mips_store_pressure pressure_cisc)
string(REGEX MATCH
       "\\.frame[\t ]+\\\$sp,([0-9]+),\\\$ra"
       pressure_risc_frame "${pressure_risc}")
set(pressure_risc_frame_size "${CMAKE_MATCH_1}")
string(REGEX MATCH
       "\\.frame[\t ]+\\\$sp,([0-9]+),\\\$ra"
       pressure_cisc_frame "${pressure_cisc}")
set(pressure_cisc_frame_size "${CMAKE_MATCH_1}")
if(pressure_risc_frame STREQUAL "" OR pressure_cisc_frame STREQUAL "" OR
   pressure_risc_frame_size GREATER pressure_cisc_frame_size)
    message(FATAL_ERROR
        "the RISC store-loop frame exceeded the CISC frame\n"
        "RISC (${pressure_risc_frame_size}):\n${pressure_risc}\n"
        "CISC (${pressure_cisc_frame_size}):\n${pressure_cisc}")
endif()

function_body("${OUTPUT}.unroll_risc.s"
              mips_compact_store compact_risc)
function_body("${OUTPUT}.unroll_cisc.s"
              mips_compact_store compact_cisc)
if(NOT compact_risc MATCHES "[\t ]li[\t ]+\\\$[a-z0-9]+,-4\n" OR
   NOT compact_cisc MATCHES "[\t ]li[\t ]+\\\$[a-z0-9]+,-4\n")
    message(FATAL_ERROR
        "an endpoint reduced a compact store loop below factor four\n"
        "RISC:\n${compact_risc}\nCISC:\n${compact_cisc}")
endif()

# The VR4300 selects with a branch, so the preset memory budget converts no
# unpredictable top-bit test; an explicit budget still does.
function_body("${OUTPUT}.enabled.s"
              mips_high_bit_select high_bit_default)
function_body("${OUTPUT}.no_memory_if_conversion.s"
              mips_high_bit_select high_bit_branch)
function_body("${OUTPUT}.force_memory_if_conversion.s"
              mips_high_bit_select high_bit_select)
if(NOT high_bit_default STREQUAL high_bit_branch OR
   high_bit_select STREQUAL high_bit_branch)
    message(FATAL_ERROR
        "the VR4300 preset converted a top-bit test, or "
        "-fif-conversion-memory-limit=12 did not\n"
        "default:\n${high_bit_default}\nforced:\n${high_bit_select}")
endif()

function_body("${OUTPUT}.enabled.s"
              mips_range_select range_default)
function_body("${OUTPUT}.no_if_conversion.s"
              mips_range_select range_branch)
function_body("${OUTPUT}.force_ordinary_if_conversion.s"
              mips_range_select range_forced)
string(REGEX REPLACE "[.]tmp[.][0-9]+" ".tmp.N"
       range_default_shape "${range_default}")
string(REGEX REPLACE "[.]tmp[.][0-9]+" ".tmp.N"
       range_branch_shape "${range_branch}")
string(REGEX REPLACE "[.]tmp[.][0-9]+" ".tmp.N"
       range_forced_shape "${range_forced}")
if(NOT range_default_shape STREQUAL range_branch_shape OR
   range_default_shape STREQUAL range_forced_shape)
    message(FATAL_ERROR
        "the MIPS profile did not preserve an ordinary range branch or "
        "honor -fif-conversion-limit\n"
        "default:\n${range_default}\nforced:\n${range_forced}")
endif()

# Use the size goal to exercise the legal copy in an annulled slot. The
# speed goal can choose to leave a rare exit copy out of the slot.
function_body("${OUTPUT}.unroll_risc_no_reorder.s"
              mips_affine_exit likely_phi_edge)
function_body("${OUTPUT}.unroll_risc_no_reorder_no_delay.s"
              mips_affine_exit ordinary_phi_edge)
if(NOT likely_phi_edge MATCHES
       "[\t ]b(eq|ne)l[^\n]*\n[\t ]+move[\t ]" OR
   ordinary_phi_edge MATCHES "[\t ]b(eq|ne)l[\t ]")
    message(FATAL_ERROR
        "a single MIPS PHI-edge copy did not use an annulled delay slot\n"
        "enabled:\n${likely_phi_edge}\ndisabled:\n${ordinary_phi_edge}")
endif()

function_body("${OUTPUT}.unroll_risc.s"
              mips_affine_exit affine_exit)
function_body("${OUTPUT}.unroll_risc_no_iv.s"
              mips_affine_exit counted_exit)
if(affine_exit MATCHES "[\t ]sltu[\t ]" OR
   NOT affine_exit MATCHES "[\t ]bne[\t ]" OR
   NOT counted_exit MATCHES "[\t ]sltu[\t ]")
    message(FATAL_ERROR
        "MIR affine-exit induction selection did not replace the loop counter "
        "or honor -fno-ivopts\n"
        "selected:\n${affine_exit}\nordinary:\n${counted_exit}")
endif()

# A quotient and remainder of the same operands share one division; scalar
# code before MIPS III keeps leaf values in caller-saved registers; and only
# the output pointers of an out-parameter function need frame homes.
function_body("${OUTPUT}.enabled.s" mips_paired_division paired_division)
function_body("${OUTPUT}.no_machine_combine.s" mips_paired_division separate_division)
function_body("${OUTPUT}.r3000.s" mips_paired_division mips1_division)
function_body("${OUTPUT}.enabled.s" mips_output_division output_division)
string(REGEX MATCHALL "[\t ]divu[\t ]" paired_divides "${paired_division}")
string(REGEX MATCHALL "[\t ]divu[\t ]" separate_divides "${separate_division}")
string(REGEX MATCHALL "[\t ]divu[\t ]" output_divides "${output_division}")
list(LENGTH paired_divides paired_count)
list(LENGTH separate_divides separate_count)
list(LENGTH output_divides output_count)
if(NOT paired_count EQUAL 1 OR NOT separate_count EQUAL 2 OR
   NOT output_count EQUAL 1 OR
   NOT paired_division MATCHES "[\t ]mflo[\t ]" OR
   NOT paired_division MATCHES "[\t ]mfhi[\t ]" OR
   mips1_division MATCHES "[\t ]s[wd][\t ]+\\$s[0-7]," OR
   output_division MATCHES "[\t ]s[wd][\t ]+\\$a[01],")
    message(FATAL_ERROR
        "MIPS division pairing, MIPS I leaf allocation, or output-parameter "
        "entry captures regressed\n"
        "paired:\n${paired_division}\nseparate:\n${separate_division}\n"
        "MIPS I:\n${mips1_division}\noutput:\n${output_division}")
endif()

# Global accesses add %lo in the load or store and share one %hi; an access
# that only ever uses one offset of an object folds that offset.
function_body("${OUTPUT}.enabled.s" mips_global_scalar global_scalar)
function_body("${OUTPUT}.no_address_combine.s" mips_global_scalar
              global_address)
string(REGEX MATCHALL "%hi[(]mips_quality_counter[)]" scalar_highs
       "${global_scalar}")
list(LENGTH scalar_highs scalar_high_count)
if(NOT scalar_high_count EQUAL 1 OR
   NOT global_scalar MATCHES
       "[\t ]lw[\t ][^\n]*,%lo[(]mips_quality_counter[)][(]" OR
   NOT global_scalar MATCHES
       "[\t ]sw[\t ][^\n]*,%lo[(]mips_quality_counter[)][(]" OR
   global_scalar MATCHES "addiu[^\n]*%lo" OR
   NOT global_address MATCHES
       "[\t ]addiu[\t ][^\n]*,%lo[(]mips_quality_counter[)]")
    message(FATAL_ERROR
        "MIPS global accesses did not share a %hi and fold %lo, or "
        "-fno-combine-addresses was ignored\n"
        "combined:\n${global_scalar}\nseparate:\n${global_address}")
endif()
function_body("${OUTPUT}.enabled.s" mips_global_field global_field)
function_body("${OUTPUT}.enabled.s" mips_global_index global_index)
if(NOT global_field MATCHES "%hi[(]mips_quality_pair[+]4[)]" OR
   NOT global_field MATCHES
       "[\t ]lw[\t ][^\n]*,%lo[(]mips_quality_pair[+]4[)][(]" OR
   NOT global_index MATCHES
       "[\t ]lw[\t ][^\n]*,%lo[(]mips_quality_table[)][(]" OR
   global_index MATCHES "addiu[^\n]*%lo")
    message(FATAL_ERROR
        "MIPS member or indexed global access did not fold its %lo\n"
        "member:\n${global_field}\nindexed:\n${global_index}")
endif()

# Comparisons with constants select SLTI/SLTIU (plus XORI for a complement)
# and need no mask on their 0/1 result.
function_body("${OUTPUT}.enabled.s" mips_compare_immediates
              compare_immediates)
function_body("${OUTPUT}.no_machine_combine.s" mips_compare_immediates
              compare_registers)
if(NOT compare_immediates MATCHES "[\t ]slti[\t ][^\n]*,\\$a0,100\n" OR
   NOT compare_immediates MATCHES
       "[\t ]sltiu[\t ][^\n]*,1001\n[\t ]+xori[\t ][^\n]*,1\n" OR
   NOT compare_immediates MATCHES "[\t ]sltiu[\t ][^\n]*,1\n" OR
   compare_immediates MATCHES "[\t ](li|andi)[\t ]" OR
   NOT compare_registers MATCHES "[\t ]slt[\t ]")
    message(FATAL_ERROR
        "MIPS comparison immediates or -fno-machine-combine regressed\n"
        "immediate:\n${compare_immediates}\nregister:\n${compare_registers}")
endif()
function_body("${OUTPUT}.enabled.s" mips_zero_branch zero_branch)
if(NOT zero_branch MATCHES "[\t ]b(ltz|gez)[\t ]+\\$a0," OR
   zero_branch MATCHES "[\t ]slt" OR
   NOT zero_branch MATCHES "[\t ]jr[\t ]+\\$ra\n[\t ]+addiu[\t ]")
    message(FATAL_ERROR
        "a MIPS comparison with zero did not branch on the register or "
        "fill its return delay slot\n${zero_branch}")
endif()

# Delay slots take an instruction from the block that falls into the
# branch, the call's last argument move, and an integer conversion reads
# its source register directly.
function_body("${OUTPUT}.enabled.s" mips_store_loop store_loop)
function_body("${OUTPUT}.no_delay.s" mips_store_loop store_loop_empty)
function_body("${OUTPUT}.enabled.s" mips_swap_call swap_call)
function_body("${OUTPUT}.no_delay.s" mips_swap_call swap_call_empty)
if(NOT store_loop MATCHES "[\t ]b(eq|ne)[\t ][^\n]*\n[\t ]+li[\t ][^\n]*,0\n" OR
   NOT store_loop MATCHES "[\t ]bne[^\n]*\n[\t ]+addiu[\t ]" OR
   NOT store_loop_empty MATCHES "[\t ]bne[^\n]*\n[\t ]+nop\n" OR
   NOT swap_call MATCHES
       "[\t ]jal[\t ]+mips_global_index\n[\t ]+move[\t ]+\\$a0,\\$a1\n" OR
   NOT swap_call_empty MATCHES "[\t ]jal[\t ]+mips_global_index\n[\t ]+nop\n")
    message(FATAL_ERROR
        "MIPS cross-block or call delay slots regressed or "
        "-fno-delayed-branch was ignored\n"
        "loop:\n${store_loop}\nloop without delay slots:\n${store_loop_empty}\n"
        "call:\n${swap_call}\ncall without delay slots:\n${swap_call_empty}")
endif()
# The R4000 does not interlock FPU transfers; the VR4300 does.
function_body("${OUTPUT}.r4000.s" mips_scaled_word scaled_word)
function_body("${OUTPUT}.r4000_no_schedule.s" mips_scaled_word scaled_word_fixed)
function_body("${OUTPUT}.no_schedule.s" mips_scaled_word scaled_word_vr4300)
if(scaled_word MATCHES "[\t ]mtc1[^\n]*\n[\t ]+nop\n" OR
   NOT scaled_word_fixed MATCHES "[\t ]mtc1[^\n]*\n[\t ]+nop\n" OR
   scaled_word_vr4300 MATCHES "[\t ]mtc1[^\n]*\n[\t ]+nop\n")
    message(FATAL_ERROR
        "MIPS scheduling did not fill an R4000 FPU transfer delay, "
        "-fno-schedule-insns did, or the VR4300 waited for a transfer\n"
        "scheduled:\n${scaled_word}\nunscheduled:\n${scaled_word_fixed}\n"
        "VR4300 unscheduled:\n${scaled_word_vr4300}")
endif()
function_body("${OUTPUT}.enabled.s" mips_byte_result byte_result)
if(NOT byte_result MATCHES "[\t ]lbu[\t ]+\\$v0," OR
   byte_result MATCHES "[$]at")
    message(FATAL_ERROR
        "a loaded MIPS byte result was copied through $at\n${byte_result}")
endif()
function_body("${OUTPUT}.enabled.s" mips_int_to_float int_to_float)
if(NOT int_to_float MATCHES "[\t ]mtc1[\t ]+\\$a0,\\$f" OR
   int_to_float MATCHES "[\t ]move[\t ]+\\$t0")
    message(FATAL_ERROR
        "MIPS integer-to-float conversion staged its source through t0\n"
        "${int_to_float}")
endif()

# A one-operation arm runs in a branch-likely delay slot on its taken edge
# and the branch continues past it, and the loop's latch branches back to
# its header, so the loop has no unconditional jump.
function_body("${OUTPUT}.enabled.s" mips_ring_step ring_step)
function_body("${OUTPUT}.no_delay.s" mips_ring_step ring_step_no_delay)
if(NOT ring_step MATCHES "[\t ]bnel[\t ][^\n]*\n[\t ]+addiu[\t ]" OR
   NOT ring_step MATCHES "[\t ]bltzl[\t ][^\n]*\n[\t ]+addu[\t ]" OR
   ring_step MATCHES "[\t ]b[\t ]" OR
   ring_step_no_delay MATCHES "[\t ](bnel|bltzl)[\t ]")
    message(FATAL_ERROR
        "MIPS branch-likely arms or loop layout regressed, or "
        "-fno-delayed-branch was ignored\n"
        "enabled:\n${ring_step}\nwithout delay slots:\n${ring_step_no_delay}")
endif()
# A loop's register constants, including floating zero, are materialized
# before it under -fmove-loop-invariants, and inside it, after the test
# that skips it, without.
function_body("${OUTPUT}.enabled.s" mips_constant_loop constant_loop)
function_body("${OUTPUT}.no_licm.s" mips_constant_loop constant_loop_inside)
string(FIND "${constant_loop_inside}" "\tbeq\t" constant_loop_guard)
string(FIND "${constant_loop_inside}" "\tmtc1\t$zero," constant_loop_zero)
if(constant_loop MATCHES "[\t ]mtc1[^\n]*\n[\t ]+nop\n" OR
   constant_loop MATCHES "[\t ]li[\t ][^\n]*,200\n[\t ]+beql" OR
   constant_loop_guard LESS 0 OR
   NOT constant_loop_zero GREATER constant_loop_guard OR
   NOT constant_loop_inside MATCHES "[\t ]li[\t ][^\n]*,200\n[\t ]+beql")
    message(FATAL_ERROR
        "MIPS loop constants were not hoisted, or "
        "-fno-move-loop-invariants was ignored\n"
        "enabled:\n${constant_loop}\nwithout:\n${constant_loop_inside}")
endif()
# LHU and LB results need no extension and SLLV no amount mask.
function_body("${OUTPUT}.enabled.s" mips_narrow_sum narrow_sum)
function_body("${OUTPUT}.no_machine_combine.s" mips_narrow_sum
              narrow_sum_extended)
if(narrow_sum MATCHES ",65535\n" OR narrow_sum MATCHES "[\t ]sra[\t ]" OR
   narrow_sum MATCHES ",31\n" OR
   NOT narrow_sum MATCHES "[\t ]lhu[\t ]" OR
   NOT narrow_sum_extended MATCHES "[\t ]lhu[^\n]*\n([^\n]*\n)*[\t ]+andi[^\n]*,65535\n" OR
   NOT narrow_sum_extended MATCHES "[\t ]sra[\t ]")
    message(FATAL_ERROR
        "MIPS extended loads or masked shift amounts were normalized again, "
        "or -fno-machine-combine was ignored\n"
        "enabled:\n${narrow_sum}\nwithout:\n${narrow_sum_extended}")
endif()
# Neighboring elements are displacements from one address under
# -ftree-reassoc.
function_body("${OUTPUT}.enabled.s" mips_neighbors neighbors)
function_body("${OUTPUT}.no_reassoc.s" mips_neighbors neighbors_split)
if(NOT neighbors MATCHES "[\t ]lw[\t ][^\n]*,4\\(" OR
   NOT neighbors MATCHES "[\t ]lw[\t ][^\n]*,8\\(" OR
   neighbors_split MATCHES "[\t ]lw[\t ][^\n]*,4\\(")
    message(FATAL_ERROR
        "MIPS neighboring elements no longer share an address, or "
        "-fno-tree-reassoc was ignored\n"
        "enabled:\n${neighbors}\nwithout:\n${neighbors_split}")
endif()
# Under the N64 profile's trapping floating environment a comparison still
# fuses with its branch, which runs it in its place.
function_body("${OUTPUT}.console.s" mips_trapping_compare trapping_compare)
if(NOT trapping_compare MATCHES
       "[\t ]c\\.lt\\.s[^\n]*\n([\t ]+[a-z][^\n]*\n)?[\t ]+bc1[tf]l?[\t ]" OR
   trapping_compare MATCHES "[\t ]li[\t ][^\n]*,1\n")
    message(FATAL_ERROR
        "a trapping MIPS floating comparison materialized a boolean\n"
        "${trapping_compare}")
endif()
# Under the console profile and -ffp-exception-behavior=strict a floating
# operation that may trap fills an integer branch's delay slot but does not
# move past a comparison that may trap.
function_body("${OUTPUT}.console.s" mips_trap_order trap_order)
if(NOT trap_order MATCHES "[\t ]beq[\t ][^\n]*\n[\t ]+add\\.s[\t ]" OR
   NOT trap_order MATCHES "[\t ]add\\.s[^\n]*\n[\t ]+c\\.lt\\.s[\t ]" OR
   trap_order MATCHES "[\t ]bc1[tf]l?[\t ][^\n]*\n[\t ]+add\\.s[\t ]")
    message(FATAL_ERROR
        "a MIPS floating operation that may trap left its delay slot or "
        "passed a trapping comparison\n${trap_order}")
endif()
# Nor does a load move past such a comparison into its branch's delay slot.
function_body("${OUTPUT}.console.s" mips_trap_load trap_load)
if(trap_load MATCHES "[\t ]bc1[tf][\t ][^\n]*\n[\t ]+lwc1[\t ]" OR
   NOT trap_load MATCHES "[\t ]lwc1[\t ][^\n]*\n([^\n]*\n)*[\t ]+c\.lt\.s[\t ]")
    message(FATAL_ERROR
        "a MIPS load passed a comparison that may trap\n${trap_load}")
endif()
# A range test is one unsigned comparison under -ftree-reassoc, also
# without -fif-conversion and at -Oz, and a subtraction from zero subtracts
# from $zero.
function_body("${OUTPUT}.enabled.s" mips_range_test range_test)
function_body("${OUTPUT}.no_if_conversion.s" mips_range_test range_no_if)
function_body("${OUTPUT}.size.s" mips_range_test range_size)
function_body("${OUTPUT}.no_reassoc.s" mips_range_test range_branches)
string(REGEX MATCHALL "[\t ]slti?[\t ]" range_compares "${range_branches}")
list(LENGTH range_compares range_compare_count)
foreach(range_body IN ITEMS "${range_test}" "${range_no_if}" "${range_size}")
    if(NOT range_body MATCHES "[\t ]sltu[\t ]" OR
       range_body MATCHES "[\t ]slti?[\t ]")
        message(FATAL_ERROR
            "a MIPS range test was not one unsigned comparison\n"
            "${range_body}")
    endif()
endforeach()
if(NOT range_test MATCHES "[\t ]subu[\t ][^\n]*,\\$zero," OR
   range_compare_count LESS 2)
    message(FATAL_ERROR
        "a MIPS negation did not subtract from $zero, or -fno-tree-reassoc "
        "was ignored\nenabled:\n${range_test}\nwithout:\n${range_branches}")
endif()
# The branch-likely back edge runs the body's first load in its slot.
# Pointer recurrences can make the exit fall through; otherwise its jump
# and any PHI copies follow the slot.
function_body("${OUTPUT}.unroll_risc.s" mips_rounds_sum rounds_sum)
function_body("${OUTPUT}.unroll_risc.s" mips_rounds_sum64 rounds_sum64)
function_body("${OUTPUT}.unroll_risc_no_delay.s" mips_rounds_sum64
              rounds_sum64_no_delay)
if(NOT rounds_sum MATCHES
       "[\t ]bnel[\t ][^\n]*\n[\t ]+lw[\t ][^\n]*\n" OR
   NOT rounds_sum64 MATCHES
       "[\t ]bnel[\t ][^\n]*\n[\t ]+ld[\t ][^\n]*\n" OR
   rounds_sum64_no_delay MATCHES "[\t ]bnel[\t ]")
    message(FATAL_ERROR
        "a MIPS latch left its back edge's delay slot empty, or "
        "-fno-delayed-branch was ignored\n"
        "${rounds_sum}\n${rounds_sum64}\nwithout:\n${rounds_sum64_no_delay}")
endif()
# Elements at `row * 4 + k` share a pointer recurrence that steps by a row
# under -fivopts.
function_body("${OUTPUT}.enabled.s" mips_matrix_rows matrix_rows)
function_body("${OUTPUT}.no_ivopts.s" mips_matrix_rows matrix_rows_indexed)
if(NOT matrix_rows MATCHES "[\t ]lw[\t ][^\n]*,12\\(" OR
   NOT matrix_rows MATCHES "[\t ]addiu[\t ][^\n]*,16\n" OR
   matrix_rows_indexed MATCHES "[\t ]addiu[\t ][^\n]*,16\n")
    message(FATAL_ERROR
        "MIPS scaled row accesses did not share a pointer recurrence, or "
        "-fno-ivopts was ignored\n"
        "enabled:\n${matrix_rows}\nwithout:\n${matrix_rows_indexed}")
endif()
# Doubleword constants take GNU as's `dli` sequences, without a zero high
# word.
function_body("${OUTPUT}.enabled.s" mips_wide_masks wide_masks)
if(NOT wide_masks MATCHES
       "[\t ]addiu[\t ]+([$][a-z0-9]+),[$]zero,-1\n[\t ]+dsrl32[\t ]+[$][a-z0-9]+,[$][a-z0-9]+,0\n" OR
   NOT wide_masks MATCHES
       "[\t ]dsrl[\t ][^\n]*,28\n[\t ]+dsll[\t ][^\n]*,24\n" OR
   wide_masks MATCHES "[\t ]li[\t ][^\n]*,0\n")
    message(FATAL_ERROR
        "MIPS doubleword constants took longer sequences\n${wide_masks}")
endif()
# An inner loop whose first test is constant (0 < 16) rotates in MIR: it
# tests at its latch, where a pointer increment fills the slot, and keeps
# no guard; -fno-tree-loop-rotate keeps the test at its top.
function_body("${OUTPUT}.enabled.s" mips_inner_exit_test inner_exit)
function_body("${OUTPUT}.no_rotation.s" mips_inner_exit_test
              inner_exit_top)
if(NOT inner_exit MATCHES
       "[\t ]bne[\t ][^\n]*\n[\t ]+addiu[\t ]+[$][a-z0-9]+,[$][a-z0-9]+,4\n" OR
   inner_exit MATCHES "[\t ]sltiu[\t ]" OR
   inner_exit_top MATCHES
       "[\t ]bne[\t ][^\n]*\n[\t ]+addiu[\t ]+[$][a-z0-9]+,[$][a-z0-9]+,4\n")
    message(FATAL_ERROR
        "an inner loop with a constant first test did not rotate in MIR, "
        "or -fno-tree-loop-rotate was ignored\n"
        "enabled:\n${inner_exit}\nwithout:\n${inner_exit_top}")
endif()
# An inner loop whose test heads it and does not specialize tests at its
# latch after allocation, where a pointer increment fills the slot, under
# -freorder-blocks.
function_body("${OUTPUT}.enabled.s" mips_inner_exit_count inner_count)
function_body("${OUTPUT}.no_reorder.s" mips_inner_exit_count
              inner_count_unrotated)
if(NOT inner_count MATCHES
       "[\t ]beq[\t ][^\n]*\n[\t ]+addiu[\t ]+[$][a-z0-9]+,[$][a-z0-9]+,4\n" OR
   inner_count_unrotated MATCHES
       "[\t ]beq[\t ][^\n]*\n[\t ]+addiu[\t ]+[$][a-z0-9]+,[$][a-z0-9]+,4\n")
    message(FATAL_ERROR
        "an inner loop did not test at its latch, or -fno-reorder-blocks "
        "was ignored\n"
        "enabled:\n${inner_count}\nwithout:\n${inner_count_unrotated}")
endif()
# R3000 has only ordinary branches. Check that a branch can speculate the
# first operation of its fallthrough and that disabling slots prevents it.
function_body("${OUTPUT}.r3000.s" mips_fallthrough_delay fallthrough_delay)
function_body("${OUTPUT}.r3000_no_delay.s" mips_fallthrough_delay
              fallthrough_delay_empty)
if(NOT fallthrough_delay MATCHES
       "[\t ]and[\t ][^\n]*\n[\t ]+beq[\t ][^\n]*\n[\t ]+li[\t ][^\n]*,0\n" OR
   NOT fallthrough_delay_empty MATCHES
       "[\t ]and[\t ][^\n]*\n[\t ]+beq[\t ][^\n]*\n[\t ]+nop\n")
    message(FATAL_ERROR
        "a branch did not run its fallthrough's first operation in its "
        "delay slot, or -fno-delayed-branch was ignored\n"
        "enabled:\n${fallthrough_delay}\nwithout:\n${fallthrough_delay_empty}")
endif()
# A search bounded by its static array's extent is peeled: seven tests with
# the index between each test's load and its branch. The draw's test loads
# the first word in its slot, from a static object only, and on
# load-interlocked CPUs only; the rotated bit scan tests bit zero with ANDI
# and fills its own branch-likely slot with its first operation.
function_body("${OUTPUT}.enabled.s" mips_static_search static_search)
function_body("${OUTPUT}.no_delay.s" mips_static_search static_search_empty)
function_body("${OUTPUT}.no_extent_bounds.s" mips_static_search
              static_search_loop)
function_body("${OUTPUT}.r3000.s" mips_static_search static_search_r3000)
function_body("${OUTPUT}.enabled.s" mips_pointer_search pointer_search)
# The first load can live on the draw's taken edge, with the other arm
# printed in between that delay slot and the first peeled test.
set(peeled_test "[\t ]li[\t ]+[$][a-z0-9]+,[0-6]\n[\t ]+bnel?[\t ]")
string(REGEX MATCHALL "${peeled_test}" peeled_tests "${static_search}")
list(LENGTH peeled_tests peeled_test_count)
string(REGEX MATCHALL "${peeled_test}" looped_tests "${static_search_loop}")
list(LENGTH looped_tests looped_test_count)
string(REGEX MATCHALL "[\t ]lw[\t ]+[^,]+,(0|4|8|12|16|20|24|28)[(]" static_loads
       "${static_search}")
list(LENGTH static_loads static_load_count)
if(NOT peeled_test_count EQUAL 7 OR NOT looped_test_count EQUAL 0 OR
   NOT static_load_count EQUAL 8 OR
   NOT static_search MATCHES
       "[\t ]and[\t ][^\n]*\n[\t ]+b(eq|ne)l?[\t ][^\n]*\n[\t ]+lw[\t ][^\n]*,0[(]" OR
   static_search_empty MATCHES
       "[\t ]b(eq|ne)l?[\t ][^\n]*\n[\t ]+lw[\t ]" OR
   static_search_r3000 MATCHES
       "[\t ]b(eq|ne)l?[\t ][^\n]*\n[\t ]+lw[\t ]" OR
   pointer_search MATCHES
       "[\t ]b(eq|ne)l?[\t ][^\n]*\n[\t ]+lw[\t ]" OR
   NOT static_search MATCHES
       "[\t ]andi[\t ]+[$][a-z0-9]+,[$][a-z0-9]+,1\n[\t ]+beq[\t ]" OR
   NOT static_search MATCHES
       "[\t ]srlv[\t ][^\n]*\n[\t ]+andi[\t ][^\n]*\n[\t ]+bnel[\t ][^\n]*\n[\t ]+addiu[\t ]")
    message(FATAL_ERROR
        "a static search was not peeled with its index in the tests' slots, "
        "its first load did not fill the draw's slot from the static object "
        "only, or its bit scan did not rotate into a filled self-loop\n"
        "enabled:\n${static_search}\nwithout delay slots:\n"
        "${static_search_empty}\nwithout extent bounds:\n"
        "${static_search_loop}\nR3000:\n${static_search_r3000}\n"
        "pointer:\n${pointer_search}")
endif()
# Under -Oz the row loop steps pointers to the matrix and the vertex and
# tests the vertex pointer against its end; the speed preset does too.
function_body("${OUTPUT}.size.s" mips_size_rows size_rows)
if(size_rows MATCHES "[\t ]sll[\t ]" OR
   NOT size_rows MATCHES "[\t ]addiu[\t ]+[$][a-z0-9]+,[$][a-z0-9]+,16\n" OR
   NOT size_rows MATCHES "[\t ]addiu[\t ]+[$][a-z0-9]+,[$][a-z0-9]+,4\n")
    message(FATAL_ERROR
        "an -Oz row loop did not take pointer recurrences that cost no more "
        "than its scaled indices\n${size_rows}")
endif()
# Under o32 the allocator colors t2 and t3 before preserved registers, and
# keeps every value live across a rotation, whose expansion writes them, out
# of them. A Cross signature with three arguments leaves them free to color.
function_body("${OUTPUT}.enabled.s" mips_scratch_pressure scratch_pressure)
function_body("${OUTPUT}.enabled.s" mips_scratch_rotations scratch_rotations)
function_body("${OUTPUT}.enabled.s" mips_scratch_cross
              scratch_pressure_cross)
string(REGEX MATCHALL "[\t ](sd|sw)[\t ]+[$]s[0-7],[0-9]+[(][$]sp[)]" pressure_saves
       "${scratch_pressure}")
string(REGEX MATCHALL "[\t ](sd|sw)[\t ]+[$]s[0-7],[0-9]+[(][$]sp[)]" rotation_saves
       "${scratch_rotations}")
list(LENGTH pressure_saves pressure_save_count)
list(LENGTH rotation_saves rotation_save_count)
if(NOT scratch_pressure MATCHES "[$]t2[,\n]" OR
   NOT scratch_pressure MATCHES "[$]t3[,\n]" OR
   NOT pressure_save_count LESS rotation_save_count OR
   NOT scratch_pressure_cross MATCHES "[$]t2[,\n]" OR
   NOT scratch_pressure_cross MATCHES "[$]t3[,\n]")
    message(FATAL_ERROR
        "o32 allocation did not color t2 and t3 before preserved registers, "
        "or a rotation clobber or classified Cross palette was incorrect\n"
        "o32:\n${scratch_pressure}\nrotations:\n${scratch_rotations}\n"
        "Cross ABI:\n${scratch_pressure_cross}")
endif()
# Loop constants live at the loop's pressure peak leave it at -Oz without
# another saved register, and a loop with calls keeps a constant in a
# call-preserved register the function saves anyway.
function_body("${OUTPUT}.size.s" mips_range_loop range_loop)
function_body("${OUTPUT}.size_no_licm.s" mips_range_loop range_loop_inside)
function_body("${OUTPUT}.enabled.s" mips_call_constant_loop call_constants)
function_body("${OUTPUT}.no_licm.s" mips_call_constant_loop
              call_constants_inside)
string(REGEX MATCHALL "[\t ](sd|sw)[\t ]+[$]s[0-7],[0-9]+[(][$]sp[)]" range_saves "${range_loop}")
string(REGEX MATCHALL "[\t ](sd|sw)[\t ]+[$]s[0-7],[0-9]+[(][$]sp[)]" call_saves "${call_constants}")
string(REGEX MATCHALL "[\t ](sd|sw)[\t ]+[$]s[0-7],[0-9]+[(][$]sp[)]" call_saves_inside
       "${call_constants_inside}")
list(LENGTH range_saves range_save_count)
list(LENGTH call_saves call_save_count)
list(LENGTH call_saves_inside call_save_count_inside)
# The hoisted constant comes before the loop's first array access in the
# layout; in the loop it comes after it.
string(FIND "${range_loop}" ",2097152\n" range_constant)
string(FIND "${range_loop}" "%lo(mips_range_px)" range_access)
string(FIND "${range_loop_inside}" ",2097152\n" range_constant_inside)
string(FIND "${range_loop_inside}" "%lo(mips_range_px)" range_access_inside)
if(range_constant EQUAL -1 OR NOT range_constant LESS range_access OR
   range_constant_inside LESS range_access_inside OR
   range_save_count GREATER 1 OR
   NOT call_constants MATCHES "[\t ]li[\t ][^\n]*,24\n" OR
   call_constants MATCHES "[\t ]li[\t ][^\n]*,24\n[\t ]+beql?[\t ]" OR
   NOT call_constants_inside MATCHES "[\t ]li[\t ][^\n]*,24\n[\t ]+beql?[\t ]" OR
   NOT call_save_count EQUAL call_save_count_inside)
    message(FATAL_ERROR
        "MIPS loop constants at a pressure peak or in a loop with calls "
        "stayed in the loop or added a saved register, or "
        "-fno-move-loop-invariants was ignored\n"
        "size:\n${range_loop}\nwithout:\n${range_loop_inside}\n"
        "calls:\n${call_constants}\nwithout:\n${call_constants_inside}")
endif()
# A truncation that only stores read shares its source's register.
function_body("${OUTPUT}.enabled.s" mips_truncated_store truncated_store)
if(NOT truncated_store MATCHES "[\t ]sh[\t ]" OR
   truncated_store MATCHES "[\t ]move[^\n]*\n[\t ]+sh[\t ]")
    message(FATAL_ERROR
        "a halfword store copied its live source first\n${truncated_store}")
endif()
# Without branch-likely forms (R3000), an ordinary branch runs a one-operation
# arm in its delay slot when its other edge does not read the result.
function_body("${OUTPUT}.r3000.s" mips_ring_step ring_step_r3000)
function_body("${OUTPUT}.no_delay.s" mips_ring_step ring_step_unfilled)
if(NOT ring_step_r3000 MATCHES "[\t ]bne[\t ][^\n]*\n[\t ]+addiu[\t ][^\n]*,-1\n" OR
   ring_step_r3000 MATCHES "[\t ]b[a-z]+l[\t ]" OR
   ring_step_unfilled MATCHES "[\t ]bne[\t ][^\n]*\n[\t ]+addiu[\t ][^\n]*,-1\n")
    message(FATAL_ERROR
        "an R3000 branch did not run its taken arm in its delay slot, or "
        "-fno-delayed-branch was ignored\n"
        "r3000:\n${ring_step_r3000}\nwithout:\n${ring_step_unfilled}")
endif()
# A speed goal's load-latency schedule moves arithmetic past a store, and a
# load of another object too, while a load through a pointer that may
# address the stored bytes keeps its place after the store; size goals and
# -fno-schedule-insns keep every load behind the store, which the order of
# the final instructions does too. Without -fstrict-aliasing a u16 and a
# u32 pointer may address the same bytes; with it, the load of the other
# type moves before the store.
compile_variant(no_strict_aliasing -fno-strict-aliasing)
function_body("${OUTPUT}.enabled.s" release_slot latency_release)
function_body("${OUTPUT}.no_schedule.s" release_slot latency_release_plain)
function_body("${OUTPUT}.size.s" release_slot latency_release_size)
function_body("${OUTPUT}.no_strict_aliasing.s" release_slot_shared latency_release_shared)
function_body("${OUTPUT}.enabled.s" release_slot_shared latency_release_typed)
if(NOT latency_release MATCHES "\taddiu\t[^\n]*,-1\n(\t[^\n]*\n)*\tsw\t" OR
   NOT latency_release MATCHES
       "\tlhu\t[^\n]*\n(\t[^\n]*\n)*\tlhu\t[^\n]*\n(\t[^\n]*\n)*\tsw\t" OR
   NOT latency_release_plain MATCHES "\tsw\t[^\n]*\n(\t[^\n]*\n)*\tlhu\t" OR
   NOT latency_release_size MATCHES "\tsw\t[^\n]*\n(\t[^\n]*\n)*\tlhu\t" OR
   NOT latency_release_shared MATCHES "\tsw\t[^\n]*\n(\t[^\n]*\n)*\tlhu\t" OR
   latency_release_typed MATCHES "\tsw\t[^\n]*\n(\t[^\n]*\n)*\tlhu\t")
    message(FATAL_ERROR
        "the speed schedule did not move arithmetic and a disjoint load past "
        "a store, moved a load that may overlap it, or a size goal or "
        "-fno-schedule-insns moved them\n"
        "O2:\n${latency_release}\nno schedule:\n${latency_release_plain}\n"
        "Oz:\n${latency_release_size}\nshared:\n${latency_release_shared}\n"
        "typed:\n${latency_release_typed}")
endif()
# Size goals rotate a loop whose first test folds; -Os spends its growth
# on a pointer for the table, -fsize-loop-growth=0 does not.
compile_variant(size_speed -Os)
compile_variant(size_speed_no_growth -Os -fsize-loop-growth=0)
compile_size_variant(size_no_rotation -fno-tree-loop-rotate)
function_body("${OUTPUT}.size.s" size_skip_sum size_skip)
function_body("${OUTPUT}.size_no_rotation.s" size_skip_sum size_skip_top)
function_body("${OUTPUT}.size_speed.s" size_skip_sum size_skip_os)
function_body("${OUTPUT}.size_speed_no_growth.s" size_skip_sum
              size_skip_os_indexed)
if(size_skip MATCHES "[\t ]b[\t ]" OR
   NOT size_skip_top MATCHES "[\t ]b[\t ]" OR
   size_skip_os MATCHES "[\t ]sll[\t ]" OR
   NOT size_skip_os_indexed MATCHES "[\t ]sll[\t ]")
    message(FATAL_ERROR
        "a size goal did not rotate a loop whose first test folds, "
        "-fno-tree-loop-rotate was ignored, or -Os did not spend its growth "
        "on a pointer\nOz:\n${size_skip}\nno rotation:\n${size_skip_top}\n"
        "Os:\n${size_skip_os}\nno growth:\n${size_skip_os_indexed}")
endif()
# Floating constants that only stores read, zeros, and a load that is only
# reinterpreted use general registers; -fno-machine-combine keeps the FPU.
function_body("${OUTPUT}.enabled.s" store_values store_values_general)
function_body("${OUTPUT}.no_machine_combine.s" store_values store_values_fpu)
if(store_values_general MATCHES "[\t ](mtc1|mfc1|swc1|lwc1)[\t ]" OR
   NOT store_values_general MATCHES "[\t ]sw[\t ]+\\$zero," OR
   NOT store_values_fpu MATCHES "[\t ]swc1[\t ]" OR
   NOT store_values_fpu MATCHES "[\t ]mfc1[\t ]")
    message(FATAL_ERROR
        "floating constants, zeros, or reinterpreted loads did not use "
        "general registers, or -fno-machine-combine was ignored\n"
        "O2:\n${store_values_general}\n"
        "no machine combine:\n${store_values_fpu}")
endif()
# At a size goal, floating constants that only one PHI reads merge as bits
# in a general register with one transfer; speed goals and
# -fno-machine-combine keep the floating constants and copy them on the
# edges.
function_body("${OUTPUT}.size.s" phi_constants phi_constants_size)
function_body("${OUTPUT}.size_no_machine_combine.s" phi_constants
              phi_constants_size_fpu)
function_body("${OUTPUT}.enabled.s" phi_constants phi_constants_speed)
string(REGEX MATCHALL "[\t ]mtc1[\t ]" phi_constants_transfers
       "${phi_constants_size}")
list(LENGTH phi_constants_transfers phi_constants_transfer_count)
if(phi_constants_size MATCHES "[\t ]mov[.]s[\t ]" OR
   NOT phi_constants_transfer_count EQUAL 1 OR
   NOT phi_constants_size_fpu MATCHES "[\t ]mov[.]s[\t ]" OR
   NOT phi_constants_speed MATCHES "[\t ]mov[.]s[\t ]")
    message(FATAL_ERROR
        "a size goal did not merge floating constants as bits, or a speed "
        "goal or -fno-machine-combine did\nOz:\n${phi_constants_size}\n"
        "Oz without machine combine:\n${phi_constants_size_fpu}\n"
        "O2:\n${phi_constants_speed}")
endif()
# The loop's header only tests and its latch's increment feeds the latch's
# branch, so the latch computes the body's first operation, the table
# index's shift, for the next pass in that branch's delay slot.
function_body("${OUTPUT}.size_no_delay.s" size_skip_sum size_skip_no_delay)
if(NOT size_skip MATCHES "[\t ]bne[\t ][^\n]*\n[\t ]+sll[\t ]" OR
   size_skip_no_delay MATCHES "[\t ]bne[\t ][^\n]*\n[\t ]+sll[\t ]")
    message(FATAL_ERROR
        "the latch did not carry the body's first operation into its delay "
        "slot, or -fno-delayed-branch did\nOz:\n${size_skip}\n"
        "no delay slots:\n${size_skip_no_delay}")
endif()
# A speed goal hoists the loop's multiplier constants into the headroom as
# well, since the preserved registers they cost are repaid; a size goal and
# -fno-move-loop-invariants keep them in the loop.
function_body("${OUTPUT}.enabled.s" headroom_loop headroom_speed)
function_body("${OUTPUT}.no_licm.s" headroom_loop headroom_no_licm)
function_body("${OUTPUT}.size.s" headroom_loop headroom_size)
foreach(variant speed no_licm size)
    string(FIND "${headroom_${variant}}" ",65208\n" headroom_constant_${variant})
    string(FIND "${headroom_${variant}}" "%lo(mips_headroom_vx)"
           headroom_access_${variant})
endforeach()
if(headroom_constant_speed EQUAL -1 OR
   NOT headroom_constant_speed LESS headroom_access_speed OR
   headroom_constant_no_licm LESS headroom_access_no_licm OR
   headroom_constant_size LESS headroom_access_size)
    message(FATAL_ERROR
        "a speed goal did not hoist a loop constant into the headroom, or "
        "a size goal or -fno-move-loop-invariants did\n"
        "O2:\n${headroom_speed}\nno LICM:\n${headroom_no_licm}\n"
        "Oz:\n${headroom_size}")
endif()
# Under -mfix4300, other ready work separates consecutive floating
# multiplies, which turning off both schedulers leaves to a NOP; the loop
# branch of a multiply chain runs the load that leads its target in its
# branch-likely slot, which -fno-delayed-branch leaves empty.
compile_variant(fix4300_no_delay -mfix4300 -fno-delayed-branch)
function_body("${OUTPUT}.fix4300.s" fix4300_pair fix_pair)
function_body("${OUTPUT}.fix4300_no_schedule.s" fix4300_pair fix_pair_plain)
function_body("${OUTPUT}.fix4300.s" fix4300_chain fix_chain)
function_body("${OUTPUT}.fix4300_no_delay.s" fix4300_chain fix_chain_plain)
set(fix_adjacent "mul[.]d[^\n]*\n[\t ]+nop\n[\t ]+mul[.]d")
set(fix_led "[\t ]bnel[\t ][^\n]*\n[\t ]+ldc1[\t ]")
if(fix_pair MATCHES "${fix_adjacent}" OR
   NOT fix_pair_plain MATCHES "${fix_adjacent}" OR
   NOT fix_chain MATCHES "${fix_led}" OR
   fix_chain_plain MATCHES "${fix_led}")
    message(FATAL_ERROR
        "-mfix4300 multiplies were not separated by other work, a loop "
        "branch did not run its target's load in its slot, or "
        "a scheduling or delay-slot switch was ignored\n"
        "pair:\n${fix_pair}\npair unscheduled:\n${fix_pair_plain}\n"
        "chain:\n${fix_chain}\nchain without slots:\n${fix_chain_plain}")
endif()
# A comparison chain's branch runs the next arm's first operation, the
# shift, in its delay slot: its result takes a register that no value live
# on the taken edge holds. -fno-delayed-branch leaves the slot empty.
function_body("${OUTPUT}.enabled.s" classify_chain classify_slots)
function_body("${OUTPUT}.no_delay.s" classify_chain classify_unfilled)
set(classify_speculated "[\t ]bne[\t ][^\n]*\n[\t ]+sll[\t ]")
if(NOT classify_slots MATCHES "${classify_speculated}" OR
   classify_unfilled MATCHES "${classify_speculated}")
    message(FATAL_ERROR
        "a comparison chain's branch did not run the next arm's shift in "
        "its delay slot, or -fno-delayed-branch did\n"
        "O2:\n${classify_slots}\nno delay slots:\n${classify_unfilled}")
endif()
# A counter that only counts passes counts down to zero; -fno-ivopts keeps
# it counting up to its bound.
function_body("${OUTPUT}.enabled.s" mips_count_down count_down)
function_body("${OUTPUT}.no_ivopts.s" mips_count_down count_up)
set(count_down_test
    "addiu[\t ]+\\$[a-z0-9]+,\\$[a-z0-9]+,-1\n[\t ]+bnel?[\t ]+\\$[a-z0-9]+,\\$zero,")
if(NOT count_down MATCHES "${count_down_test}" OR
   count_up MATCHES "${count_down_test}")
    message(FATAL_ERROR
        "a pass counter did not count down to zero, or -fno-ivopts did\n"
        "O2:\n${count_down}\nno IVOPTs:\n${count_up}")
endif()
# A top-tested search that no block can host moves its test after the block
# that enters the loop: the latch tests at the bottom, so the loop branch's
# target begins with the copied test. -fno-reorder-blocks keeps the test in
# the header.
function_body("${OUTPUT}.enabled.s" mips_linear_find linear_rotated)
function_body("${OUTPUT}.no_reorder.s" mips_linear_find linear_unrotated)
foreach(variant rotated unrotated)
    string(REGEX MATCH
           "bnel[\t ]+\\$at,\\$zero,(\\.Lcross[.]mips[.][0-9_]+[.][a-z]+[.][0-9]+)\n"
           linear_branch "${linear_${variant}}")
    set(linear_target_${variant} "${CMAKE_MATCH_1}")
    string(FIND "${linear_${variant}}" "${linear_target_${variant}}:\n\tbeq\t"
           linear_tested_${variant})
endforeach()
if(linear_target_rotated STREQUAL "" OR linear_tested_rotated EQUAL -1 OR
   NOT linear_tested_unrotated EQUAL -1)
    message(FATAL_ERROR
        "a top-tested search without a host block did not test at its "
        "latch, or -fno-reorder-blocks did\n"
        "O2:\n${linear_rotated}\nno reordering:\n${linear_unrotated}")
endif()
# At -Oz the word search's latch runs in its header's branch-likely slot,
# and the block that enters the search falls into the header instead of
# jumping to it. The loop's constants take t0 to t3 and leave the loop;
# -fno-move-loop-invariants keeps the mask in it.
function_body("${OUTPUT}.size.s" mips_slot_cycle slot_cycle)
function_body("${OUTPUT}.size_no_licm.s" mips_slot_cycle slot_cycle_no_licm)
string(REGEX MATCH
       "lw[\t ][^\n]*\n[\t ]+beql[\t ]+\\$[a-z0-9]+,\\$[a-z0-9]+,(\\.Lcross[.]mips[.][0-9_]+[.]bb[.][0-9]+)\n"
       slot_search "${slot_cycle}")
set(slot_header "${CMAKE_MATCH_1}")
string(FIND "${slot_cycle}" "\tb\t${slot_header}\n" slot_header_jump)
string(FIND "${slot_cycle}" "\tmult\t" slot_loop)
string(FIND "${slot_cycle}" ",196608\n" slot_mask)
string(REGEX MATCH "\\$t[01][,\n]" slot_low "${slot_cycle}")
string(FIND "${slot_cycle_no_licm}" "\tmflo\t" slot_loop_no_licm)
string(FIND "${slot_cycle_no_licm}" ",196608\n" slot_mask_no_licm)
if(slot_header STREQUAL "" OR NOT slot_header_jump EQUAL -1 OR
   slot_mask EQUAL -1 OR NOT slot_mask LESS slot_loop OR
   slot_low STREQUAL "" OR
   slot_mask_no_licm LESS slot_loop_no_licm)
    message(FATAL_ERROR
        "at -Oz the block entering the word search jumped to its header, "
        "or the loop's mask stayed in the loop without t0 to t3, or "
        "-fno-move-loop-invariants hoisted it\n"
        "Oz:\n${slot_cycle}\nno LICM:\n${slot_cycle_no_licm}")
endif()
# Without branch-likely forms (R3000), a test whose fallthrough block starts
# with a load, which a MIPS I slot cannot take, runs that block's next
# operation, the index shift, in its slot.
function_body("${OUTPUT}.size_r3000.s" mips_inner_conditional_load inner_exit_r3000)
if(NOT inner_exit_r3000 MATCHES "[\t ]beq[\t ][^\n]*\n[\t ]+sll[\t ]")
    message(FATAL_ERROR
        "an R3000 test did not lend its fallthrough block's shift to its "
        "slot\n${inner_exit_r3000}")
endif()
# A loop over 40-byte records steps a pointer by one, two or four records,
# with the members at displacements and no multiply. Without -fivopts the
# scaled index takes shifts and additions. Disabling -ftree-slsr as well
# leaves a multiply.
function_body("${OUTPUT}.record.s" mips_record_sum record_sum)
function_body("${OUTPUT}.record_no_iv.s" mips_record_sum record_sum_indexed)
function_body("${OUTPUT}.record_no_iv_slsr.s" mips_record_sum
              record_sum_multiplied)
set(record_step "[\t ]addiu[\t ]+\\$[a-z0-9]+,\\$[a-z0-9]+,(40|80|160)\n")
if(NOT record_sum MATCHES "${record_step}" OR
   NOT record_sum MATCHES "[\t ]lwc1[\t ][^\n]*,8\\(" OR
   record_sum MATCHES "[\t ]multu?[\t ]" OR
   record_sum_indexed MATCHES "${record_step}" OR
   record_sum_indexed MATCHES "[\t ]multu?[\t ]" OR
   NOT record_sum_indexed MATCHES "[\t ]sll[\t ][^\n]*,5\n" OR
   NOT record_sum_multiplied MATCHES "[\t ]multu[\t ]")
    message(FATAL_ERROR
        "a MIPS record loop did not step a pointer by the record without a "
        "multiply, or -fno-ivopts or -fno-tree-slsr was ignored\n"
        "O2:\n${record_sum}\nno IVOPTs:\n${record_sum_indexed}\n"
        "no IVOPTs or SLSR:\n${record_sum_multiplied}")
endif()
# velocity[1], 4 bytes into a member 20 bytes into a record, is one
# displacement; -fno-combine-addresses keeps the member's address.
function_body("${OUTPUT}.record.s" mips_record_members record_members)
function_body("${OUTPUT}.record_no_address_combine.s" mips_record_members
              record_members_uncombined)
if(NOT record_members MATCHES "[\t ]lwc1[\t ][^\n]*,24\\(" OR
   record_members MATCHES "[\t ]addiu[\t ][^\n]*,20\n" OR
   record_members_uncombined MATCHES "[\t ]lwc1[\t ][^\n]*,24\\(")
    message(FATAL_ERROR
        "a MIPS member of a member did not take one displacement, or "
        "-fno-combine-addresses was ignored\n"
        "O2:\n${record_members}\nno address combining:\n"
        "${record_members_uncombined}")
endif()
# The loop, or its peeled copies, store into the result memory, without a
# frame copy of the record and its sixteen word loads at the return: only
# the result address passes through the frame.
function_body("${OUTPUT}.record.s" mips_record_reversed record_result)
string(REGEX MATCHALL "\t(lw|sw)\t[^\n]*[(][$]sp[)]" record_result_accesses
       "${record_result}")
list(LENGTH record_result_accesses record_result_count)
if(record_result_count GREATER 3)
    message(FATAL_ERROR
        "a MIPS record result filled by a loop was copied at the return\n"
        "${record_result}")
endif()
# Where the multiplier and divider do not hold the pipeline (MIPS32r2's
# generic costs), independent work runs between MULTU or DIVU and the MFHI
# or MFLO that waits for it, the digit loop's latch test among it as its
# own SLTIU; -fno-schedule-insns leaves each read right after its start.
foreach(variant "pipelined" "pipelined_no_schedule;-fno-schedule-insns;-fno-schedule-insns2")
    list(POP_FRONT variant variant_name)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-peel-loops -target mips-unknown-elf -mabi=o32
                -march=mips32r2 ${variant} "${SOURCE}" -o "${OUTPUT}.${variant_name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR
            "${variant_name} MIPS32r2 compilation failed\n${stdout}\n${stderr}")
    endif()
endforeach()
function_body("${OUTPUT}.pipelined.s" mips_digit_wait digit_wait)
function_body("${OUTPUT}.pipelined_no_schedule.s" mips_digit_wait
              digit_wait_unscheduled)
if(NOT digit_wait MATCHES
       "\tmultu\t[^\n]*\n(\t[a-z]+\t[^\n]*\n)*\tsltiu\t[$][a-z0-9]+,[^\n]*,1000\n(\t[a-z]+\t[^\n]*\n)*\tmfhi\t" OR
   NOT digit_wait_unscheduled MATCHES "\tmultu\t[^\n]*\n\tmfhi\t")
    message(FATAL_ERROR
        "the digit loop's test did not run while its multiply-high waited, "
        "or -fno-schedule-insns was ignored\n"
        "scheduled:\n${digit_wait}\nunscheduled:\n${digit_wait_unscheduled}")
endif()
function_body("${OUTPUT}.pipelined.s" mips_division_wait division_wait)
function_body("${OUTPUT}.pipelined_no_schedule.s" mips_division_wait
              division_wait_unscheduled)
if(division_wait MATCHES "\tdivu\t[^\n]*\n\tmflo\t" OR
   NOT division_wait_unscheduled MATCHES "\tdivu\t[^\n]*\n\tmflo\t")
    message(FATAL_ERROR
        "independent work did not run while a division waited, or "
        "-fno-schedule-insns was ignored\n"
        "scheduled:\n${division_wait}\nunscheduled:\n${division_wait_unscheduled}")
endif()

function_body("${OUTPUT}.enabled.s" mips_scratch_call_pair scratch_pair_body)
foreach(scratch t0 t1 t2 t3)
    if(NOT scratch_pair_body MATCHES "[$]${scratch}[,\n]")
        message(FATAL_ERROR "two-argument Cross call prevented ${scratch} coloring\n${scratch_pair_body}")
    endif()
endforeach()
# An indexed address of scale one is a single add, so the VR4300's
# two-cycle load from it issues before the mask that fills its delay.
function_body("${OUTPUT}.enabled.s" mips_index_delay index_delay)
if(NOT index_delay MATCHES
       "[\t ]addu[\t ]+([$][a-z0-9]+),[^\n]*\n[\t ]+lw[\t ]+([$][a-z0-9]+),0[(]([$][a-z0-9]+)[)]\n([^\n]*)\n" OR
   NOT CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_3)
    message(FATAL_ERROR
        "a load from a scale-one indexed address did not follow its add\n"
        "${index_delay}")
endif()
string(FIND "${CMAKE_MATCH_4}" "${CMAKE_MATCH_2}" index_delay_reader)
if(NOT index_delay_reader EQUAL -1)
    message(FATAL_ERROR
        "the reader of a load from a scale-one indexed address waited for "
        "it while independent work could run\n${index_delay}")
endif()
