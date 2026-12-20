# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Legacy MIPS FPUs such as the VR4300 produce the default NaN 0x7fbfffff and
# treat a set most significant fraction bit as signaling; -mnan2008 and
# x86-64 use the IEEE 754-2008 encoding, whose default NaN x86-64 makes
# negative. Evaluated initializers and the exceptions a trapping profile
# reports follow the selected encoding, and so do the NaNs that NaN operands
# produce.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE MODEL OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile label)
    execute_process(COMMAND "${CC}" -S -O2 ${ARGN} "${SOURCE}" -o "${OUTPUT}/${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    set(status "${status}" PARENT_SCOPE)
    set(stderr "${stderr}" PARENT_SCOPE)
    if(status EQUAL 0)
        file(READ "${OUTPUT}/${label}.s" assembly)
        set(assembly "${assembly}" PARENT_SCOPE)
    endif()
endfunction()

set(legacy -target mips-unknown-elf -march=vr4300 -mabi=o32)
set(nan2008 -target mips-unknown-elf -march=mips32r2 -mnan2008)
set(x86 -target x86_64-unknown-linux-gnu)

# encoding, f32 default NaN, f64 default NaN
set(cases_mips "vr4300|2143289343|9221120237041090559" "nan2008|2143289344|9221120237041090560")
set(cases_x86_64 "x86|4290772992|18444492273895866368")
foreach(case IN LISTS cases_${TEST_ARCH})
    string(REPLACE "|" ";" fields "${case}")
    list(GET fields 0 encoding)
    list(GET fields 1 single)
    list(GET fields 2 double)
    if(encoding STREQUAL "vr4300")
        compile(${encoding} -mprofile=vr4300-o32)
    else()
        compile(${encoding} ${${encoding}})
    endif()
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${encoding}: compilation failed\n${stderr}")
    endif()
    if(NOT assembly MATCHES "\nquotient32:\n\t[.]long ${single}\n" OR
       NOT assembly MATCHES "\nquotient64:\n\t[.]quad ${double}\n")
        message(FATAL_ERROR "${encoding}: 0/0 is not the default NaN\n${assembly}")
    endif()
    if(encoding STREQUAL "nan2008" AND NOT assembly MATCHES "(^|\n)[.]nan 2008\n")
        message(FATAL_ERROR "nan2008: no .nan 2008 directive\n${assembly}")
    elseif(NOT encoding STREQUAL "nan2008" AND assembly MATCHES "[.]nan 2008")
        message(FATAL_ERROR "${encoding}: unexpected .nan 2008 directive\n${assembly}")
    endif()
endforeach()

# Under a profile trapping invalid, the square root of a signaling NaN is not
# evaluated; that of a quiet NaN is, except on a legacy MIPS FPU, which may
# trap on it.
set(trapping "--model=${MODEL}" -mprofile=trapping-fp)
set(cases_mips "legacy|QUIET_BIT_SET" "nan2008|QUIET_BIT_CLEAR")
set(cases_x86_64 "x86|QUIET_BIT_CLEAR")
foreach(case IN LISTS cases_${TEST_ARCH})
    string(REPLACE "|" ";" fields "${case}")
    list(GET fields 0 encoding)
    list(GET fields 1 signaling)
    foreach(quiet_bit QUIET_BIT_SET QUIET_BIT_CLEAR)
        compile(${encoding}-${quiet_bit} ${${encoding}} ${trapping} -D${quiet_bit})
        if(quiet_bit STREQUAL signaling)
            if(status EQUAL 0 OR NOT stderr MATCHES
               "nan_encoding[.]x:[0-9]+:[0-9]+: error: floating-point operation raises the enabled 'invalid' exception during translation-time evaluation")
                message(FATAL_ERROR "${encoding}: ${quiet_bit} is not signaling\n${stderr}")
            endif()
        elseif(encoding STREQUAL "legacy")
            if(status EQUAL 0 OR NOT stderr MATCHES
               "nan_encoding[.]x:[0-9]+:[0-9]+: error: floating-point operation with a NaN operand may trap on the target FPU during translation-time evaluation")
                message(FATAL_ERROR "legacy: the square root of a quiet NaN is evaluated\n${stderr}")
            endif()
        elseif(NOT status EQUAL 0)
            message(FATAL_ERROR "${encoding}: ${quiet_bit} is not quiet\n${stderr}")
        endif()
    endforeach()
endforeach()

# encoding, the quotient of a quiet by a signaling NaN, their widened
# signaling NaN
set(cases_mips "nan2008|2145386498")
set(cases_x86_64 "x86|2143289345")
foreach(case IN LISTS cases_${TEST_ARCH})
    string(REPLACE "|" ";" fields "${case}")
    list(GET fields 0 encoding)
    list(GET fields 1 quotient)
    compile(${encoding}-propagation ${${encoding}} -DPROPAGATION)
    if(NOT status EQUAL 0 OR
       NOT assembly MATCHES "\npropagated:\n\t[.]long ${quotient}\n" OR
       NOT assembly MATCHES "\nwidened:\n\t[.]quad 9222246138021675008\n")
        message(FATAL_ERROR "${encoding}: NaN operands do not propagate\n${stderr}\n${assembly}")
    endif()
endforeach()

if(NOT TEST_ARCH STREQUAL "mips")
    return()
endif()

# A legacy MIPS FPU produces the default NaN for a signaling NaN operand
# alone, but a quiet NaN operand of an arithmetic operation or any NaN
# operand of a conversion may trap, so only optional evaluation, which
# leaves the operation to run time, accepts one.
compile(legacy-signaling ${legacy} -DLEGACY_SIGNALING)
if(NOT status EQUAL 0 OR NOT assembly MATCHES "\nsignaling_sum:\n\t[.]long 2143289343\n")
    message(FATAL_ERROR "legacy: a signaling NaN operand does not produce the default NaN\n${stderr}")
endif()
foreach(case "QUIET|21:49" "CONVERSION|23:22")
    string(REPLACE "|" ";" fields "${case}")
    list(GET fields 0 kind)
    list(GET fields 1 position)
    compile(legacy-${kind} ${legacy} -DLEGACY_${kind})
    if(status EQUAL 0 OR NOT stderr MATCHES
       "nan_encoding[.]x:${position}: error: floating-point operation with a NaN operand may trap on the target FPU during translation-time evaluation")
        message(FATAL_ERROR "legacy ${kind}: a NaN operand is evaluated\n${stderr}")
    endif()
endforeach()
compile(legacy-runtime ${legacy} -DLEGACY_RUNTIME)
if(NOT status EQUAL 0 OR NOT assembly MATCHES "add[.]s")
    message(FATAL_ERROR "legacy: optional evaluation does not leave the NaN operand to run time\n${stderr}\n${assembly}")
endif()
