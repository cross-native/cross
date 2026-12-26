# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Where the code goes that rare_paths.prof runs in few calls: `last` lists
# FUNCTION,RARE,OTHER with an immediate of the rare code and one of the path
# that skips it, and the rare one comes last.
function(check name options)
    execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls ${options} "${SOURCE}" -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: ${errors}")
    endif()
    file(READ "${OUTPUT}-${name}.s" assembly)
    foreach(order IN LISTS ARGN)
        string(REPLACE "," ";" order "${order}")
        list(GET order 0 function)
        string(REGEX MATCH "\n${function}:\n.*" body "${assembly}")
        string(FIND "${body}" "\n.end ${function}\n" end)
        string(SUBSTRING "${body}" 0 ${end} body)
        list(GET order 1 first)
        list(GET order 2 second)
        string(REGEX MATCH ",${first}\n.*,${second}\n" ordered "${body}")
        if(end LESS 0 OR ordered STREQUAL "")
            message(FATAL_ERROR "${name}: ${function} does not have ${first} before ${second}\n${body}")
        endif()
    endforeach()
endfunction()

# 17185, -8 and 4662 belong to the last statements of `put`, of `note` and of
# the arm that `scan` enters once per call. Use the counter step (1) for
# the end of that loop, since its bound (8) may be loaded before the loop.
set(profile "-fprofile-sample-use=${PROFILE}")
check(plain "-mprofile=vr4300-o32" note,4661,-8)
check(profile "-mprofile=vr4300-o32;${profile}" put,17185,-1 note,-8,4661 scan,4662,1)
check(original "-mprofile=vr4300-o32;${profile};-fno-reorder-blocks" put,-1,17185 note,4661,-8)
# Without cache facts only transfers and their slots decide.
check(uncached "-target;mips-unknown-elf;-march=mips3;${profile}" put,-1,17185 note,4661,-8)
