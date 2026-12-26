# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Under o32 and x32 a call preserves only the low 32 bits of s0-s7, so on
# VR4300 a u64 live across a call is reloaded after it. Under x64, with 32-
# or 64-bit addresses, the whole register survives and the value may stay in
# it.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must be defined")
    endif()
endforeach()

# Each entry: name|flags separated by commas|split or kept.
foreach(case "o32|-target,mips-unknown-elf,-march=vr4300,-mabi=o32|split"
             "x32|-target,mips-unknown-elf,-march=vr4300,-mabi=x32|split"
             "x64-32|-target,mips-unknown-elf,-march=vr4300,-mabi=x64|kept"
             "x64-64|-mprofile=mips64-n64|kept"
             "naked-o32|-mprofile=vr4300-o32,-DNAKED_CALLEE|split"
             "naked-x32|-target,mips-unknown-elf,-march=vr4300,-mabi=x32,-DNAKED_CALLEE|split"
             "naked-x64|-target,mips-unknown-elf,-march=vr4300,-mabi=x64,-DNAKED_CALLEE|kept")
    string(REPLACE "|" ";" parts "${case}")
    list(GET parts 0 name)
    list(GET parts 1 flags)
    list(GET parts 2 expected)
    string(REPLACE "," ";" flags "${flags}")
    execute_process(COMMAND "${CC}" -S -O2 ${flags} "${SOURCE}"
                            -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: compilation failed\n${errors}")
    endif()
    file(READ "${OUTPUT}-${name}.s" text)
    # wide_one keeps one u64 across its call to narrow_callee.
    string(FIND "${text}" "wide_one:" begin)
    string(SUBSTRING "${text}" ${begin} -1 body)
    string(FIND "${body}" ".end wide_one" function_end)
    string(SUBSTRING "${body}" 0 ${function_end} body)
    string(FIND "${body}" "narrow_callee" call)
    string(SUBSTRING "${body}" ${call} -1 after)
    string(FIND "${after}" ".return:" end)
    if(end LESS 0)
        string(LENGTH "${after}" end)
    endif()
    string(SUBSTRING "${after}" 0 ${end} after)
    # A scheduled return can restore its registers inside the body. Those
    # loads match the incoming saves, not the value's spill home.
    string(REGEX MATCHALL "sd[\t ]+([$](s[0-7]|1[6-9]|2[0-3]|ra|31),[0-9]+[(][$](sp|29)[)])"
           saves "${body}")
    foreach(save IN LISTS saves)
        string(REGEX REPLACE "^sd[\t ]+" "" operands "${save}")
        string(REPLACE "\tld\t${operands}" "" after "${after}")
    endforeach()
    set(reload "[\t ]ld[\t ]+[$][a-z0-9]+,[0-9]+[(][$](sp|29)[)]")
    if(expected STREQUAL "split")
        if(NOT after MATCHES "${reload}")
            message(FATAL_ERROR
                "${name}: the u64 is not reloaded after the call\n${body}")
        endif()
    elseif(after MATCHES "${reload}" OR
           NOT after MATCHES "[$](s[0-7]|1[6-9]|2[0-3])[,\n]")
        message(FATAL_ERROR
            "${name}: the u64 did not stay in an s register\n${body}")
    endif()
endforeach()
