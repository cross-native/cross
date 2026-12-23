# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Which sign operations of exact_signs.x use the FPU's arithmetic NEG.fmt and
# ABS.fmt (native) and which change the sign bit in a general register (bits).
function(check name options)
    cmake_parse_arguments(want "" "" "NATIVE;BITS" ${ARGN})
    execute_process(COMMAND "${CC}" -S -O2 ${options} "${SOURCE}" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: ${errors}")
    endif()
    file(READ "${OUTPUT}/${name}.s" assembly)
    foreach(function IN LISTS want_NATIVE want_BITS)
        string(REGEX MATCH "\n${function}:\n.*\n[.]end ${function}\n" body "${assembly}")
        set(native OFF)
        if(body MATCHES "\t(neg|abs)[.][sd]\t")
            set(native ON)
        endif()
        set(expected OFF)
        if(function IN_LIST want_NATIVE)
            set(expected ON)
        endif()
        if(body STREQUAL "" OR NOT native STREQUAL expected)
            message(FATAL_ERROR "${name}: ${function} should ${expected} use NEG.fmt or ABS.fmt\n${body}")
        endif()
    endforeach()
endfunction()

file(MAKE_DIRECTORY "${OUTPUT}")
set(arithmetic difference distance converted)
set(compared magnitude outside)
set(unknown equal other loaded handled)
check(n64 "-mprofile=n64" NATIVE ${arithmetic} ${compared} BITS ${unknown})
# A CPU that may return a NaN for a NaN operand.
check(r4400 "-mprofile=n64;-march=r4400" NATIVE ${compared} BITS ${arithmetic} ${unknown})
check(maytrap "-mprofile=n64;-ffp-exception-behavior=maytrap" BITS ${arithmetic} ${compared} ${unknown})
# Nothing traps here, so a NaN or a denormal may reach any of them.
check(masked "-mprofile=vr4300-o32" BITS ${arithmetic} ${compared} ${unknown})
