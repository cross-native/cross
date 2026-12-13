# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Each compilation group emits pick::<u32>, an instance of a global generic,
# as a mergeable definition: a COMDAT group on ELF and COFF, a weak definition
# on Mach-O. ELF groups are also linked to show that the duplicate is dropped.

cmake_minimum_required(VERSION 3.20)

foreach(required CC FIRST SECOND OUTPUT TARGETS)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
find_program(LLVM_READOBJ NAMES llvm-readobj REQUIRED)
find_program(HOST_LLD NAMES ld.lld REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/../../support/mips_linker.cmake")

function(run_checked label)
    execute_process(COMMAND ${ARGN}
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed\n${stdout}\n${stderr}")
    endif()
    set(run_output "${stdout}" PARENT_SCOPE)
endfunction()

foreach(target IN LISTS TARGETS)
    set(objects)
    foreach(source FIRST SECOND)
        set(object "${OUTPUT}-${target}-${source}.o")
        run_checked("${target} ${source} object"
            "${CC}" -c -O2 -target "${target}" "${${source}}" -o "${object}")
        list(APPEND objects "${object}")
    endforeach()
    list(GET objects 0 first_object)
    if(target MATCHES "apple")
        find_program(LLVM_OBJDUMP NAMES llvm-objdump REQUIRED)
        foreach(object IN LISTS objects)
            run_checked("${target} weak jump table" "${LLVM_OBJDUMP}" --macho --syms
                        --section-headers --data-in-code "${object}")
            if(NOT run_output MATCHES "\n([0-9a-f]+) +w +F __TEXT,__text _pick::<u32>")
                message(FATAL_ERROR "missing weak definition in __text")
            endif()
            math(EXPR begin "0x${CMAKE_MATCH_1}")
            if(NOT run_output MATCHES "0x([0-9a-f]+) +48 JUMP_TABLE32")
                message(FATAL_ERROR "missing twelve-entry jump table")
            endif()
            math(EXPR table "0x${CMAKE_MATCH_1}")
            if(NOT run_output MATCHES "__text +([0-9a-f]+) +0+ TEXT")
                message(FATAL_ERROR "missing __text section")
            endif()
            math(EXPR end "0x${CMAKE_MATCH_1} - 48")
            if(table LESS_EQUAL begin OR NOT table EQUAL end)
                message(FATAL_ERROR "jump table does not follow pick in __text")
            endif()
            string(REGEX MATCHALL "\n[0-9a-f]+ [^\n]* __TEXT,__text " symbols "${run_output}")
            foreach(symbol IN LISTS symbols)
                string(REGEX MATCH "[0-9a-f]+" address "${symbol}")
                math(EXPR address "0x${address}")
                if(address GREATER begin)
                    message(FATAL_ERROR "another symbol splits the weak definition's atom")
                endif()
            endforeach()
        endforeach()
    elseif(target MATCHES "windows")
        run_checked("${target} symbols" "${LLVM_READOBJ}" --symbols
                    "${first_object}")
        if(NOT run_output MATCHES
               "Name: [.]text[$]pick::<u32>[^}]*Selection: Any" OR
           NOT run_output MATCHES
               "Name: [.]rdata[$]pick::<u32>[^}]*Selection: Associative")
            message(FATAL_ERROR
                "${target} instance or jump table is not a COMDAT\n${run_output}")
        endif()
    else()
        run_checked("${target} groups" "${LLVM_READOBJ}" --section-groups
                    "${first_object}")
        if(NOT run_output MATCHES
               "Type: COMDAT[^}]*Signature: pick::<u32>[^}]*[.]text[.]pick::<u32>")
            message(FATAL_ERROR
                "${target} instance is not in a COMDAT group\n${run_output}")
        endif()
        if(target MATCHES "^x86_64" AND NOT run_output MATCHES
               "Signature: pick::<u32>[^}]*[.]rodata[.]pick::<u32>")
            message(FATAL_ERROR
                "${target} jump table is not in the instance group\n${run_output}")
        endif()
        set(linker "${LLD}")
        if(target MATCHES "^x86_64")
            run_checked("${target} Cross link" "${CROSS_LD}" -e generic_instance_entry
                        ${objects} -o "${OUTPUT}-${target}-cross.elf")
            set(linker "${HOST_LLD}")
            set(emulation elf_x86_64)
        elseif(target MATCHES "^mips64el")
            set(emulation elf64ltsmip)
        elseif(target MATCHES "^mips64")
            set(emulation elf64btsmip)
        elseif(target MATCHES "^mipsel")
            set(emulation elf32ltsmip)
        else()
            set(emulation elf32btsmip)
        endif()
        run_checked("${target} link" "${linker}" -m ${emulation}
                    -e generic_instance_entry ${objects}
                    -o "${OUTPUT}-${target}.elf")
    endif()
endforeach()
