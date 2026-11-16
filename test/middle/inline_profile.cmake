# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Inlining under -fprofile-sample-use (inline_profile.prof) on x86-64, MIPS
# o32 and n64, and AArch64: calls that the profile shows hot inline within
# -finline-hot-limit wherever they are, also inside the code of a call that
# the profiled program inlined (its nested record) or did not (the callee's
# own record, scaled to the call); a call that its line's call targets
# give few calls keeps the static rules, a call that never ran stays
# unless it shrinks the code; code inlined where the profiled program kept
# a call counts by the callee's record, and a call kept where it inlined
# one by the inlined call's entries, so hot/cold splitting leaves both in
# place. Without the profile, with -finline-hot-limit=0, and at
# -Os, which sets no hot limit, hot calls keep the static rules.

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
foreach(config "x86_64|call|jmp|-target;x86_64-unknown-linux-gnu"
               "mips|jal|j|-mprofile=vr4300-o32"
               "n64|jal|j|-mprofile=mips64-n64;-mabi=n64"
               "aarch64|bl|b|-target;aarch64-unknown-linux-gnu")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(GET fields 1 call)
    list(GET fields 2 jump)
    list(REMOVE_AT fields 0 1 2)
    set(pattern "${call}|${jump}")
    check(${name}-hot "${pattern}" FLAGS -O2 ${fields} ${profile}
          CALLS ${hot_kept} INLINED ${hot_inlined} WHOLE bits_once)
    check(${name}-static "${pattern}" FLAGS -O2 ${fields}
          CALLS ${static_kept} INLINED rare_loop:scramble rare_loop:pick)
    check(${name}-no-hot "${pattern}" FLAGS -O2 ${fields} ${profile} -finline-hot-limit=0
          CALLS ${static_kept} rare_loop:scramble kept_call:scramble INLINED rare_loop:pick
          WHOLE bits_once kept_call)
    check(${name}-Os "${pattern}" FLAGS -Os ${fields} ${profile}
          CALLS hot_once:scramble widen_loop:widen rare_loop:scramble
          INLINED rare_loop:pick)
endforeach()
