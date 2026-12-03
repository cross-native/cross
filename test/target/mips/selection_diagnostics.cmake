# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

foreach(level O0 O3)
    execute_process(COMMAND "${CC}" -S "-${level}" -mprofile=r3000-o32 "${SOURCE}" -o "${OUTPUT}"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${level}: MIPS I word conversions failed\n${errors}")
    endif()
    file(READ "${OUTPUT}" assembly)
    string(REGEX MATCHALL "cvt\\.w\\.d" conversions "${assembly}")
    list(LENGTH conversions count)
    if(count LESS 2 OR assembly MATCHES "trunc\\.w|ctc1")
        message(FATAL_ERROR "${level}: expected MIPS I rounding with the original FCSR")
    endif()
endforeach()
