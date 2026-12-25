# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Inlining under -fprofile-sample-use (inline_profile.prof) on x86-64, MIPS
# o32 and n64, and AArch64: calls that the profile shows hot inline within
# -finline-hot-limit wherever they are, also inside the code of a call that
# the profiled program inlined (its nested record) or did not (the callee's
# own record, scaled to the call); a call that its line's call targets
# give few calls keeps the static rules (with -finline-cold-ws-permille, it
# stays when it would grow its caller), a call that never ran stays
# unless it shrinks the code; code inlined where the profiled program kept
# a call counts by the callee's record, and a call kept where it inlined
# one by the inlined call's entries, so hot/cold splitting leaves both in
# place. Without the profile, with -finline-hot-limit=0, and at
# -Os, which sets no hot limit, hot calls keep the static rules. The static
# limits are small here, and no budget ranks the calls.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE PROFILE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

# The body of `symbol` in `assembly`, with its cold part if it has one.
function(body assembly symbol result)
    set(text "")
    foreach(part "${symbol}" "${symbol}.cold")
        string(FIND "${assembly}" "\n${part}:" start)
        if(start EQUAL -1)
            continue()
        endif()
        string(SUBSTRING "${assembly}" ${start} -1 tail)
        string(FIND "${tail}" ".size ${part}," length)
        string(SUBSTRING "${tail}" 0 ${length} part_body)
        string(APPEND text "${part_body}")
    endforeach()
    if(text STREQUAL "")
        message(FATAL_ERROR "no ${symbol}\n${assembly}")
    endif()
    set(${result} "${text}" PARENT_SCOPE)
endfunction()

