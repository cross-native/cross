# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Where register_homes.x keeps the values that get no register of their
# own bank at -O2:
# on the VR4300 under o32, scaled_rows reads its entry parameters from
#   GPRs with MTC1 and loads none from the frame, which it does with
#   -fno-spill-to-registers; across_calls keeps invariants in preserved
#   GPRs and in volatile ones that it reloads after its call; word_mix
#   keeps integers in FPRs; wide_rows keeps its FR=0 doubles in frame
#   homes; private_rows, whose callers keep what its body leaves unchanged,
#   keeps a factor in a GPR that it changes anyway; and every function has the
#   colors that it has with -fno-spill-to-registers, apart from the values
#   in home registers;
# - under n64 on MIPS64, whose FPRs and GPRs both hold doublewords,
#   wide_many moves its doubles from GPRs with DMTC1;
# - on the R4000 and the R3000, which do not interlock transfers, a
#   transfer and its NOP cost what a reload does, and scaled_rows reloads
#   its factors from the frame.

cmake_minimum_required(VERSION 3.20)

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

# A transfer can use any available floating register.
set(frame_reload "\n\t(lwc1|ldc1)\t[$]f[024],[0-9]+[(][$]sp[)]")
set(scalar_frame_reload "\n\tlwc1\t[$]f[0-9]+,[0-9]+[(][$]sp[)]")
set(gpr_transfer "\n\tmtc1\t[$][a-y][a-z0-9]*,[$]f[0-9]+\n")
set(factor_capture "\n\tmfc1\t[$][a-z0-9]+,[$]f[0-9]+\n")

compile(o32 -mprofile=vr4300-o32)
function_body(o32 scaled_rows body)
if(body MATCHES "${scalar_frame_reload}" OR NOT body MATCHES "${factor_capture}" OR
   NOT body MATCHES "${gpr_transfer}")
    message(FATAL_ERROR "o32 scaled_rows reloads its factors from the frame\n${body}")
endif()
# Across the call in its loop, across_calls keeps invariants in preserved
# GPRs and in volatile ones, which it reloads from their cells after the
# call. Their products and sums would leave the loop as well.
compile(calls -mprofile=vr4300-o32 -fno-move-loop-invariants)
function_body(calls across_calls body)
if(NOT body MATCHES "\n\tmtc1\t[$](s[0-7]|fp),[$]f[0-9]+\n" OR
   NOT body MATCHES "\n\tmtc1\t[$](v[01]|a[0-3]|t[4-9]),[$]f[0-9]+\n" OR
   NOT body MATCHES "\n\tlw\t[$](v[01]|a[0-3]|t[4-9]),[0-9]+[(][$]sp[)]\n")
    message(FATAL_ERROR "o32 across_calls lacks a preserved or a split volatile GPR home\n${body}")
endif()
# An extra two cycles on LW make a split through a volatile GPR
# as expensive as reloading from the frame. Unsplit homes still pay.
file(WRITE "${OUTPUT}.slow.xm" [=[
# SPDX-License-Identifier: GPL-3.0-or-later
cpu "long-load" {
    architecture = "mips";
    inherits = "vr4300";
    instruction "lw" { latency = 4; }
}
]=])
compile(slow -mprofile=vr4300-o32 -fno-move-loop-invariants "--model=${OUTPUT}.slow.xm" -mtune=long-load)
function_body(slow across_calls body)
if(body MATCHES "\n\tmtc1\t[$](v[01]|a[0-3]|t[4-9]),[$]f[0-9]+\n" OR
   NOT body MATCHES "\n\tmtc1\t[$](s[0-7]|fp),[$]f[0-9]+\n" OR
   NOT body MATCHES "${scalar_frame_reload}")
    message(FATAL_ERROR "across_calls should keep preserved GPR homes and reload the other factors directly\n${body}")
endif()
function_body(o32 word_mix body)
string(REGEX MATCHALL "\n\tmtc1\t[$][a-z0-9]+,[$]f([6-9]|[12][0-9]|3[01])\n" writes "${body}")
set(read_home FALSE)
foreach(write IN LISTS writes)
    string(REGEX MATCH "f[0-9]+" home "${write}")
    if(body MATCHES "\n\tmfc1\t[$][a-z0-9]+,[$]${home}\n")
        set(read_home TRUE)
    endif()
endforeach()
if(NOT read_home)
    message(FATAL_ERROR "o32 word_mix does not read an integer back from its FPR home\n${body}")
