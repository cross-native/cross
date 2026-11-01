# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
file(MAKE_DIRECTORY "${OUTPUT}")
# Build allocated Machine IR with actual large code between branch and target;
# print it with the production emitter, then assemble, link, and execute it.
execute_process(COMMAND "${GENERATOR}" "${OUTPUT}/branches.s" RESULT_VARIABLE status)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "branch relaxation fixture failed: ${status}")
endif()
set(EXTRA_ASSEMBLY "${OUTPUT}/branches.s")
include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
