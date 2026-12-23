# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# How often functions of held_constants.x form a constant that a register
# may still hold.
function(check options)
    execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls -mprofile=vr4300-o32 ${options}
            "${SOURCE}" -o "${OUTPUT}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${errors}")
    endif()
    file(READ "${OUTPUT}.s" assembly)
    foreach(expected IN LISTS ARGN)
        string(REPLACE "," ";" expected "${expected}")
        list(GET expected 0 name)
        list(GET expected 1 constant)
        list(GET expected 2 count)
        string(REGEX MATCH "\n${name}:\n.*" body "${assembly}")
        string(FIND "${body}" "\n.end ${name}\n" end)
        if(end LESS 0)
            message(FATAL_ERROR "missing function ${name}")
        endif()
        string(SUBSTRING "${body}" 0 ${end} body)
        string(REGEX MATCHALL "\tli\t[$][a-z0-9]+,${constant}\n" formed "${body}")
        list(LENGTH formed formed)
        if(NOT formed EQUAL count)
            message(FATAL_ERROR "${options}: ${name} forms ${constant} ${formed} times, not ${count}\n${body}")
        endif()
    endforeach()
endfunction()

check("" compare,12345,1 one_path,4321,2 looped,700,1)
check(-fno-machine-cse compare,12345,3)
