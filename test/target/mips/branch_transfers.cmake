# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

foreach(mode O2 Os Oz no-slots)
    if(mode STREQUAL "no-slots")
        set(flags -O2 -fno-delayed-branch)
    else()
        set(flags -${mode})
    endif()
    # The second test of transfer_zero forms its own zero.
    execute_process(
        COMMAND "${CC}" -S -mprofile=vr4300-o32 ${flags} -fno-machine-cse "${SOURCE}"
                -o "${OUTPUT}-${mode}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${mode} compilation failed\n${errors}")
    endif()
    file(READ "${OUTPUT}-${mode}.s" assembly)
    string(REGEX MATCH "[.]ent ([^\r\n]*_transfer_zero)\n" declaration "${assembly}")
    set(symbol "${CMAKE_MATCH_1}")
    string(FIND "${assembly}" "\n${symbol}:\n" first)
    string(FIND "${assembly}" "\n.end ${symbol}" last)
    if(symbol STREQUAL "" OR first EQUAL -1 OR last EQUAL -1)
        message(FATAL_ERROR "${mode} has no floating-zero test")
    endif()
    math(EXPR length "${last} - ${first}")
    string(SUBSTRING "${assembly}" ${first} ${length} body)
    string(REGEX MATCH
        "\n\tb[a-z0-9]*\t[^\n]*\n\tmtc1\t[$]zero,[$]f[0-9]+"
        transfer_slot "${body}")
    if(mode STREQUAL "O2")
        # The VR4300 interlocks the transfer, so its reader follows it.
        if(transfer_slot STREQUAL "" OR NOT body MATCHES
           "\n\tmtc1\t[$]zero,[$]f[0-9]+\n([.]L[^\n]+:\n)*\tc[.]lt[.]s")
            message(FATAL_ERROR "missing successor transfer or its reader\n${body}")
        endif()
    elseif(NOT transfer_slot STREQUAL "")
        message(FATAL_ERROR "${mode} copied a floating-zero transfer\n${body}")
    endif()
    if(mode STREQUAL "O2")
        # The loop either annuls the exit operation on its backedge, or
        # takes the backedge through its rotate with the first move in
        # the slot. In the latter layout the rotate falls into the loop.
        string(REGEX MATCH "\\.Lcross[.]mips[.][0-9_]+[.]tmp[.][0-9]+:\n\tmove[^\n]*\n\tmove[^\n]*\n[^:]*:\n\tsub[.]s" rotate "${assembly}")
        string(REGEX MATCH "^[^:]+" entry "${rotate}")
        if(NOT assembly MATCHES "\n\tbc1[ft]l\t[^\n]+\n\txori\t[^\n]*,17\n" AND
           (entry STREQUAL "" OR NOT assembly MATCHES "\n\tbc1[ft]l\t${entry}\n\tmove\t"))
            message(FATAL_ERROR "neither the exit operation nor the loop-carried rotate filled its slot")
        endif()
        # Copies that stay leave more values without a register.
        execute_process(
            COMMAND "${CC}" -S -mprofile=vr4300-o32 ${flags} -fno-machine-cse -fno-cprop-registers
                    "${SOURCE}" -o "${OUTPUT}-homes.s" COMMAND_ERROR_IS_FATAL ANY)
        file(READ "${OUTPUT}-homes.s" homes)
        string(REGEX MATCH "[.]ent ([^\r\n]*_transfer_edge_homes)\n"
            home_declaration "${homes}")
        set(home_symbol "${CMAKE_MATCH_1}")
        string(FIND "${homes}" "\n${home_symbol}:\n" home_first)
        string(FIND "${homes}" "\n.end ${home_symbol}" home_last)
        math(EXPR home_length "${home_last} - ${home_first}")
        string(SUBSTRING "${homes}" ${home_first} ${home_length} home_body)
        if(NOT home_body MATCHES "\n\tb\t[^\n]+\n\tlw\t[^\n]*[(][$]sp[)]")
            message(FATAL_ERROR "missing edge frame-home load in a jump slot")
        endif()
    endif()
    if(NOT mode STREQUAL "no-slots" AND NOT assembly MATCHES
       "\n\tjal\ttransfer_stack_sink\n\tsw\t[^\n]*[(][$]sp[)]")
        message(FATAL_ERROR "${mode} has no stack argument in its call slot")
    endif()
    string(REGEX MATCH
        "\n\tjal\t[^\n]*_transfer_store_sink\n\tsw\t"
        store_slot "${assembly}")
    if(mode STREQUAL "no-slots")
        if(NOT store_slot STREQUAL "")
            message(FATAL_ERROR "disabled filler moved the call store")
        endif()
    elseif(store_slot STREQUAL "")
        message(FATAL_ERROR "${mode} did not fill the call slot with a store")
    endif()
endforeach()

# A GOT load is a memory access even though call placement emits it.
# The body store must precede that load, rather than wait in the call slot.
foreach(mode O2 Os Oz)
    execute_process(
        COMMAND "${CC}" -S -mprofile=vr4300-o32 -${mode} -fpic
                "${CMAKE_CURRENT_LIST_DIR}/call_store_order.x"
                -o "${OUTPUT}-pic-${mode}.s"
        RESULT_VARIABLE status ERROR_VARIABLE errors)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${mode} PIC compilation failed\n${errors}")
    endif()
    file(READ "${OUTPUT}-pic-${mode}.s" assembly)
    if(NOT assembly MATCHES
       "\n\tsw\t[^\n]+\n\tlw\t[^\n]*%call16[(]slot_order_read[)]")
        message(FATAL_ERROR "${mode} reordered a body store past a GOT load\n${assembly}")
    endif()
endforeach()

# The R3000 needs a gap on the edge that resumes just after a copied
# compare or zero transfer. The original instruction supplies the same
# gap on the ordinary entry. A better block order leaves no such edge.
execute_process(
    COMMAND "${CC}" -S -mprofile=r3000-o32 -O2 -fno-reorder-blocks -fno-machine-cse
            "${SOURCE}" -o "${OUTPUT}-r3000.s"
    RESULT_VARIABLE status ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "R3000 compilation failed\n${errors}")
endif()
file(READ "${OUTPUT}-r3000.s" assembly)
foreach(case "c[.]eq[.]s|bc1" "mtc1|c[.]lt[.]s")
    string(REPLACE "|" ";" fields "${case}")
    list(GET fields 0 producer)
    list(GET fields 1 consumer)
    string(REGEX MATCH "\n\tb\t([.]L[^\n]+)\n\t${producer}\t" slot "${assembly}")
    if(slot STREQUAL "")
        message(FATAL_ERROR "R3000 did not copy ${producer} to a jump slot")
    endif()
    string(REPLACE "." "[.]" resume "${CMAKE_MATCH_1}")
    if(NOT assembly MATCHES "\n\t${producer}\t[^\n]+\n${resume}:\n\tnop\n\t${consumer}")
        message(FATAL_ERROR "R3000 resume is missing the ${producer} hazard gap")
    endif()
endforeach()
