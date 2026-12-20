# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A local aligned beyond the stack gets an address of its own on MIPS and
# AArch64: the function rounds the address of a larger slot up once, its
# frame is not realigned, and fp stays free for values on MIPS under
# -fomit-frame-pointer and remains the plain frame pointer under
# -fno-omit-frame-pointer and with a variable-length array.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(body label symbol result)
    execute_process(COMMAND "${CC}" -S -fno-eval-calls ${ARGN} "${SOURCE}"
                            -o "${OUTPUT}/${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}/${label}.s" text)
    string(FIND "${text}" "\n${symbol}:" start)
    if(start EQUAL -1)
        message(FATAL_ERROR "${label}: no ${symbol}\n${text}")
    endif()
    string(SUBSTRING "${text}" ${start} -1 tail)
    string(FIND "${tail}" ".size ${symbol}," end)
    string(SUBSTRING "${tail}" 0 ${end} text)
    set(${result} "${text}" PARENT_SCOPE)
endfunction()

set(fp "\\$(fp|30)")
if(TEST_ARCH STREQUAL "aarch64")
    foreach(level O0 O2)
        body(aarch64-${level} lines text -${level} -target aarch64-none-elf -DNO_VLA)
        if(NOT text MATCHES "\n\tand x[0-9]+, x[0-9]+, #0xffffffffffffffc0\n")
            message(FATAL_ERROR "aarch64 ${level}: lines does not round its local's address\n${text}")
        endif()
    endforeach()
    return()
endif()

set(sp "\\$(sp|29)")
foreach(config "o32|-mprofile=vr4300-o32" "n64|-mprofile=n64" "r3000|-mprofile=r3000-o32"
               "mips64|-target;mips64el-unknown-elf;-mabi=n64;-march=mips64")
    string(REPLACE "|" ";" fields "${config}")
    list(GET fields 0 name)
    list(REMOVE_AT fields 0)
    foreach(symbol spans lines)
        body(${name}-${symbol} ${symbol} text -O2 ${fields})
        if(text MATCHES "\n\t[a-z]+\t${fp},${sp}" OR text MATCHES "\n\tand\t${fp},")
            message(FATAL_ERROR "${name}: ${symbol} sets a frame pointer\n${text}")
        endif()
        if(NOT text MATCHES "\n\tand\t")
            message(FATAL_ERROR "${name}: ${symbol} does not round its local's address\n${text}")
        endif()
        body(${name}-${symbol}-fp ${symbol} text -O2 -fno-omit-frame-pointer ${fields})
        if(NOT text MATCHES "\n\tmove\t${fp},${sp}\n" OR text MATCHES "\n\tand\t${fp},")
            message(FATAL_ERROR "${name}: ${symbol} realigns its frame pointer\n${text}")
        endif()
    endforeach()
    body(${name}-array with_array text -O2 ${fields})
    if(NOT text MATCHES "\n\tmove\t${fp},${sp}\n" OR text MATCHES "\n\tand\t${fp},")
        message(FATAL_ERROR "${name}: with_array realigns its frame pointer\n${text}")
    endif()
endforeach()
