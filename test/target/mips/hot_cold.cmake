# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# hot_cold.x under -freorder-blocks-and-partition, which -O2 enables, on the
# VR4300 (o32), x86-64, and AArch64. With hot_cold.prof each function with a
# rare path has a cold part: a local function NAME.cold with a size, in
# .text.unlikely.NAME under -ffunction-sections and in .text.unlikely
# without, and cold_table's jump table names cases of both parts. Without a
# profile, under -Os, and with -fno-reorder-blocks-and-partition no function
# has one, and without a profile the code does not change with the option.
# With -funwind-tables each part has an FDE, and with -g each split function
# has DW_AT_ranges and every part rows in the line table. On the VR4300 a
# likely branch reaches cold_likely's rare arm without the profile.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE PROFILE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
find_program(LLVM_DWARFDUMP NAMES llvm-dwarfdump REQUIRED)
find_program(LLVM_READELF NAMES llvm-readelf REQUIRED)

function(compile name)
    execute_process(
        COMMAND "${CC}" ${target_flags} -fno-eval-calls ${ARGN} "${SOURCE}"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${target} ${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(tool result)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE status OUTPUT_VARIABLE stdout
                    ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${ARGN} failed\n${stderr}")
    endif()
    set(${result} "${stdout}" PARENT_SCOPE)
endfunction()

# Compiles SOURCE for the current target with the profile TEXT under
# -Werror; sets `assembly` and `notes`.
function(profiled name source text)
    file(WRITE "${out}.${name}.prof" "${text}")
    execute_process(
        COMMAND "${CC}" ${target_flags} -fno-eval-calls -S -O2 -Werror
                ${ARGN} "-fprofile-sample-use=${out}.${name}.prof" -o "${out}.${name}.s" "${source}"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${target} ${name} compilation failed\n${stdout}\n${stderr}")
    endif()
    file(READ "${out}.${name}.s" assembly)
    set(assembly "${assembly}" PARENT_SCOPE)
    set(notes "${stderr}" PARENT_SCOPE)
endfunction()

set(split cold_returns cold_calls cold_loops cold_frame cold_likely cold_table cold_entry cold_head)
set(profile "-fprofile-sample-use=${PROFILE}")

set(configs_mips "vr4300|-mprofile=vr4300-o32")
set(configs_x86_64 "x86_64|-target\;x86_64-unknown-linux-gnu")
set(configs_aarch64 "aarch64|-target\;aarch64-none-elf")
foreach(config IN LISTS configs_${TEST_ARCH})
    string(REPLACE "|" ";" target_flags "${config}")
    list(GET target_flags 0 target)
    list(REMOVE_AT target_flags 0)
    set(out "${OUTPUT}.${target}")

    compile(split -S -O2 -ffunction-sections ${profile} -o "${out}.split.s")
    file(READ "${out}.split.s" assembly)
    if(target STREQUAL "vr4300")
        string(REGEX MATCH "\ncold_returns:\n[^;]*[.]end cold_returns" hot "${assembly}")
        if(NOT hot MATCHES "\tj\t([^\n]+)\n\tsll\t")
            message(FATAL_ERROR "VR4300 jump did not take the cold calculation\n${hot}")
        endif()
        set(resume "${CMAKE_MATCH_1}")
        string(FIND "${assembly}" "\n${resume}:\n\taddu\t" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "VR4300 jump did not resume after the shifted word")
        endif()
        string(REGEX MATCH "\ncold_head:\n[^;]*[.]end cold_head" hot "${assembly}")
        if(NOT hot MATCHES "\tbnel\t[^\n]+\n\tlw\t")
            message(FATAL_ERROR "VR4300 hot load missed its taken slot\n${hot}")
        endif()
    endif()
    if(NOT assembly MATCHES "\\.pushsection \\.debug_cross_block_profile,\"e\",@progbits" OR
       NOT assembly MATCHES "\\.[48]byte \\.L[^\n]+\\.profile\\.cold\n")
        message(FATAL_ERROR "${target}: missing excluded block profile for cold code")
    endif()
    foreach(function IN LISTS split)
        foreach(text "\n.section \".text.unlikely.${function}\",\"ax\",@progbits\n"
                     "\n.type ${function}.cold,@function\n" "\n${function}.cold:\n"
                     "\n.size ${function}.cold,")
            string(FIND "${assembly}" "${text}" at)
            if(at EQUAL -1)
                message(FATAL_ERROR "${target}: ${function} has no cold part: no '${text}'\n${assembly}")
            endif()
        endforeach()
    endforeach()
    if(assembly MATCHES "\\.globl [a-z_]+\\.cold\n" OR assembly MATCHES "\nnote\\.cold:")
        message(FATAL_ERROR "${target}: a cold part is global, or note, which always runs, has one\n${assembly}")
    endif()
    # The table's entries name labels of both parts.
    string(FIND "${assembly}" "\ncold_table.cold:\n" cold_start)
    string(REGEX MATCHALL "\t\\.(word|long|quad) \\.L[^-\n]+" entries "${assembly}")
    set(parts)
    foreach(entry IN LISTS entries)
        string(REGEX REPLACE "\t\\.(word|long|quad) " "" label "${entry}")
        string(FIND "${assembly}" "\n${label}:\n" at)
        if(at GREATER cold_start)
            list(APPEND parts cold)
        elseif(NOT at EQUAL -1)
            list(APPEND parts hot)
        endif()
    endforeach()
    if(NOT "cold" IN_LIST parts OR NOT "hot" IN_LIST parts)
        message(FATAL_ERROR "${target}: cold_table's jump table does not reach both parts: ${parts}\n${assembly}")
    endif()

    compile(shared -S -O2 ${profile} -o "${out}.shared.s")
    file(READ "${out}.shared.s" assembly)
    if(NOT assembly MATCHES "\n\\.section \"\\.text\\.unlikely\",\"ax\",@progbits\n")
        message(FATAL_ERROR "${target}: without -ffunction-sections cold parts are not in .text.unlikely\n${assembly}")
    endif()

    foreach(variant "none|-O2" "option|-O2;-fno-reorder-blocks-and-partition;${profile}"
                    "size|-Os;${profile}")
        string(REPLACE "|" ";" fields "${variant}")
        list(GET fields 0 name)
        list(REMOVE_AT fields 0)
        compile(${name} -S ${fields} -o "${out}.${name}.s")
        file(READ "${out}.${name}.s" assembly)
        if(assembly MATCHES "\\.cold")
            message(FATAL_ERROR "${target} ${name}: a function has a cold part\n${assembly}")
        endif()
        if(name STREQUAL "none" AND assembly MATCHES "debug_cross_block_profile")
            message(FATAL_ERROR "${target}: emitted block weights without a sample profile")
        endif()
    endforeach()
    # cold_likely has one inferred execution on the cold arm. An actual
    # observation of one execution is evidence and keeps that arm hot.
    set(observed "${out}.observed.prof")
    file(WRITE "${observed}"
        "cold_likely:4000000:2000000\n 0: 2000000\n 2: 2000000\n 3: 1999999\n 5: 1\n 6: 1\n")
    compile(observed -S -O2 "-fprofile-sample-use=${observed}" -o "${out}.observed.s")
    file(READ "${out}.observed.s" assembly)
    if(assembly MATCHES "\ncold_likely\\.cold:")
        message(FATAL_ERROR "${target}: cold_likely moved a directly sampled arm")
    endif()
    set(sparse "${out}.sparse.prof")
    file(WRITE "${sparse}" "cold_likely:4000:2000\n 0: 2000\n 2: 2000\n 3: 1999\n")
    compile(sparse -S -O2 "-fprofile-sample-use=${sparse}" -o "${out}.sparse.s")
    file(READ "${out}.sparse.s" assembly)
    if(assembly MATCHES "\ncold_likely\\.cold:")
        message(FATAL_ERROR "${target}: cold_likely moved an arm with a measurable residual")
    endif()
    set(old "cold_loops:400:100\n 0: 100\n 1: 100\n 3: 0\n 8: 100\n 9: 100\n")
    profiled(stale "${SOURCE}" "${old}")
    if(NOT notes MATCHES "note: stale sample record for cold_loops ignored" OR
       assembly MATCHES "\ncold_loops\\.cold:")
        message(FATAL_ERROR "${target}: cold_loops used a stale record\n${notes}\n${assembly}")
    endif()
    set(ignored "${assembly}")
    profiled(quiet "${SOURCE}" "${old}" -Wno-profile-mismatch)
    if(notes MATCHES "stale" OR NOT assembly STREQUAL ignored)
        message(FATAL_ERROR "${target}: disabling the note changed code\n${notes}")
    endif()
    profiled(outlier "${SOURCE}"
        "cold_loops:400:100\n 0: 100\n 1: 100\n 2: 100\n 3: 0\n 5: 100\n 9: 100\n")
    if(notes MATCHES "stale" OR NOT assembly MATCHES "\ncold_loops\\.cold:")
        message(FATAL_ERROR "${target}: cold_loops dropped a record with one outlier\n${notes}")
    endif()
    # The scope's opening brace (offset 1) only ends a slot's lifetime.
    # Counting it as code would give three matches out of five.
    file(WRITE "${out}.rotate.x" [=[
global u32 digest;
global void rotate(u32 word, u32 times)
{
    u32 acc;
    acc = 1u32;
    while (times != 0u32) {
        acc ^= word;
        word = (word << 5) | (word >> 27);
        --times;
    }
    digest = acc;
}
]=])
    profiled(rotate "${out}.rotate.x"
        "rotate:500:100\n 0: 100\n 1: 100\n 3: 100\n 9: 100\n 14: 100\n 16: 100\n")
    if(NOT notes MATCHES "note: stale sample record for rotate ignored" OR
       assembly MATCHES "\nrotate\\.cold:")
        message(FATAL_ERROR "${target}: counted a lifetime marker as code\n${notes}")
    endif()

    compile(none-off -S -O2 -fno-reorder-blocks-and-partition -o "${out}.none-off.s")
    file(READ "${out}.none.s" with)
    file(READ "${out}.none-off.s" without)
    if(NOT with STREQUAL without)
        message(FATAL_ERROR "${target}: without a profile the option changes the code")
    endif()
    if(target STREQUAL "vr4300")
        string(FIND "${with}" "\ncold_likely:" start)
        string(SUBSTRING "${with}" ${start} -1 body)
        string(FIND "${body}" "\n.size cold_likely," end)
        string(SUBSTRING "${body}" 0 ${end} body)
        if(NOT body MATCHES "\n\t(beq|bne|beqz|bnez)l\t")
            message(FATAL_ERROR "cold_likely takes no likely branch without the profile\n${body}")
        endif()
    endif()

    # Each part has an FDE: eleven functions and eight cold parts.
    compile(unwind -c -O2 -funwind-tables -ffunction-sections ${profile} -o "${out}.unwind.o")
    tool(sections "${LLVM_READELF}" -SW "${out}.unwind.o")
    if(NOT sections MATCHES "\\.debug_cross_block_profile [^\n]* E +0 +0 +[48]")
        message(FATAL_ERROR "${target}: missing excluded block-profile section\n${sections}")
    endif()
    tool(frames "${LLVM_DWARFDUMP}" --eh-frame "${out}.unwind.o")
    string(REGEX MATCHALL "\n[0-9a-f]+ [0-9a-f]+ [0-9a-f]+ FDE " fdes "${frames}")
    list(LENGTH fdes count)
    if(NOT count EQUAL 19)
        message(FATAL_ERROR "${target}: ${count} FDEs, not 19\n${frames}")
    endif()
    tool(symbols "${LLVM_READELF}" -s "${out}.unwind.o")
    foreach(function IN LISTS split)
        if(NOT symbols MATCHES " [1-9][0-9]* FUNC +LOCAL +DEFAULT +[0-9]+ ${function}\\.cold\n")
            message(FATAL_ERROR "${target}: ${function}.cold is not a local function with a size\n${symbols}")
        endif()
    endforeach()

    compile(debug -c -O2 -g -ffunction-sections ${profile} -o "${out}.debug.o")
    tool(info "${LLVM_DWARFDUMP}" --debug-info "${out}.debug.o")
    foreach(function IN LISTS split)
        string(FIND "${info}" "DW_AT_name\t(\"${function}\")" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "${target}: no DIE names ${function}\n${info}")
        endif()
        string(SUBSTRING "${info}" 0 ${at} before)
        string(FIND "${before}" "DW_TAG_subprogram" die REVERSE)
        string(SUBSTRING "${before}" ${die} -1 attributes)
        if(NOT attributes MATCHES "DW_AT_ranges")
            message(FATAL_ERROR "${target}: ${function} has no DW_AT_ranges\n${attributes}")
        endif()
    endforeach()
    tool(lines "${LLVM_DWARFDUMP}" --debug-line "${out}.debug.o")
    string(REGEX MATCHALL "end_sequence" sequences "${lines}")
    list(LENGTH sequences count)
    if(count LESS 19)
        message(FATAL_ERROR "${target}: ${count} line sequences, not one for each of 19 parts\n${lines}")
    endif()
endforeach()
