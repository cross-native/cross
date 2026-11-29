# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Which values of cold_call_saves.x keep preserved registers:
# - under a speed goal, cached's parameters, which cross only the call of a
#   cache miss, stay in volatile registers stored around that call, and the
#   function saves no s-register;
# - the values that cross a call in cached_loop's loop, or both calls of
#   cached_twice, keep preserved registers;
# - under a size goal, where a split costs as many instructions as a save,
#   cached keeps them too.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile name)
    execute_process(
        COMMAND "${CC}" -S -fno-eval-calls ${ARGN} "${SOURCE}" -o "${OUTPUT}.${name}.s"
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

# Register names are symbolic except under n64, where they are numeric.
set(saved "\n\t(sw|sd)\t\\$(s[0-7]|1[6-9]|2[0-3]),")

function(expect_saves name symbol wanted)
    function_body(${name} ${symbol} body)
    if(wanted AND NOT body MATCHES "${saved}")
        message(FATAL_ERROR "${name} ${symbol} keeps no value in a preserved register\n${body}")
    elseif(NOT wanted AND body MATCHES "${saved}")
        message(FATAL_ERROR "${name} ${symbol} saves a preserved register\n${body}")
    endif()
endfunction()

compile(vr4300 -O2 -mprofile=vr4300-o32)
compile(r3000 -O2 -target mips-unknown-elf -march=r3000 -mabi=o32)
compile(n64 -O2 -mprofile=n64)
compile(size -Os -mprofile=vr4300-o32)
foreach(name vr4300 r3000 n64)
    expect_saves(${name} cached OFF)
    expect_saves(${name} cached_loop ON)
    expect_saves(${name} cached_twice ON)
    function_body(${name} cached body)
    if(NOT body MATCHES "\n\t(sw|sd)\t[^\n]*\\(\\$(sp|29)\\)\n[^\n]*\n?[^\n]*\n?[^\n]*\n?\tjal\trefresh\n")
        message(FATAL_ERROR "${name} cached stores nothing before its call\n${body}")
    endif()
endforeach()
expect_saves(size cached ON)
