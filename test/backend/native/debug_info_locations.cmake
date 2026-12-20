# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# -g at -Og and -O2 describes a variable whose place changes with a DWARF 5
# location list on every native target: llvm-dwarfdump verifies the objects
# and GNU readelf reads the lists, which give registers, frame homes, and
# constants; -g changes no instruction.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must be set")
    endif()
endforeach()
find_program(LLVM_DWARFDUMP NAMES llvm-dwarfdump REQUIRED)
find_program(READELF NAMES readelf mips64-elf-readelf)

file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}")

function(run label)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE status
        OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed (${status})\n${stdout}\n${stderr}")
    endif()
    set(stdout "${stdout}" PARENT_SCOPE)
    set(stderr "${stderr}" PARENT_SCOPE)
endfunction()

function(expect label text)
    foreach(pattern IN LISTS ARGN)
        if(NOT text MATCHES "${pattern}")
            message(FATAL_ERROR "${label} lacks '${pattern}'\n${text}")
        endif()
    endforeach()
endfunction()

# The instruction lines of an assembly file, before its debugging sections.
function(code_lines output path)
    file(READ "${path}" text)
    string(FIND "${text}" "\n.section .debug_" cut)
    if(NOT cut EQUAL -1)
        string(SUBSTRING "${text}" 0 ${cut} text)
    endif()
    string(REGEX MATCHALL "\n\t[^.\n][^\n]*" lines "${text}")
    set(${output} "${lines}" PARENT_SCOPE)
endfunction()

set(configs_mips "o32\;mips-unknown-elf\;-mabi=o32" "n64\;mips64el-unknown-elf\;-mabi=n64")
set(configs_x86_64 "x86_64\;x86_64-unknown-linux-gnu\;")
set(configs_aarch64 "aarch64\;aarch64-none-elf\;")
foreach(config IN LISTS configs_${TEST_ARCH})
    list(GET config 0 name)
    list(GET config 1 triple)
    list(GET config 2 abi)
    foreach(level -Og -O2)
        set(base "${OUTPUT}/${name}${level}")
        run("cc ${name} ${level}" "${CC}" -c -g ${level} -target ${triple} ${abi}
            "${SOURCE}" -o "${base}.o")
        run("verify ${name} ${level}" "${LLVM_DWARFDUMP}" --verify "${base}.o")
        expect("verify ${name} ${level}" "${stdout}" "No errors[.]")
        run("lists ${name} ${level}" "${LLVM_DWARFDUMP}" --debug-loclists -v "${base}.o")
        expect("lists ${name} ${level}" "${stdout}" "version = 0x0005"
            "DW_LLE_start_length" "DW_OP_reg[0-9]+" "DW_OP_consts [+-]?[0-9]+, DW_OP_stack_value"
            "DW_LLE_end_of_list")
        # sum_to's loop counter and sum have locations in it.
        run("info ${name} ${level}" "${LLVM_DWARFDUMP}" --debug-info "${base}.o")
        string(REGEX MATCH "DW_AT_name\t[(]\"sum_to\"[)].*DW_AT_name\t[(]\"crowd\"[)]" sum_to "${stdout}")
        expect("info ${name} ${level}" "${sum_to}"
            "DW_AT_name\t[(]\"total\"[)]\n[^\n]*\n[^\n]*\n[^\n]*\n[^\n]*DW_AT_location\t[(]0x"
            "DW_AT_name\t[(]\"i\"[)]\n[^\n]*\n[^\n]*\n[^\n]*\n[^\n]*DW_AT_location\t[(]0x")
        if(READELF)
            run("readelf ${name} ${level}" "${READELF}" --debug-dump=loc "${base}.o")
            expect("readelf ${name} ${level}" "${stdout}" "Contents of the [.]debug_loclists section"
                "DW_OP_reg[0-9]+")
            if("${stdout}${stderr}" MATCHES "[Ww]arning|[Ee]rror")
                message(FATAL_ERROR "readelf ${name} ${level} complains\n${stdout}\n${stderr}")
            endif()
        endif()
        # -g changes no instruction.
        run("cc -S ${name} ${level}" "${CC}" -S ${level} -target ${triple} ${abi}
            "${SOURCE}" -o "${base}.s")
        run("cc -S -g ${name} ${level}" "${CC}" -S -g ${level} -target ${triple} ${abi}
            "${SOURCE}" -o "${base}-g.s")
        code_lines(plain "${base}.s")
        code_lines(described "${base}-g.s")
        if(NOT plain STREQUAL described)
            message(FATAL_ERROR "-g changed the ${name} ${level} code")
        endif()
    endforeach()
endforeach()
