# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

set(SOURCE "${CMAKE_CURRENT_LIST_DIR}/private_tail.x")
foreach(mode optimize-sibling-calls no-optimize-sibling-calls)
    execute_process(COMMAND "${CC}" -O2 -mprofile=vr4300-o32 -fno-eval-calls
        -f${mode} -S "${SOURCE}" -o "${OUTPUT}-${mode}.s" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${OUTPUT}-${mode}.s" asm)

    function(body name out)
        string(REGEX MATCH "\n((__cross_static_[0-9]+_)?${name}):\n" start "${asm}")
        if(NOT start)
            message(FATAL_ERROR "Missing ${name} in ${mode}")
        endif()
        set(symbol "${CMAKE_MATCH_1}")
        string(FIND "${asm}" "${start}" begin)
        string(FIND "${asm}" ".end ${symbol}" end)
        math(EXPR length "${end} - ${begin}")
        string(SUBSTRING "${asm}" ${begin} ${length} result)
        set(${out} "${result}" PARENT_SCOPE)
    endfunction()

    body(select_meter select_body)
    body(cold_route cold_body)
    body(hot_route hot_body)
    body(late_value late_body)
    body(reverse_row reverse_body)
    body(extend_row extend_body)
    body(deep_count direct_body)
    body(count_even even_body)
    body(count_odd odd_body)
    body(address_route address_body)
    body(keep_interface base_body)

    if(mode STREQUAL "optimize-sibling-calls")
        if(NOT select_body MATCHES "\\.frame\t\\\$sp,0," OR
           NOT select_body MATCHES "\tj\t[^\n]+_settle_meter" OR
           select_body MATCHES "\tjal\t")
            message(FATAL_ERROR "Fixed dispatcher kept a frame or a link call\n${select_body}")
        endif()
        if(NOT cold_body MATCHES "\tj\t[^\n]+_late_value" OR
           NOT hot_body MATCHES "\tj\t[^\n]+_late_value")
            message(FATAL_ERROR "Private forwarding calls did not become jumps")
        endif()
        if(NOT base_body MATCHES "\tj\t[^\n]+_add_digits")
            message(FATAL_ERROR "Result padding prevented a compatible private sibling call")
        endif()
        if(NOT reverse_body MATCHES "\tj\tdecode_row" OR
           NOT reverse_body MATCHES "\tsw\t[^\n]+\\(\\\$sp\\)")
            message(FATAL_ERROR "Sibling with incoming stack space did not transfer stack arguments")
        endif()
    elseif(NOT select_body MATCHES "\tjal\t[^\n]+_settle_meter" OR
           NOT cold_body MATCHES "\tjal\t[^\n]+_late_value" OR
           NOT hot_body MATCHES "\tjal\t[^\n]+_late_value" OR
           NOT base_body MATCHES "\tjal\t[^\n]+_add_digits" OR
           NOT reverse_body MATCHES "\tjal\tdecode_row")
        message(FATAL_ERROR "Sibling-call flag did not suppress the jumps")
    endif()

    if(NOT extend_body MATCHES "\tjal\tdecode_row" OR
       NOT address_body MATCHES "\tjal\t[^\n]+_late_value" OR
       NOT late_body MATCHES "\tjal\tsample_meter")
        message(FATAL_ERROR "An undersized, address-observable or ordinary call lost its boundary")
    endif()
    if(NOT direct_body MATCHES "\tjal\t[^\n]+_deep_count" OR
       NOT even_body MATCHES "\tjal\t[^\n]+_count_odd" OR
       NOT odd_body MATCHES "\tjal\t[^\n]+_count_even" OR
       "${direct_body}${even_body}${odd_body}" MATCHES "\t(sd|ld)\t")
        message(FATAL_ERROR "Private recursion widened word saves or lost a recursive edge")
    endif()
endforeach()
