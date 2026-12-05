# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# VR4300 code of test/backend/machine/loop_constants.x: a constant leaves a
# loop whose call is rare; a record's fields share one high part through an
# index, while fields beyond the record's alignment share the whole
# address; two branches on one comparison each test it; and a byte loop
# exits on its pointer. Each control turns its rule off.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()

function(compile_variant name)
    execute_process(
        COMMAND "${CC}" -S -O2 -mprofile=vr4300-o32 -fno-unroll-loops ${ARGN}
                "${SOURCE}" -o "${OUTPUT}.${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} compilation failed\n${stdout}\n${stderr}")
    endif()
endfunction()

function(function_body output symbol result)
    file(READ "${output}" assembly)
    string(FIND "${assembly}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${output} does not define ${symbol}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," length)
    if(length EQUAL -1)
        message(FATAL_ERROR "${output} does not terminate ${symbol}")
    endif()
    string(SUBSTRING "${tail}" 0 ${length} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

# Whether `first` occurs in `body` before `second`.
function(precedes body first second result)
    string(FIND "${body}" "${first}" a)
    string(FIND "${body}" "${second}" b)
    if(NOT a EQUAL -1 AND NOT b EQUAL -1 AND a LESS b)
        set(${result} TRUE PARENT_SCOPE)
    else()
        set(${result} FALSE PARENT_SCOPE)
    endif()
endfunction()

compile_variant(enabled)
compile_variant(no_licm -fno-move-loop-invariants)
compile_variant(no_fusion -fno-compare-branch-fusion)
compile_variant(no_combine -fno-combine-addresses)
compile_variant(no_ivopts -fno-ivopts)
get_filename_component(source_directory "${SOURCE}" DIRECTORY)
compile_variant(profiled
    "-fprofile-sample-use=${source_directory}/loop_constants.prof")

# The -1 that each pass compares with is formed before the loop's load,
# although the loop calls.
function_body("${OUTPUT}.enabled.s" cold_calls cold)
function_body("${OUTPUT}.no_licm.s" cold_calls cold_inside)
precedes("${cold}" ",-1\n" "\tlw\t" cold_hoisted)
precedes("${cold_inside}" ",-1\n" "\tlw\t" cold_inside_hoisted)
if(NOT cold_hoisted OR cold_inside_hoisted OR NOT cold MATCHES "\tjal\trare\n")
    message(FATAL_ERROR "the constant did not leave the loop with a rare call, "
        "or -fno-move-loop-invariants was ignored\n"
        "enabled:\n${cold}\nwithout:\n${cold_inside}")
endif()

# The fields at offsets 0, 4, 8, and 12 of a 16-byte record share the high
# part of offset 0; fields at 0 and 84 of a 4-byte record share the whole
# address instead.
function_body("${OUTPUT}.enabled.s" rec_fields records)
function_body("${OUTPUT}.no_combine.s" rec_fields records_apart)
function_body("${OUTPUT}.enabled.s" wide_sum wide)
string(REGEX MATCHALL "%hi\\(recs" record_highs "${records}")
list(LENGTH record_highs record_high_count)
if(NOT record_high_count EQUAL 1 OR
   NOT records MATCHES "\t[ls]w\t[$][a-z0-9]+,%lo\\(recs\\+12\\)\\(" OR
   records MATCHES "%lo\\(recs\\)\n" OR
   NOT records_apart MATCHES "addiu\t[$][a-z0-9]+,[$][a-z0-9]+,%lo\\(recs\\)\n" OR
   NOT wide MATCHES "addiu\t[$][a-z0-9]+,[$][a-z0-9]+,%lo\\(wides\\)\n" OR
   wide MATCHES "%lo\\(wides\\+")
    message(FATAL_ERROR "record fields did not share their high part within "
        "the alignment, or -fno-combine-addresses was ignored\n"
        "enabled:\n${records}\nwithout:\n${records_apart}\nwide:\n${wide}")
endif()

# A profile that shows rare_fields' field reads never ran moves them to its
# cold part, and the hot part, which forms the address, forms it whole.
file(READ "${OUTPUT}.profiled.s" profiled)
string(FIND "${profiled}" "\nrare_fields.cold:\n" cold_start)
function_body("${OUTPUT}.profiled.s" rare_fields rare_hot)
if(cold_start EQUAL -1 OR
   NOT rare_hot MATCHES "addiu\t[$][a-z0-9]+,[$][a-z0-9]+,%lo\\(recs\\)\n")
    message(FATAL_ERROR "rare_fields has no cold part, or its hot part formed "
        "only the high part of the address that its cold part reads\n"
        "${profiled}")
endif()

# Both branches compare the operands; no 0/1 value is formed.
function_body("${OUTPUT}.enabled.s" two_tests tests)
function_body("${OUTPUT}.no_fusion.s" two_tests tests_apart)
string(REGEX MATCHALL "\tb(eq|ne)l?\t[$][a-z0-9]+,[$][a-z0-9]+," tested "${tests}")
list(LENGTH tested tested_count)
if(NOT tested_count EQUAL 2 OR tests MATCHES "\t(xor|sltiu|sltu)\t" OR
   NOT tests_apart MATCHES "\tsltiu\t")
    message(FATAL_ERROR "a comparison two branches read was formed as a "
        "value, or -fno-compare-branch-fusion was ignored\n"
        "enabled:\n${tests}\nwithout:\n${tests_apart}")
endif()

# The byte loop advances a pointer and compares it with its end.
function_body("${OUTPUT}.enabled.s" byte_sum bytes)
function_body("${OUTPUT}.no_ivopts.s" byte_sum bytes_indexed)
if(bytes MATCHES "\tslt\t" OR NOT bytes MATCHES "\tlbu\t[$][a-z0-9]+,0\\(" OR
   NOT bytes_indexed MATCHES "\tslt\t")
    message(FATAL_ERROR "the byte loop did not exit on its pointer, or "
        "-fno-ivopts was ignored\n"
        "enabled:\n${bytes}\nwithout:\n${bytes_indexed}")
endif()

# The floating scale and the two-word mask cross the call only when their
# update runs often enough to pay for the preserved registers. The sample
# counts 10 calls even though the loop line has 1000 samples at entry.
function_body("${OUTPUT}.enabled.s" rare_updates rare_update)
function_body("${OUTPUT}.enabled.s" frequent_updates frequent_update)
function_body("${OUTPUT}.profiled.s" rare_updates sampled_update)
foreach(upper 15872 4660)
    precedes("${rare_update}" "\tjal\tobserve\n" ",${upper}\n" rare_local)
    precedes("${frequent_update}" ",${upper}\n" "\tjal\tobserve\n" frequent_hoisted)
    precedes("${sampled_update}" ",${upper}\n" "\tjal\tobserve\n" sampled_hoisted)
    if(NOT rare_local OR NOT frequent_hoisted OR NOT sampled_hoisted)
        message(FATAL_ERROR "literal placement across the call\n${rare_update}\n${frequent_update}\n${sampled_update}")
    endif()
endforeach()
if(rare_update MATCHES "\tsdc1\t" OR NOT frequent_update MATCHES "\tsdc1\t")
    message(FATAL_ERROR "unexpected floating save\n${rare_update}\n${frequent_update}")
endif()
