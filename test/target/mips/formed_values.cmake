# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# In formed_values.x, the loop of masked reloads nothing from the frame
# after its calls, with or without -frematerialize, under o32 on the VR4300
# and R3000 and in the n64 profile; and settled, under n64, forms the
# address of a record again at each read, a high part of each field's
# address with the low part in the access, and the address of a small
# array in the argument register that passes it, off $gp with a data base
# and only there under -Os, where a reload is one instruction; under
# -fno-rematerialize it keeps the record's address instead. A value just
# stored into its home is not reloaded after the frame saves that the
# prologue block runs next (crowded under -Os). formed_unaligned.x compiles
# with few registers.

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

foreach(config
        "o32|-O2;-mprofile=vr4300-o32;-mfix4300"
        "o32-plain|-O2;-mprofile=vr4300-o32;-mfix4300;-fno-rematerialize"
        "r3000|-O2;-mprofile=r3000-o32"
        "r3000-plain|-O2;-mprofile=r3000-o32;-fno-rematerialize"
        "n64-profile|-O2;-mprofile=n64;-mdata-bases=mips-gp")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    compile(${name} ${fields})
    function_body(${name} masked body)
    if(body MATCHES "\n\tl[wd]\t\\$(v[01]|a[0-3]|t[0-9]),-?[0-9]+\\(\\$sp\\)\n")
        message(FATAL_ERROR "${name} masked reloads a value from the frame\n${body}")
    endif()
endforeach()

set(n64 -target mips64-unknown-elf -mabi=n64 -march=mips64)
compile(n64 -O2 ${n64})
compile(n64-gp -O2 ${n64} -mdata-bases=mips-gp)
compile(n64-plain -O2 ${n64} -fno-rematerialize)
compile(n64-size -Os ${n64} -mdata-bases=mips-gp)
function_body(n64 settled body)
# Frame saves of the prologue block may run between a formation and its read.
set(saves "(\tsd\t\\$[0-9]+,[0-9]+\\(\\$29\\)\n)*")
if(NOT body MATCHES "\n\tlui\t\\$[0-9]+,%hi\\(game\\+10\\)\n${saves}\tlbu\t\\$[0-9]+,%lo\\(game\\+10\\)\\(\\$[0-9]+\\)\n" OR
   NOT body MATCHES "\n\tlui\t\\$[0-9]+,%hi\\(game\\+14\\)\n${saves}\tlh\t\\$[0-9]+,%lo\\(game\\+14\\)\\(\\$[0-9]+\\)\n" OR
   NOT body MATCHES "\n\tlui\t\\$4,%hi\\(options\\)\n${saves}\tdaddiu\t\\$4,\\$4,%lo\\(options\\)\n")
    message(FATAL_ERROR "n64 settled does not form its addresses at their reads\n${body}")
endif()
function_body(n64-gp settled body)
if(NOT body MATCHES "\n\tdaddiu\t\\$4,\\$28,%gp_rel\\(options\\)\n")
    message(FATAL_ERROR "n64 settled does not form the small array's address off $gp\n${body}")
endif()
function_body(n64-plain settled body)
if(body MATCHES "%hi\\(game\\+" OR NOT body MATCHES "%lo\\(game\\)\n")
    message(FATAL_ERROR "-fno-rematerialize settled forms the record's address again\n${body}")
endif()
function_body(n64-size settled body)
if(body MATCHES "%hi\\(game\\+" OR
   NOT body MATCHES "\n\tdaddiu\t\\$[0-9]+,\\$28,%gp_rel\\(options\\)\n")
    message(FATAL_ERROR "-Os settled forms more than one instruction again\n${body}")
endif()

get_filename_component(source_dir "${SOURCE}" DIRECTORY)
execute_process(COMMAND "${CC}" -S -mprofile=n64 -O2 -fno-eval-calls
    "${source_dir}/formed_slots.x" -o "${OUTPUT}.slots.s"
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "formed slot compilation failed: ${stderr}")
endif()
function_body(slots repeated_slots body)
if(body MATCHES "\n\tnop" OR NOT body MATCHES "jal\tsample_call\n\tlw\t")
    message(FATAL_ERROR "formed reads do not fill the call slots\n${body}")
endif()

compile(o32-size -Os -mprofile=vr4300-o32 -mfix4300)
file(READ "${OUTPUT}.o32-size.s" assembly)
string(REGEX REPLACE "\n(\\.cfi|\\.loc|\\.Lcross)[^\n]*" "" assembly "${assembly}")
set(saves "(\ts[wd](c1)?\t\\$(ra|s[0-8]|fp|f2[0-9]|f3[01]),[0-9]+\\(\\$sp\\)\n)+")
string(REGEX MATCHALL "\tsw\t\\$[a-z0-9]+,[0-9]+\\(\\$sp\\)\n${saves}\tlw\t\\$[a-z0-9]+,[0-9]+\\(\\$sp\\)\n"
       candidates "${assembly}")
foreach(candidate IN LISTS candidates)
    string(REGEX MATCH "^\tsw\t\\$([a-z0-9]+),([0-9]+)\\(" stored "${candidate}")
    set(home "${CMAKE_MATCH_1},${CMAKE_MATCH_2}")
    string(REGEX MATCH "\tlw\t\\$([a-z0-9]+),([0-9]+)\\(\\$sp\\)\n$" loaded "${candidate}")
    if(home STREQUAL "${CMAKE_MATCH_1},${CMAKE_MATCH_2}")
        message(FATAL_ERROR "-Os reloads a value it just stored into its home\n${candidate}")
    endif()
endforeach()

get_filename_component(directory "${SOURCE}" DIRECTORY)
set(fixed t4 t5 t6 t7 s2 s3 s4 s5 s6 s7)
list(TRANSFORM fixed PREPEND "-ffixed-")
execute_process(
    COMMAND "${CC}" -target mips-unknown-elf -mprofile=vr4300-o32 -Os ${fixed} -w
            -S "${directory}/formed_unaligned.x" -o "${OUTPUT}.unaligned.s"
    RESULT_VARIABLE status ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "formed_unaligned.x does not compile\n${stderr}")
endif()