# CALLS lists caller:callee pairs that must stay calls, INLINED those that
# must not.
function(check label call_pattern)
    cmake_parse_arguments(CHECK "" "" "FLAGS;CALLS;INLINED;WHOLE" ${ARGN})
    set(assembly_file "${OUTPUT}.${label}.s")
    execute_process(COMMAND "${CC}" -S -fno-eval-calls ${CHECK_FLAGS} "${SOURCE}"
                            -o "${assembly_file}"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed\n${stdout}\n${stderr}")
    endif()
    file(READ "${assembly_file}" assembly)
    foreach(kept IN ITEMS ${CHECK_CALLS} ${CHECK_INLINED})
        string(REPLACE ":" ";" pair "${kept}")
        list(GET pair 0 caller)
        list(GET pair 1 callee)
        body("${assembly}" ${caller} text)
        set(found FALSE)
        if(text MATCHES "\n\t(${call_pattern})[ \t]+${callee}(@[A-Za-z]+)?\n")
            set(found TRUE)
        endif()
        if(kept IN_LIST CHECK_CALLS AND NOT found)
            message(FATAL_ERROR "${label}: ${caller} inlined ${callee}\n${text}")
        elseif(kept IN_LIST CHECK_INLINED AND found)
            message(FATAL_ERROR "${label}: ${caller} kept its call of ${callee}\n${text}")
        endif()
    endforeach()
    foreach(symbol IN ITEMS ${CHECK_WHOLE})
        if(assembly MATCHES "\n${symbol}\\.cold:")
            message(FATAL_ERROR "${label}: ${symbol} has a cold part\n${assembly}")
        endif()
    endforeach()
endfunction()

set(profile "-fprofile-sample-use=${PROFILE}")
set(hot_kept warm_once:scramble rare_loop:scramble)
set(hot_inlined hot_once:scramble rare_loop:pick widen_loop:widen twice:relay
    twice:scramble reached:reach reached:scramble bits_once:count_bits)
set(static_kept hot_once:scramble warm_once:scramble widen_loop:widen twice:scramble
    reached:scramble)
set(configs_x86_64 "x86_64|call|jmp|-target\;x86_64-unknown-linux-gnu")
set(configs_mips "mips|jal|j|-mprofile=vr4300-o32" "n64|jal|j|-mprofile=mips64-n64\;-mabi=n64")
set(configs_aarch64 "aarch64|bl|b|-target\;aarch64-unknown-linux-gnu")
foreach(config IN LISTS configs_${TEST_ARCH})
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(GET fields 1 call)
    list(GET fields 2 jump)
    list(REMOVE_AT fields 0 1 2)
    list(APPEND fields -fno-inline-unit-growth -finline-limit=36 -finline-growth-outside-loops=8)
    set(pattern "${call}|${jump}")
    check(${name}-hot "${pattern}" FLAGS -O2 ${fields} ${profile}
          CALLS ${hot_kept} INLINED ${hot_inlined} WHOLE bits_once)
    check(${name}-static "${pattern}" FLAGS -O2 ${fields}
          CALLS ${static_kept} INLINED rare_loop:scramble rare_loop:pick)
    check(${name}-no-hot "${pattern}" FLAGS -O2 ${fields} ${profile} -finline-hot-limit=0
          CALLS ${static_kept} rare_loop:scramble kept_call:scramble INLINED rare_loop:pick
          WHOLE bits_once kept_call)
    # The 990-permille cutoff is 90, and the two target counts are 90
    # and 89. Allow static growth so only the cold-call veto can prevent
    # these inlines. rare_loop has no sample at its call of scramble.
    set(boundary "-fprofile-sample-use=${CMAKE_CURRENT_LIST_DIR}/inline_profile_boundary.prof")
    set(flags -O2 ${fields} -finline-growth-outside-loops=1000 -finline-hot-limit=0
        -fno-inline-functions-called-once)
    check(${name}-boundary "${pattern}" FLAGS ${flags} ${boundary} -finline-cold-ws-permille=990
          CALLS warm_once:scramble rare_loop:scramble cold_once:mix_word
          INLINED hot_once:scramble rare_loop:pick reach:scramble)
    foreach(permille 999 0)
        check(${name}-boundary-${permille} "${pattern}" FLAGS ${flags} ${boundary}
              -finline-cold-ws-permille=${permille}
              CALLS rare_loop:scramble INLINED hot_once:scramble warm_once:scramble)
    endforeach()
    # The presets keep the zero-count rule.
    check(${name}-boundary-preset "${pattern}" FLAGS ${flags} ${boundary}
          CALLS rare_loop:scramble INLINED hot_once:scramble warm_once:scramble cold_once:mix_word)
    # At zero the single private body offsets growth at its only call.
    check(${name}-legacy-group "${pattern}" FLAGS ${flags} ${boundary} -finline-cold-ws-permille=0
          INLINED cold_once:mix_word)
    check(${name}-boundary-unprofiled "${pattern}" FLAGS ${flags} -finline-cold-ws-permille=1
          INLINED hot_once:scramble warm_once:scramble rare_loop:scramble)
    check(${name}-Os "${pattern}" FLAGS -Os ${fields} ${profile}
          CALLS hot_once:scramble widen_loop:widen rare_loop:scramble
          INLINED rare_loop:pick)
endforeach()

if(TEST_ARCH STREQUAL "mips")
    # A sampled line without a nested record does not make the inlined
    # loop cold. If there is a standalone record, take 20/100 of its 700 runs.
    file(READ "${PROFILE}" missing)
    file(WRITE "${OUTPUT}.own.prof" "${missing}accumulate:1500:100\n 0: 100\n 1: 100\n 3: 700\n 4: 700\n 5: 700\n 6: 100\n")
    foreach(cpu vr4300 r4000)
        set(flags -target mips-unknown-elf -march=${cpu} -mabi=o32 -O2 -ffunction-sections)
        check(${cpu}-missing "jal|j" FLAGS ${flags} ${profile}
              INLINED walk_buffer:accumulate WHOLE walk_buffer)
        execute_process(COMMAND "${CC}" -S ${flags} "-fprofile-sample-use=${OUTPUT}.own.prof"
                        --print-machine-after=selection "${SOURCE}" -o "${OUTPUT}.${cpu}-own.s"
                        ERROR_VARIABLE listing COMMAND_ERROR_IS_FATAL ANY)
        string(REGEX MATCH "function walk_buffer[^#]*" walk "${listing}")
        if(NOT walk MATCHES " count 140\n")
            message(FATAL_ERROR "${cpu}: missing scaled loop count\n${walk}")
        endif()
    endforeach()

    # A zstd-compressed profile reads the same.
    file(ARCHIVE_CREATE OUTPUT "${OUTPUT}.profile.zst" PATHS "${PROFILE}" FORMAT raw COMPRESSION Zstd)
    check(mips-hot-zstd "jal|j" FLAGS -O2 -mprofile=vr4300-o32 -fno-inline-unit-growth
          -finline-limit=36 -finline-growth-outside-loops=8 "-fprofile-sample-use=${OUTPUT}.profile.zst"
          CALLS ${hot_kept} INLINED ${hot_inlined} WHOLE bits_once)
    file(READ "${OUTPUT}.mips-hot.s" plain)
    file(READ "${OUTPUT}.mips-hot-zstd.s" compressed)
    if(NOT plain STREQUAL compressed)
        message(FATAL_ERROR "the zstd-compressed profile changed the code")
    endif()
endif()

# Each caller can afford the copy by itself. The later caller ranks first
# across the group with samples. Ties without samples follow source order.
set(SOURCE "${CMAKE_CURRENT_LIST_DIR}/inline_group_growth.x")
set(profile "-fprofile-sample-use=${CMAKE_CURRENT_LIST_DIR}/inline_group_growth.prof")
set(configs_x86_64 "x86_64|call|jmp|-target\;x86_64-unknown-linux-gnu")
set(configs_mips "mips|jal|j|-mprofile=vr4300-o32")
set(configs_aarch64 "aarch64|bl|b|-target\;aarch64-unknown-linux-gnu")
foreach(config IN LISTS configs_${TEST_ARCH})
    string(REPLACE "|" ";" fields "${config}")
    list(POP_FRONT fields name call jump)
    set(pattern "${call}|${jump}")
    set(flags -O2 ${fields} -finline-growth-outside-loops=1000
        -fno-inline-functions-called-once)
    check(${name}-group-zero "${pattern}" FLAGS ${flags} ${profile} -finline-group-growth=0
          CALLS earlier:expand later:expand
          INLINED required_user:required_expand private_user:private_expand)
    check(${name}-group-too-small "${pattern}" FLAGS ${flags} ${profile} -finline-group-growth=19
          CALLS earlier:expand later:expand)
    check(${name}-group-budget "${pattern}" FLAGS ${flags} ${profile} -finline-group-growth=20
          CALLS earlier:expand INLINED later:expand required_user:required_expand)
    check(${name}-group-unprofiled "${pattern}" FLAGS ${flags} -finline-group-growth=20
          CALLS later:expand INLINED earlier:expand)
    check(${name}-group-room "${pattern}" FLAGS ${flags} ${profile} -finline-group-growth=256
          INLINED earlier:expand later:expand)
    check(${name}-group-limits "${pattern}" FLAGS ${flags} ${profile} -finline-group-growth=256
          -finline-limit=0 -finline-hot-limit=0 CALLS earlier:expand later:expand)
endforeach()
