# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls -mprofile=vr4300-o32
    "${SOURCE}" -o "${OUTPUT}.s" COMMAND_ERROR_IS_FATAL ANY)
file(READ "${OUTPUT}.s" assembly)
string(REGEX MATCH "\nupdate_metrics:\n[^;]*[.]end update_metrics" body "${assembly}")
# Two independent operations cover the loads of the two weights. An
# accumulation still fills the floating-point branch's delay slot.
if(NOT body MATCHES "\tlwc1\t([^,]+),12\\([$]a1\\)\n\tsub[.]s\t[^\n]+\n\tlwc1\t([^,]+),12\\([$]a0\\)\n\tadd[.]s\t[^\n]+\n\tadd[.]s\t[^,]+,([^,]+),([^\n]+)" OR
   NOT CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_4 OR
   NOT CMAKE_MATCH_2 STREQUAL CMAKE_MATCH_3)
    message(FATAL_ERROR "weight loads need separation\n${body}")
endif()
if(NOT body MATCHES "\tbc1f\t[^\n]+\n\tadd[.]s\t")
    message(FATAL_ERROR "weight loads need separation and a filled branch slot\n${body}")
endif()
