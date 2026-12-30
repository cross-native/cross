# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The signed outer counter has no live reader. Its exit should still
# compare against zero even while the unused select is present. With its
# invariants outside, the loop would be empty and disappear.
execute_process(COMMAND "${CC}" -target mips-unknown-linux-gnu -march=mips32r2
    -mabi=32 -O2 -fno-move-loop-invariants -S "${SOURCE}" -o -
    RESULT_VARIABLE status OUTPUT_VARIABLE assembly ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${error}")
endif()
if(NOT assembly MATCHES "\tbne(zl?\t|l?\t[^,]+,[ ]*[$](zero|0),)")
    message(FATAL_ERROR "the countdown needs a separate bound register")
endif()
