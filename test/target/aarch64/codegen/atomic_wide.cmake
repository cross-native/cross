# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

string(APPEND FLAGS " -DAARCH64_WIDE_ATOMICS -fcheck-machine-writes -ffixed-x9")
if(LSE)
    string(APPEND FLAGS " -mlse")
    set(QEMU_CPU max)
    set(pattern "[\t]caspal ")
else()
    set(pattern "[\t]ldaxp ")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/runtime.cmake")
separate_arguments(flags NATIVE_COMMAND "${FLAGS}")
run_checked(assembly "${CC}" -target aarch64-none-elf ${OPT_LEVEL} ${flags}
    -S "${SOURCE}" -o "${OUTPUT}/program.s")
file(READ "${OUTPUT}/program.s" assembly)
if(NOT assembly MATCHES "${pattern}" OR
   (NOT LSE AND NOT assembly MATCHES "[\t]stlxp "))
    message(FATAL_ERROR "missing paired atomic sequence")
endif()
