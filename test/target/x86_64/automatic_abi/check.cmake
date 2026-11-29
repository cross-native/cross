# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

set(source "${CMAKE_CURRENT_LIST_DIR}/transport.x")
set(flags -target x86_64-unknown-linux-gnu -mabi=sysv_abi "-${LEVEL}"
          "--model=${CMAKE_CURRENT_LIST_DIR}/transport.xm")
set(output "${OUTPUT}-custom")

execute_process(COMMAND "${CC}" ${flags} -c "${source}" -o "${output}.o"
                COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${HOST_CXX}" "${CMAKE_CURRENT_LIST_DIR}/runner.cpp"
                        "${output}.o" -o "${output}.exe"
                COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${output}.exe" COMMAND_ERROR_IS_FATAL ANY)

# The host need not implement AVX-512 to validate the opmask encoding.
execute_process(COMMAND "${CC}" ${flags} -march=x86-64-v4 -DMASK_CHANNELS
                        -c "${source}" -o "${output}-mask.o"
                COMMAND_ERROR_IS_FATAL ANY)
