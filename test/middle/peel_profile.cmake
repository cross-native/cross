# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Which loops of peel_profile.x complete peeling replaces: both without a
# profile, and only the one that the profile often enters with it.
function(check name)
    cmake_parse_arguments(want "" "" "PEELED;LOOP" ${ARGN})
    execute_process(COMMAND "${CC}" -S -O2 -fno-tree-loop-vectorize -fno-tree-slp-vectorize -fno-unroll-loops
            ${TARGET} ${want_UNPARSED_ARGUMENTS} "${SOURCE}" -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: ${errors}")
    endif()
    file(READ "${OUTPUT}-${name}.s" assembly)
    foreach(function IN LISTS want_PEELED want_LOOP)
        string(FIND "${assembly}" "\n${function}:\n" start)
        string(SUBSTRING "${assembly}" ${start} -1 body)
        string(FIND "${body}" ".size ${function}," end)
        if(start LESS 0 OR end LESS 0)
            message(FATAL_ERROR "${name}: missing ${function}")
        endif()
        string(SUBSTRING "${body}" 0 ${end} body)
        # The product of each pass.
        string(REGEX MATCHALL "[\t ](i?mul[a-z]*|madd)[\t ]" products "${body}")
        list(LENGTH products products)
        set(expected 1)
        if(function IN_LIST want_PEELED)
            set(expected 4)
        endif()
        if(NOT products EQUAL expected)
            message(FATAL_ERROR "${name}: ${function} has ${products} products, not ${expected}\n${body}")
        endif()
    endforeach()
endfunction()

check(plain PEELED often rarely)
check(profile "-fprofile-sample-use=${PROFILE}" PEELED often LOOP rarely)
check(rolled "-fprofile-sample-use=${PROFILE}" -fno-peel-loops LOOP often rarely)
