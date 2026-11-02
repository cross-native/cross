# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The registers of call_pressure.x's loops across calls:
# - at -O3 on the VR4300, pressure's loop keeps its accumulators, counter,
#   and pointer in s0-s7 and fp without copies on its back edge, stores
#   nothing, and reloads only the bound, whose store follows its definition
#   outside the loop;
# - every MIPS ABI with preserved registers saves fp and keeps a value in
#   it, and -g describes the save;
# - fp stays the frame pointer, which only the frame code writes, under
#   -fno-omit-frame-pointer and in frames that allocate on the stack or
#   realign, and its home keeps all the bits that the ABI preserves.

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

# The loop around the first call: from the last label before it through the
# branch back to that label and its delay slot.
function(loop_around_call body result)
    string(FIND "${body}" "\tjal\t" call)
    string(SUBSTRING "${body}" 0 ${call} head)
    string(REGEX MATCHALL "\n\\.L[A-Za-z0-9_.]+:" labels "${head}")
    list(GET labels -1 label)
    string(REGEX REPLACE "^\n(.*):$" "\\1" label "${label}")
    string(FIND "${body}" "\n${label}:" start)
    string(SUBSTRING "${body}" ${start} -1 tail)
    string(REPLACE "." "\\." pattern "${label}")
    string(REGEX MATCH "^.*,${pattern}\n[^\n]*\n" loop "${tail}")
    if(loop STREQUAL "")
        message(FATAL_ERROR "no branch back to ${label}\n${body}")
    endif()
    set(${result} "${loop}" PARENT_SCOPE)
endfunction()

function(count pattern text result)
    string(REGEX MATCHALL "${pattern}" matches "${text}")
    list(LENGTH matches length)
    set(${result} ${length} PARENT_SCOPE)
endfunction()

# Register names are symbolic except under n64, where they are numeric.
set(fp "\\$(fp|30)")
set(sp "\\$(sp|29)")
set(at "\\$(at|1)")

# fp holds a value: its save, its restore, and other instructions name it,
# and it never becomes the frame pointer.
function(check_fp_value name symbol)
    function_body(${name} ${symbol} body)
    count("\n\t[a-z][a-z0-9.]*\t[^\n]*${fp}[,)\n]" "${body}" uses)
    if(NOT body MATCHES "\n\t(sw|sd)\t${fp}," OR uses LESS 3 OR
       body MATCHES "move\t${fp},${sp}")
        message(FATAL_ERROR "${name} ${symbol} keeps no value in fp\n${body}")
    endif()
endfunction()

# fp is the frame pointer, which only the frame code saves, sets, and
# restores.
function(check_fp_frame name symbol)
    function_body(${name} ${symbol} body)
    string(REGEX MATCHALL "\n\t[a-z][a-z0-9.]*\t${fp},[^\n]*" writes "${body}")
    foreach(write IN LISTS writes)
        if(NOT write MATCHES "^\n\t(move\t${fp},${sp}|(lw|ld|sw|sd)\t${fp},-?[0-9]+\\(${sp}\\)|d?addiu\t${fp},${sp},[0-9]+|and\t${fp},${fp},${at})$")
            message(FATAL_ERROR "${name} ${symbol} writes fp outside its frame code:${write}\n${body}")
        endif()
    endforeach()
    if(NOT body MATCHES "move\t${fp},${sp}" AND NOT body MATCHES "addiu\t${fp},${sp},")
        message(FATAL_ERROR "${name} ${symbol} sets no frame pointer\n${body}")
    endif()
endfunction()

compile(vr4300 -O3 -mprofile=vr4300-o32 -mfix4300)
function_body(vr4300 pressure body)
loop_around_call("${body}" loop)
count("\tjal\t" "${loop}" calls)
count("\n\t(lw|sw|ld|sd)\t[^\n]*\\(\\$sp\\)" "${loop}" accesses)
count("\n\t(sw|sd)\t[^\n]*\\(\\$sp\\)" "${loop}" stores)
if(NOT calls EQUAL 2 OR accesses GREATER 1 OR stores GREATER 0 OR NOT loop MATCHES "\\$fp")
    message(FATAL_ERROR
        "pressure's loop makes ${accesses} frame accesses, ${stores} of them stores, around ${calls} calls\n${loop}")
endif()
# Its only moves take a call's result or place an argument: the counter and
# its next value share a register, as each accumulator does with its update.
string(REGEX MATCHALL "\n\tmove\t[^\n]*" moves "${loop}")
foreach(move IN LISTS moves)
    if(NOT move MATCHES "^\n\tmove\t(\\$[a-z0-9]+,\\$v0|\\$a[0-3],\\$[a-z0-9]+)$")
        message(FATAL_ERROR "pressure's loop copies a loop value:${move}\n${loop}")
    endif()
endforeach()
check_fp_value(vr4300 pressure)

foreach(config
        "o32|-O2;-mprofile=vr4300-o32"
        "r3000|-O2;-mprofile=r3000-o32"
        "x32|-O2;-target;mips-unknown-elf;-march=mips32r2"
        "x64|-O2;-mprofile=vr4300-x64"
        "n64|-O2;-target;mips64el-unknown-elf;-mabi=n64;-march=mips64"
        "eabi32|-O2;-mprofile=psp-allegrex"
        "o32_size|-Oz;-mprofile=vr4300-o32")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    compile(${name} ${fields})
    check_fp_value(${name} pressure)
    check_fp_value(${name} crowded)
    check_fp_frame(${name} dynamic)
    check_fp_frame(${name} realigned)
endforeach()

compile(debug -O2 -g -mprofile=vr4300-o32)
check_fp_value(debug pressure)
function_body(debug pressure body)
if(NOT body MATCHES "\n\\.cfi_offset 30, ?-?[0-9]+\n")
    message(FATAL_ERROR "-g does not describe the save of fp\n${body}")
endif()

compile(frame_pointer -O3 -mprofile=vr4300-o32 -fno-omit-frame-pointer)
foreach(symbol pressure crowded dynamic realigned)
    check_fp_frame(frame_pointer ${symbol})
endforeach()

# Under x64 with 32-bit addresses, a frame pointer's home keeps the whole
# doubleword of the caller's fp.
compile(x64_frame_pointer -O2 -mprofile=vr4300-x64 -fno-omit-frame-pointer)
foreach(symbol pressure dynamic)
    check_fp_frame(x64_frame_pointer ${symbol})
    function_body(x64_frame_pointer ${symbol} body)
    if(NOT body MATCHES "\n\tsd\t\\$fp,[0-9]+\\(\\$sp\\)" OR
       NOT body MATCHES "\n\tld\t\\$fp,[0-9]+\\(\\$sp\\)")
        message(FATAL_ERROR "x64 ${symbol} saves less than the whole fp\n${body}")
    endif()
endforeach()
