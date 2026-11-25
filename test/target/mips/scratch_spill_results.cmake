# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

execute_process(
    COMMAND "${CC}" -S -O2 -fno-eval-calls -mabi=o32
            -target mips-unknown-elf -march=mips32r2
            --print-machine-after=final "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE dump)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "scratch spill compilation failed\n${stdout}\n${dump}")
endif()
file(WRITE "${OUTPUT}.dump" "${dump}")
string(REGEX MATCH "function pressure_checksum\n[^#]*" body "${dump}")
if(NOT body MATCHES "%[0-9]+:i32 = mips[.]select ")
    message(FATAL_ERROR "pressure_checksum has no select result staged by the emitter")
endif()
if(body MATCHES "integer -> [$]t[23]\n")
    message(FATAL_ERROR "pressure_checksum colors t2/t3 despite a staged select result")
endif()
