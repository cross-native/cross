# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A tail transfer forwards a result that the callee's ABI promotes as the
# caller's does, and is diagnosed when the promotions differ. MODEL defines
# the "promoted" ABI.
cmake_minimum_required(VERSION 3.20)

foreach(required CC MODEL OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

file(WRITE "${OUTPUT}.x" "[[abi(\"promoted\")]] global i8 promoted_callee(in u32 v);
[[abi(\"promoted\")]] global i8 promoted_tail(in u32 v) {
    [[musttail]] return promoted_callee(v + 1u32);
}
")
execute_process(
    COMMAND "${CC}" -S -O2 -target x86_64-unknown-linux-gnu "--model=${MODEL}"
            "${OUTPUT}.x" -o "${OUTPUT}.s"
    RESULT_VARIABLE status
    ERROR_VARIABLE stderr
)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "a tail call between promoting ABIs failed\n${stderr}")
endif()
file(READ "${OUTPUT}.s" assembly)
if(NOT assembly MATCHES "jmp[\t ]+promoted_callee" OR assembly MATCHES "movsbl")
    message(FATAL_ERROR "a tail call between promoting ABIs was not a bare jump\n${assembly}")
endif()

file(WRITE "${OUTPUT}-mixed.x" "[[abi(\"sysv_abi\")]] global i8 sysv_callee(in u32 v);
[[abi(\"promoted\")]] global i8 mixed_tail(in u32 v) {
    [[musttail]] return sysv_callee(v + 1u32);
}
")
execute_process(
    COMMAND "${CC}" -S -O2 -target x86_64-unknown-linux-gnu "--model=${MODEL}"
            "${OUTPUT}-mixed.x" -o "${OUTPUT}-mixed.s"
    RESULT_VARIABLE status
    ERROR_VARIABLE stderr
)
if(status EQUAL 0 OR NOT stderr MATCHES
   "x86-64 cannot satisfy musttail: caller and callee result registers are incompatible")
    message(FATAL_ERROR "a tail call that drops a result promotion was not diagnosed\n${stderr}")
endif()
