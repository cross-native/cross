# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Where register_homes.x keeps the values that get no register of their
# own bank at -O2:
# - on the VR4300 under o32, scaled_rows reads its invariant factors from
#   GPRs with MTC1 and loads none from the frame, which it does with
#   -fno-spill-to-registers; across_calls keeps invariants in preserved
#   GPRs and in volatile ones that it reloads after its call; word_mix
#   keeps integers in FPRs; and wide_rows keeps its FR=0 doubles in frame
#   homes;
# - under n64 on MIPS64, whose FPRs and GPRs both hold doublewords,
#   wide_many moves its doubles from GPRs with DMTC1;
# - on the R4000, which does not interlock transfers, the instruction after
#   a transfer does not read the register it writes;
# - on the R3000, where a transfer and its NOP cost what a reload does,
#   scaled_rows reloads its factors from the frame.

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body name symbol result)
    file(READ "${OUTPUT}.${name}.s" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${name} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

# A frame reload into one of the scratches f0, f2, and f4, or a transfer
# from a GPR other than $zero into one.
set(frame_reload "\n\t(lwc1|ldc1)\t[$]f[024],[0-9]+[(][$]sp[)]")
set(gpr_transfer "\n\tmtc1\t[$][a-y][a-z0-9]*,[$]f[024]\n")

compile(o32 -mprofile=vr4300-o32)
function_body(o32 scaled_rows body)
if(body MATCHES "${frame_reload}" OR NOT body MATCHES "${gpr_transfer}")
    message(FATAL_ERROR "o32 scaled_rows reloads its factors from the frame\n${body}")
endif()
# Across the call in its loop, across_calls keeps invariants in preserved
# GPRs and in volatile ones, which it reloads from their cells after the
# call.
function_body(o32 across_calls body)
if(NOT body MATCHES "\n\tmtc1\t[$](s[0-7]|fp),[$]f[024]\n" OR
   NOT body MATCHES "\n\tmtc1\t[$](v[01]|a[0-3]|t[4-9]),[$]f[024]\n" OR
   NOT body MATCHES "\n\tlw\t[$](v[01]|a[0-3]|t[4-9]),[0-9]+[(][$]sp[)]\n")
    message(FATAL_ERROR "o32 across_calls lacks a preserved or a split volatile GPR home\n${body}")
endif()
function_body(o32 word_mix body)
if(NOT body MATCHES "\n\tmfc1\t[$]t[0-9],[$]f[0-9]+\n" OR
   NOT body MATCHES "\n\tmtc1\t[$][a-z0-9]+,[$]f([6-9]|[12][0-9]|3[01])\n")
    message(FATAL_ERROR "o32 word_mix keeps no integer in an FPR\n${body}")
endif()
function_body(o32 wide_rows body)
if(NOT body MATCHES "${frame_reload}" OR body MATCHES "\n\td?mtc1\t[$][a-y]")
    message(FATAL_ERROR "o32 wide_rows moves an FR=0 double through GPRs\n${body}")
endif()

compile(o32-frame -mprofile=vr4300-o32 -fno-spill-to-registers)
function_body(o32-frame scaled_rows body)
if(NOT body MATCHES "${frame_reload}" OR body MATCHES "${gpr_transfer}")
    message(FATAL_ERROR "-fno-spill-to-registers scaled_rows has no frame homes\n${body}")
endif()

# n64 code names GPRs by number.
compile(n64 -target mips64-unknown-elf -mabi=n64 -march=mips64)
function_body(n64 wide_many body)
if(body MATCHES "${frame_reload}" OR
   NOT body MATCHES "\n\tdmtc1\t[$][1-9][0-9]?,[$]f[024]\n")
    message(FATAL_ERROR "n64 wide_many reloads its doubles from the frame\n${body}")
endif()

compile(r4000 -target mips-unknown-elf -mabi=o32 -march=r4000)
file(READ "${OUTPUT}.r4000.s" assembly)
string(REGEX MATCHALL "\n\tmtc1\t[$][a-y][a-z0-9]*,[$]f[0-9]+\n\t[^\n]*" transfers "${assembly}")
if(NOT transfers)
    message(FATAL_ERROR "r4000 moves no value from a GPR home\n${assembly}")
endif()
foreach(transfer IN LISTS transfers)
    string(REGEX MATCH "mtc1\t[$][a-z0-9]+,[$]f([0-9]+)\n" ignored "${transfer}")
    set(written "${CMAKE_MATCH_1}")
    string(REGEX REPLACE "^\n\t[^\n]*" "" next "${transfer}")
    if(next MATCHES "[$]f${written}([^0-9]|$)")
        message(FATAL_ERROR "r4000 names $f${written} right after its transfer\n${transfer}")
    endif()
endforeach()
string(REGEX MATCHALL "\n\tmfc1\t[$][a-z0-9]+,[$]f[0-9]+\n\t[^\n]*" transfers "${assembly}")
foreach(transfer IN LISTS transfers)
    string(REGEX MATCH "mfc1\t[$]([a-z0-9]+)," ignored "${transfer}")
    set(written "${CMAKE_MATCH_1}")
    string(REGEX REPLACE "^\n\t[^\n]*" "" next "${transfer}")
    if(next MATCHES "[$]${written}([^a-z0-9]|$)")
        message(FATAL_ERROR "r4000 names $${written} right after its transfer\n${transfer}")
    endif()
endforeach()

compile(r3000 -mprofile=r3000-o32)
function_body(r3000 scaled_rows body)
if(NOT body MATCHES "${frame_reload}")
    message(FATAL_ERROR "r3000 scaled_rows keeps its factors out of the frame\n${body}")
endif()
