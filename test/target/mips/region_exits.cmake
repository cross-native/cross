# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Where a frame covers only a part of a function, the branch that leaves the
# part releases it in its delay slot, and an exit to a bare return returns.
execute_process(COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "${errors}")
endif()
file(READ "${OUTPUT}.s" assembly)
string(REGEX MATCHALL "\n\taddiu\t[$]sp,[$]sp,-" frames "${assembly}")
string(REGEX MATCHALL "\n\tjr\t[$]ra\n\taddiu\t[$]sp,[$]sp,[0-9]" returns "${assembly}")
string(REGEX MATCHALL "\n\tb\t[^\n]*\n\taddiu\t[$]sp,[$]sp,[0-9]" releases "${assembly}")
string(REGEX MATCHALL "\n\taddiu\t[$]sp,[$]sp,[0-9]" all "${assembly}")
list(LENGTH frames frames)
list(LENGTH returns returns)
list(LENGTH releases releases)
list(LENGTH all all)
math(EXPR filled "${returns} + ${releases}")
if(NOT frames EQUAL 2 OR NOT returns EQUAL 2 OR NOT releases EQUAL 1 OR NOT all EQUAL filled OR
   assembly MATCHES "\n\tb\t[^\n]*\n\tnop")
    message(FATAL_ERROR "${frames} frames, ${returns} returns, ${releases} branches release one\n${assembly}")
endif()
