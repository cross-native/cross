# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Jump tables on AArch64. A dense switch of SOURCE dispatches through a
# table: cmp and b.hi (or b.ls when the layout falls into the fallback)
# check the range, adrp and add address the table, and
# the entry that ldrsw loads, its block's offset from the table, gives the
# address that br takes. At size goals, byte entries count instructions
# from a code label materialized by adr. -fno-jump-tables keeps the ladder.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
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

# NAME|LEVEL|FUNCTION|CASES|OPTIONS
foreach(case "o2|O2|state_step|8|" "o3|O3|opcode|15|" "os|Os|opcode|15|"
             "byte_o2|O2|step_byte|9|" "byte_oz|Oz|step_byte|9|"
             "oz|Oz|state_step|8|" "pic|O2|opcode|15|-fpic"
             "pic_size|Oz|state_step|8|-fpic"
             "linux|O2|state_step|8|-target aarch64-unknown-linux-gnu")
    string(REPLACE "|" ";" fields "${case}")
    list(GET fields 0 name)
    list(GET fields 1 level)
    list(GET fields 2 function)
    list(GET fields 3 last)
    list(GET fields 4 options)
    separate_arguments(options UNIX_COMMAND "${options}")
    set(base "${OUTPUT}/${name}")
    run_cc("${name} assembly" -target aarch64-none-elf -S -${level} ${options} "${SOURCE}"
           -o "${base}.s")
    file(READ "${base}.s" assembly)
    string(FIND "${assembly}" "\n${function}:" start)
    string(SUBSTRING "${assembly}" ${start} -1 body)
    string(FIND "${body}" "\n.size ${function}," end)
    string(SUBSTRING "${body}" 0 ${end} body)
    set(patterns "\tcmp w[0-9]+, #${last}\n\tb\\.(hi|ls) "
                 "\tadrp x[0-9]+, \\.Lcross\\.a64\\.[0-9_]+\\.jump\\.table\\.0\n"
                 "\tbr x[0-9]+\n")
    set(compact FALSE)
    if(level MATCHES "^O[sz]$")
        set(compact TRUE)
        list(APPEND patterns "\tadr x[0-9]+, \\.Lcross\\.a64\\.[0-9_]+\\.bb\\.[0-9]+\n"
             "\tldrb w[0-9]+, \\[x[0-9]+, (w[0-9]+, uxtw|x[0-9]+)\\]\n"
             "\tadd x[0-9]+, x[0-9]+, x[0-9]+, lsl #2\n")
        set(entries "jump\\.table\\.0:\n\t\\.byte \\(\\.Lcross\\.a64\\.[0-9_]+\\.bb\\.[0-9]+-\\.Lcross\\.a64\\.[0-9_]+\\.bb\\.[0-9]+\\)/4\n")
    else()
        list(APPEND patterns "\tldrsw x[0-9]+, \\[x[0-9]+, w[0-9]+, uxtw #2\\]\n")
        set(entries "jump\\.table\\.0:\n\t\\.word \\.Lcross\\.a64\\.[0-9_]+\\.bb\\.[0-9]+-\\.Lcross\\.a64\\.[0-9_]+\\.jump\\.table\\.0\n")
    endif()
    foreach(pattern IN LISTS patterns)
        if(NOT body MATCHES "${pattern}")
            message(FATAL_ERROR "${name}: ${function} lacks '${pattern}'\n${body}")
        endif()
    endforeach()
    if(NOT assembly MATCHES "${entries}")
        message(FATAL_ERROR "${name}: the table lacks the expected offsets\n${assembly}")
    endif()
    run_cc("${name} ladder" -target aarch64-none-elf -S -${level} ${options} -fno-jump-tables
           "${SOURCE}" -o "${base}.ladder.s")
    file(READ "${base}.ladder.s" ladder)
    if(ladder MATCHES "jump\\.table")
        message(FATAL_ERROR "${name}: -fno-jump-tables was ignored\n${ladder}")
    endif()
    run_cc("${name} object" -target aarch64-none-elf -c -${level} ${options} "${SOURCE}"
           -o "${base}.o")
    execute_process(COMMAND "${LLVM_READELF}" -r --wide "${base}.o" OUTPUT_VARIABLE relocations)
    string(REPLACE "\n" ";" lines "${relocations}")
    set(rodata FALSE)
    foreach(line IN LISTS lines)
        if(line MATCHES "^Relocation section '([^']+)'")
            string(REGEX MATCH "\\.rodata" rodata "${CMAKE_MATCH_1}")
        elseif(rodata AND line MATCHES " (R_AARCH64_[A-Z0-9_]+) ")
            set(relocation "${CMAKE_MATCH_1}")
            if(compact OR NOT relocation STREQUAL "R_AARCH64_PREL32")
                message(FATAL_ERROR "${name}: the table data has ${relocation}")
            endif()
        endif()
    endforeach()
endforeach()

# Nine two-instruction tests cost ten cycles on average. The dispatch
# has six single-cycle operations plus the load, including its extension.
foreach(latency 4 5)
    set(model "${OUTPUT}/table-${latency}.xm")
    file(WRITE "${model}" "cpu \"priced\" {
        architecture = \"aarch64\";
        inherits = \"generic\";
        instruction \"ldrsw\" { latency = ${latency}; }
    }\n")
    run_cc("table cost" -target aarch64-none-elf -O2 "--model=${model}" -mtune=priced
           -S "${SOURCE}" -o "${OUTPUT}/priced.s")
    file(READ "${OUTPUT}/priced.s" assembly)
    string(REGEX MATCH "\nstate_step:[^;]*[.]size[ \t]+state_step" body "${assembly}")
    if(NOT body OR (latency EQUAL 4 AND NOT body MATCHES "ldrsw [^\n]+uxtw #2") OR
       (latency EQUAL 5 AND body MATCHES "jump[.]table"))
        message(FATAL_ERROR "Unexpected dispatch for load latency ${latency}\n${body}")
    endif()
endforeach()
