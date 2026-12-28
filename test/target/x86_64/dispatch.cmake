# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
file(MAKE_DIRECTORY "${OUT}")
set(flags -target x86_64-unknown-linux-gnu -O2 -fcheck-machine-writes)
set(unit "${CMAKE_CURRENT_LIST_DIR}/dispatch.x")
set(main "${CMAKE_CURRENT_LIST_DIR}/dispatch_main.x")
foreach(mode separate whole)
    set(inputs "${unit}")
    set(objects "${mode}1.o")
    if(mode STREQUAL whole)
        list(APPEND inputs "${main}" -fwhole-program -ffunction-sections -fincremental-cache=cache)
    else()
        execute_process(COMMAND "${CC}" ${flags} -c "${main}" -o main.o
            WORKING_DIRECTORY "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
        list(APPEND objects main.o)
    endif()
    foreach(jobs 1 4)
        execute_process(COMMAND "${CC}" ${flags} -j${jobs} -c ${inputs} -o "${mode}${jobs}.o"
            WORKING_DIRECTORY "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
    endforeach()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${mode}1.o" "${mode}4.o"
        WORKING_DIRECTORY "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${HOST_CXX}" -no-pie ${objects} -o dispatch
        WORKING_DIRECTORY "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${OUT}/dispatch" WORKING_DIRECTORY "${OUT}" COMMAND_ERROR_IS_FATAL ANY)
endforeach()
