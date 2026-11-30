# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

set(FLAGS "-DAARCH64 -fno-eval-calls")
include("${CMAKE_CURRENT_LIST_DIR}/../target/aarch64/codegen/runtime.cmake")
run_checked(assembly "${CC}" -target aarch64-none-elf -O2 -DAARCH64
    -fno-eval-calls -S "${SOURCE}" -o "${OUTPUT}/program.s")
file(READ "${OUTPUT}/program.s" assembly)
string(REGEX MATCH "\nshort_sum:\n[^\t]*.*" sum_tail "${assembly}")
string(REGEX MATCH "\nreplace_lane:\n[^\t]*.*" lane_tail "${assembly}")
string(FIND "${sum_tail}" ".size short_sum," sum_end)
string(FIND "${lane_tail}" ".size replace_lane," lane_end)
if(sum_end LESS 0 OR lane_end LESS 0)
    message(FATAL_ERROR "missing vector limit regression functions")
endif()
string(SUBSTRING "${sum_tail}" 0 ${sum_end} sum)
string(SUBSTRING "${lane_tail}" 0 ${lane_end} lane)
if(sum MATCHES "addp|umov" OR lane MATCHES "\\[sp")
    message(FATAL_ERROR "unreachable packed loop or redundant lane transfer")
endif()
