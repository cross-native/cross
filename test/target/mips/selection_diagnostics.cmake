# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

foreach(level O0 O3)
    execute_process(COMMAND "${CC}" -S "-${level}" -mprofile=r3000-o32 "${SOURCE}" -o "${OUTPUT}"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    string(REGEX MATCHALL "error: float-to-integer conversion requires MIPS II" reports "${errors}")
    list(LENGTH reports count)
    if(status EQUAL 0 OR NOT count EQUAL 2)
        message(FATAL_ERROR "${level}: expected one diagnostic per conversion\n${errors}")
    endif()
endforeach()
