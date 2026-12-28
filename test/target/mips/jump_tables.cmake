# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Jump tables on MIPS. A dense switch of SOURCE dispatches through a table
# under each configuration: SLTIU checks the range, and the entry's load
# feeds JR. -fno-jump-tables keeps the compare-and-branch ladder. Absolute
# tables hold words, or doublewords under the large code model, that
# R_MIPS_32 or R_MIPS_64 relocate; PIC tables hold .gpword entries, and no
# absolute relocation reaches their data. Under a data base of MODEL that
# takes compiler constants, a table lies in its section and the dispatch
# loads the entry %gp_rel off $gp.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE MODEL OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
find_program(LLVM_READELF NAMES llvm-readelf REQUIRED)
file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}")

function(run_cc label)
    execute_process(COMMAND "${CC}" ${ARGN} RESULT_VARIABLE status OUTPUT_VARIABLE stdout
                    ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed\n${stdout}\n${stderr}")
    endif()
endfunction()

# The assembly of FUNCTION, from its label to its .end.
function(function_body assembly function result)
    string(FIND "${assembly}" "\n${function}:" start)
    if(start LESS 0)
        message(FATAL_ERROR "missing function ${function}\n${assembly}")
    endif()
    string(SUBSTRING "${assembly}" ${start} -1 body)
    string(FIND "${body}" "\n.end ${function}" end)
    string(SUBSTRING "${body}" 0 ${end} body)
    set(${result} "${body}" PARENT_SCOPE)
endfunction()

# The relocation types of the data of OBJECT in sections matching SECTION.
function(data_relocations object section result)
    execute_process(COMMAND "${LLVM_READELF}" -r --wide "${object}" OUTPUT_VARIABLE text
                    RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "cannot read the relocations of ${object}")
    endif()
    string(REPLACE ";" "," text "${text}")
    string(REPLACE "\n" ";" lines "${text}")
    set(rodata FALSE)
    set(types "")
    foreach(line IN LISTS lines)
        if(line MATCHES "^Relocation section '([^']+)'")
            string(REGEX MATCH "${section}" rodata "${CMAKE_MATCH_1}")
        elseif(rodata AND line MATCHES " (R_MIPS_[A-Z0-9_]+)")
            list(APPEND types "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES types)
    set(${result} "${types}" PARENT_SCOPE)
endfunction()

# NAME|LEVEL|FUNCTION|ENTRY|RELOCATION|OPTIONS
foreach(case
        "vr4300|O2|state_step|word|R_MIPS_32|-mprofile=vr4300-o32 -mfix4300"
        "vr4300_oz|Oz|state_step|word|R_MIPS_32|-mprofile=vr4300-o32 -mfix4300"
        "r3000|O2|state_step|word|R_MIPS_32|-mprofile=r3000-o32"
        "mips32r2|O2|opcode|word|R_MIPS_32|-target mipsel-unknown-elf -mabi=o32 -march=mips32r2"
        "mips32r2_os|Os|state_step|word|R_MIPS_32|-target mips-unknown-elf -mabi=o32 -march=mips32r2"
        "mips32r6|O2|opcode|word|R_MIPS_32|-target mips-unknown-elf -mabi=o32 -march=mips32r6"
        "allegrex|O2|opcode|word|R_MIPS_32|-mprofile=psp-allegrex"
        "n64|O2|state_step|word|R_MIPS_32|-mprofile=mips64-n64"
        "n64_os|Os|opcode|word|R_MIPS_32|-target mips64el-unknown-elf -mabi=n64 -march=mips64r2"
        "large|O2|opcode|dword|R_MIPS_64|-mprofile=mips64-n64 -mcmodel=large"
        "no_shared|O2|opcode|word|R_MIPS_32|-target mipsel-unknown-elf -march=mips32r2 -mabicalls -mno-shared"
        "pic|O2|opcode|gpword|R_MIPS_GPREL32|-target mips-unknown-elf -march=vr4300 -fPIC"
        "n64_pic|Os|opcode|gpword|R_MIPS_GPREL32|-target mips64-unknown-elf -mabi=n64 -march=mips3 -fPIC"
        "data_base|O2|state_step|word|R_MIPS_32|-mprofile=vr4300-o32 --model=${MODEL} -mdata-bases=jump-table-pool")
    string(REPLACE "|" ";" fields "${case}")
    list(GET fields 0 name)
    list(GET fields 1 level)
    list(GET fields 2 function)
    list(GET fields 3 entry)
    list(GET fields 4 relocation)
    list(GET fields 5 options)
    separate_arguments(options UNIX_COMMAND "${options}")
    set(base "${OUTPUT}/${name}")
    # The jump's slot is planned with the other transfers', after the
    # fixed bundles; without the filler it holds a NOP.
    execute_process(COMMAND "${CC}" -S -${level} ${options} --print-machine-after=bundle-fixed-delay-slots
                    "${SOURCE}" -o "${base}.s" RESULT_VARIABLE status ERROR_VARIABLE machine)
    if(NOT status EQUAL 0 OR NOT machine MATCHES "indirect-branch [^\n]*\n" OR
       machine MATCHES "indirect-branch [^\n]*\n    delay-slot ")
        message(FATAL_ERROR "${name}: the indirect jump's slot is fixed before planning\n${machine}")
    endif()
    execute_process(COMMAND "${CC}" -S -${level} ${options} -fno-delayed-branch
                    --print-machine-after=bundle-fixed-delay-slots "${SOURCE}" -o "${base}.unfilled.s"
                    RESULT_VARIABLE status ERROR_VARIABLE machine)
    if(NOT status EQUAL 0 OR NOT machine MATCHES "indirect-branch [^\n]*\n    delay-slot mips[.]nop\n")
        message(FATAL_ERROR "${name}: missing indirect jump bundle without the filler\n${machine}")
    endif()
    file(READ "${base}.s" assembly)
    function_body("${assembly}" ${function} body)
    if(level STREQUAL "O2")
        function_body("${assembly}" masked_step masked)
        if(masked MATCHES "\tsltiu\t" OR NOT masked MATCHES "[.]jump[.]table[.]")
            message(FATAL_ERROR "${name}: expected a direct dispatch on the masked index")
        endif()
    endif()
    if(NOT body MATCHES "\tsltiu\t[^\n]*,(9|16)\n" OR
       NOT body MATCHES "\\(\\.Lcross\\.mips\\.[0-9_]+\\.jump\\.table\\.0\\)")
        message(FATAL_ERROR "${name}: ${function} does not dispatch through a table\n${body}")
    endif()
    if(NOT assembly MATCHES "\\.jump\\.table\\.0:\n\t\\.${entry} \\.Lcross\\.mips\\.[0-9_]+\\.bb\\.[0-9]+\n")
        message(FATAL_ERROR "${name}: the table lacks .${entry} entries\n${assembly}")
    endif()
    run_cc("${name} ladder" -S -${level} ${options} -fno-jump-tables "${SOURCE}"
           -o "${base}.ladder.s")
    file(READ "${base}.ladder.s" ladder)
    if(ladder MATCHES "jump\\.table")
        message(FATAL_ERROR "${name}: -fno-jump-tables was ignored\n${ladder}")
    endif()
    run_cc("${name} object" -c -${level} ${options} "${SOURCE}" -o "${base}.o")
    set(section "\\.rodata")
    if(name STREQUAL "data_base")
        set(section "\\.sdata")
        if(NOT body MATCHES "\tlw\t[^\n]*,%gp_rel\\(\\.Lcross\\.mips\\.[0-9_]+\\.jump\\.table\\.0\\)\\(")
            message(FATAL_ERROR "${name}: the entry's load is not %gp_rel\n${body}")
        endif()
    endif()
    if(entry STREQUAL "gpword")
        set(offset "lo")
        if(name STREQUAL "n64_pic")
            set(offset "got_ofst")
        endif()
        if(NOT body MATCHES "\tlw\t[^\n]+,%${offset}\\(\\.Lcross\\.mips\\.[0-9_]+\\.jump\\.table\\.0\\)\\(" OR
           body MATCHES "\t(d?addiu)\t[^\n]+,%${offset}\\(\\.Lcross\\.mips\\.")
            message(FATAL_ERROR "${name}: PIC offset must be in the entry load\n${body}")
        endif()
    endif()
    data_relocations("${base}.o" "${section}" types)
    if(NOT types STREQUAL relocation)
        message(FATAL_ERROR "${name}: table relocations are '${types}', not ${relocation}")
    endif()
endforeach()
