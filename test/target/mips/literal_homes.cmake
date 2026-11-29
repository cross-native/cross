# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls -mprofile=vr4300-o32
    "${SOURCE}" -o "${OUTPUT}" RESULT_VARIABLE status ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "MIPS literal spill compilation failed: ${error}")
endif()
file(READ "${OUTPUT}" assembly)
string(REGEX MATCH "\ntest_entry:[^;]*[.]end test_entry\n" body "${assembly}")
string(REGEX MATCHALL "\n\tjal\t" calls "${body}")
string(REGEX MATCHALL "\n\t(lw|ld)\t[^\n]*[(][$]sp[)]" reloads "${body}")
list(LENGTH calls call_count)
list(LENGTH reloads reload_count)
if(call_count LESS 20 OR reload_count GREATER 30)
    message(FATAL_ERROR "Expected demand reloads in the call-heavy loop, got ${reload_count} stack loads and ${call_count} calls")
endif()
