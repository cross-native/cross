# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

execute_process(
    COMMAND "${CC}" -emit-llvm "${SOURCE}" -o "${OUTPUT}"
    RESULT_VARIABLE status
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
)
if(status EQUAL 0)
    message(FATAL_ERROR "invalid generated source unexpectedly compiled")
endif()

foreach(expected
        "expected expression"
        "in expansion of procedural macro 'inner'"
        "procedural macro 'inner' defined here"
        "in expansion of procedural macro 'outer'"
        "procedural macro 'outer' defined here"
        "token supplied from here"
        "in expansion of procedural macro 'copied_inner'"
        "procedural macro 'copied_inner' defined here"
        "in expansion of procedural macro 'copied_outer'"
        "procedural macro 'copied_outer' defined here")
    string(FIND "${stderr}" "${expected}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "missing generated-source origin '${expected}'\n${stdout}\n${stderr}")
    endif()
endforeach()

# The supplied span must be in the original input, not the flattened output.
if(NOT stderr MATCHES "procedural_origin_errors\\.x:34:17: note: token supplied from here")
    message(FATAL_ERROR "copied token lost its original input span\n${stdout}\n${stderr}")
endif()

# Locations inside generated code name the expansion, not a position in the
# invoking file.
foreach(expected
        "<expansion of 'inner'>:[0-9]+:[0-9]+: error: expected expression"
        "<expansion of 'outer'>:[0-9]+:[0-9]+: note: in expansion of procedural macro 'inner'")
    if(NOT stderr MATCHES "${expected}")
        message(FATAL_ERROR "missing expansion label '${expected}'\n${stdout}\n${stderr}")
    endif()
endforeach()
if(stderr MATCHES "procedural_origin_errors\.x:1:[0-9]+:")
    message(FATAL_ERROR "generated code was reported as line 1 of the input\n${stdout}\n${stderr}")
endif()
