# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(check symbol pattern reject)
    string(REGEX MATCH "\n${symbol}:\n[^;]*[.]end ${symbol}" body "${assembly}")
    if(NOT body OR NOT body MATCHES "${pattern}" OR body MATCHES "${reject}")
        message(FATAL_ERROR "${cpu} ${symbol} has unexpected memory operations\n${body}")
    endif()
endfunction()

foreach(cpu r3000 vr4300 mips32r2)
    execute_process(COMMAND "${CC}" -target mips-unknown-elf -mabi=o32
        -march=${cpu} -O2 -S "${SOURCE}" -o "${OUTPUT}.${cpu}.s"
        RESULT_VARIABLE status ERROR_VARIABLE error)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${cpu} unaligned floating assembly failed\n${error}")
    endif()
    file(READ "${OUTPUT}.${cpu}.s" assembly)
    check(load_single "\tlwl\t.*\tlwr\t.*\tmtc1\t" "\t(lbu|sb|lwc1)\t")
    check(store_single "\tmfc1\t.*\tswl\t.*\tswr\t" "\t(lbu|sb|swc1)\t")
    check(load_half "\tlb\t.*\tlbu\t" "\tsra\t[^\n]*,16[\n]|\tseh\t")
    if(cpu STREQUAL vr4300)
        check(load_double "\tldl\t.*\tldr\t.*\tdmtc1\t" "\t(lbu|sb|ldc1)\t")
        check(store_double "\tdmfc1\t.*\tsdl\t.*\tsdr\t" "\t(lbu|sb|sdc1)\t")
    else()
        check(load_double "\tlwl\t.*\tlwr\t.*\tlwl\t.*\tlwr\t"
              "\t(lbu|sb|ldc1)\t")
        check(store_double "\tswl\t.*\tswr\t.*\tswl\t.*\tswr\t"
              "\t(lbu|sb|sdc1)\t")
    endif()
endforeach()