endif()
function_body(o32 wide_rows body)
# A frame factor can use any volatile even/odd pair after local splitting.
# Exclude the restores of callee-saved pairs in the epilogue.
set(double_frame_reload "\n\tldc1\t[$]f([02468]|1[02468]),[0-9]+[(][$]sp[)]")
if(NOT body MATCHES "${double_frame_reload}" OR body MATCHES "\n\td?mtc1\t[$][a-y]")
    message(FATAL_ERROR "o32 wide_rows moves an FR=0 double through GPRs\n${body}")
endif()

function_body(o32 __cross_group_private_rows body)
if(NOT body MATCHES "\n\tmtc1\t[$](s[0-7]|fp|t[0-3]),[$]f[0-9]+\n")
    message(FATAL_ERROR "o32 private_rows keeps no factor in a GPR home\n${body}")
endif()

compile(o32-frame -mprofile=vr4300-o32 -fno-spill-to-registers)
# The long-latency trial should sacrifice a cold range rather than spill
# the temporary chain in word_mix. Keep the other bank out of this test.
compile(slow-frame -mprofile=vr4300-o32 -fno-spill-to-registers
        "--model=${OUTPUT}.slow.xm" -mtune=long-load)
foreach(variant o32-frame slow-frame)
    function_body(${variant} word_mix body)
    string(REGEX MATCHALL "\n\t(lw|sw)\t[^\n]+[(][$]sp[)]" accesses "${body}")
    list(LENGTH accesses count_${variant})
endforeach()
if(NOT count_slow-frame LESS count_o32-frame)
    message(FATAL_ERROR "word_mix kept the same spill traffic with long loads")
endif()
function_body(o32-frame scaled_rows body)
if(NOT body MATCHES "${scalar_frame_reload}" OR body MATCHES "${factor_capture}")
    message(FATAL_ERROR "-fno-spill-to-registers scaled_rows has no frame homes\n${body}")
endif()

# The values and colors that the allocation dump lists, home registers
# left out.
function(colors name result)
    execute_process(
        COMMAND "${CC}" -S -O2 -fno-eval-calls ${ARGN} --print-machine-after=allocate-registers
                "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE dump)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${dump}")
    endif()
    string(REGEX MATCHALL "\n(function [^\n]+|  %[0-9]+:[a-z0-9]+ (integer|floating|memory)[^\n]*)"
           lines "${dump}")
    string(REGEX REPLACE " home [$][a-z0-9]+" "" lines "${lines}")
    set(${result} "${lines}" PARENT_SCOPE)
endfunction()
colors(o32-colors homes -mprofile=vr4300-o32)
colors(o32-frame-colors frames -mprofile=vr4300-o32 -fno-spill-to-registers)
if(NOT homes STREQUAL frames)
    message(FATAL_ERROR "o32 home registers change colors")
endif()

# n64 code names GPRs by number.
compile(n64 -target mips64-unknown-elf -mabi=n64 -march=mips64)
function_body(n64 wide_many body)
if(body MATCHES "${frame_reload}" OR
   NOT body MATCHES "\n\tdmtc1\t[$][1-9][0-9]?,[$]f[0-9]+\n")
    message(FATAL_ERROR "n64 wide_many reloads its doubles from the frame\n${body}")
endif()

compile(r4000 -target mips-unknown-elf -mabi=o32 -march=r4000)
compile(r3000 -mprofile=r3000-o32)
foreach(cpu r4000 r3000)
    function_body(${cpu} scaled_rows body)
    if(NOT body MATCHES "${scalar_frame_reload}" OR body MATCHES "${factor_capture}")
        message(FATAL_ERROR "${cpu} scaled_rows keeps its factors out of the frame\n${body}")
    endif()
endforeach()

# The allocated load defines the GPR home. Arithmetic subsequently reads
# that home through an explicit coprocessor transfer.
execute_process(COMMAND "${CC}" -S -O2 -fno-eval-calls -fno-move-loop-invariants -mprofile=vr4300-o32
    --print-machine-after=forward-spill-loads "${SOURCE}" -o "${OUTPUT}.direct.s"
    RESULT_VARIABLE status ERROR_VARIABLE dump)
if(NOT status EQUAL 0 OR
   NOT dump MATCHES "home [$][a-z]+[0-9]*[)] = mips[.]pointer[.]load[.]signed" OR
   NOT dump MATCHES "mips[.]store slot[^\n]+[(]home [$]" OR
   NOT dump MATCHES "mips[.]mtc1 uses[(][^\n]+[(]home [$]" OR
   NOT dump MATCHES "mips[.]mfc1 uses[(][^\n]+[(]home [$]f")
    message(FATAL_ERROR "expected direct word accesses and both register-home transfers")
endif()
