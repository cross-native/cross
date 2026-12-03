# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

function(assembly_loop path symbol arch result)
    execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/assembly_loop.py"
                    "${path}" "${symbol}" "${arch}" ${ARGN}
        RESULT_VARIABLE status OUTPUT_VARIABLE loop ERROR_VARIABLE error)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${path}: ${symbol}: ${error}")
    endif()
    set(${result} "${loop}" PARENT_SCOPE)
endfunction()
