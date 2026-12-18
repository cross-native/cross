# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# -g on MIPS, end to end: a program runs under QEMU's gdb stub (`-gdb stdio
# -S`, the pipe form of `-s -S`), gdb-multiarch stops at a file:line
# breakpoint, and the backtrace names the callers, an inlined one among them,
# by their namespaces at their lines; at -O0 a record built in its caller's
# memory reads through the hidden result pointer. At -Og and -O2 the variables of the
# callers are where their values are: in registers, in the frame homes of
# the values a call splits, and nowhere once a value is dead or before it is
# computed.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE VALUES START LINKER TRIPLE ABI QEMU_NAME QEMU_CPU
                 MC_CPU EMULATION OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must be set")
    endif()
endforeach()
find_program(GDB NAMES gdb-multiarch)
find_program(QEMU NAMES ${QEMU_NAME})
find_program(LLVM_MC NAMES llvm-mc)
include("${CMAKE_CURRENT_LIST_DIR}/../../support/mips_linker.cmake")
if(NOT GDB OR NOT QEMU OR NOT LLVM_MC OR NOT LLD)
    message(STATUS
        "skipping the gdb test: gdb-multiarch, ${QEMU_NAME}, llvm-mc, and ld.lld are required")
    return()
endif()

file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}")

function(run label)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE status
        OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr TIMEOUT 120)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed (${status})\n${stdout}\n${stderr}")
    endif()
    set(stdout "${stdout}" PARENT_SCOPE)
endfunction()

function(expect label text)
    foreach(pattern IN LISTS ARGN)
        if(NOT text MATCHES "${pattern}")
            message(FATAL_ERROR "${label} lacks '${pattern}'\n${text}")
        endif()
    endforeach()
endfunction()

run("startup" "${LLVM_MC}" --filetype=obj --triple=${TRIPLE} --mcpu=${MC_CPU}
    --mattr=+noabicalls "${START}" -o "${OUTPUT}/start.o")
foreach(level -O0 -O2)
    set(image "${OUTPUT}/program${level}.elf")
    run("cc ${level}" "${CC}" -c -g ${level} -target ${TRIPLE} -mabi=${ABI}
        "${SOURCE}" -o "${OUTPUT}/program${level}.o")
    run("link ${level}" "${LLD}" -m ${EMULATION} -T "${LINKER}"
        "${OUTPUT}/start.o" "${OUTPUT}/program${level}.o" -o "${image}")
    set(commands -ex "set confirm off" -ex "set pagination off"
        -ex "file '${image}'"
        -ex "target remote | exec '${QEMU}' -M malta -cpu ${QEMU_CPU} -m 64M -bios none -kernel '${image}' -display none -serial none -monitor none -no-reboot -S -gdb stdio"
        -ex "break debug_info_gdb.x:5" -ex "continue" -ex "bt")
    if(level STREQUAL "-O0")
        list(APPEND commands -ex "print x")
    endif()
    list(APPEND commands -ex "continue" -ex "continue" -ex "bt")
    if(level STREQUAL "-O0")
        list(APPEND commands -ex "break debug_info_gdb.x:29" -ex "continue" -ex "print r.v[1]")
    endif()
    execute_process(COMMAND "${GDB}" -batch -nx ${commands} -ex "kill"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr
        TIMEOUT 60)
    set(session "${stdout}\n${stderr}")
    # At -O2 the line's first instruction fills a delay slot, so gdb moves
    # the breakpoint to the branch, and doubled is inlined into entry.
    expect("gdb ${level}" "${session}"
        "Breakpoint 1, add_one [(]x="
        "\n#1 +0x[0-9a-f]+ in calc::twice [(][^\n]*[)] at [^\n]*debug_info_gdb[.]x:10\n#2 +0x[0-9a-f]+ in entry [(][^\n]*[)] at [^\n]*debug_info_gdb[.]x:19\n"
        "\n#1 +0x[0-9a-f]+ in calc::doubled [(][^\n]*[)] at [^\n]*debug_info_gdb[.]x:15\n#2 +(0x[0-9a-f]+ in )?entry [(][^\n]*[)] at [^\n]*debug_info_gdb[.]x:20\n")
    if(level STREQUAL "-O0")
        expect("gdb ${level}" "${session}"
            "Breakpoint 1, add_one [(]x=5[)] at [^\n]*debug_info_gdb[.]x:5\n"
            "\n[$]1 = 5\n"
            "Breakpoint 2, made [(]x=13[)] at [^\n]*debug_info_gdb[.]x:29\n"
            "\n[$]2 = 39\n")
    else()
        expect("gdb ${level}" "${session}" "\n#2 +entry [(]")
    endif()
endforeach()

# Stopped in `bump`, the callers' variables read: the loop's counter and sum
# in sum_to, twelve values live across the call in crowd, and in entry the
# values that are dead or not yet computed.
find_program(LLVM_DWARFDUMP NAMES llvm-dwarfdump)
foreach(level -Og -O2)
    set(image "${OUTPUT}/values${level}.elf")
    run("cc values ${level}" "${CC}" -c -g ${level} -target ${TRIPLE} -mabi=${ABI}
        "${VALUES}" -o "${OUTPUT}/values${level}.o")
    run("link values ${level}" "${LLD}" -m ${EMULATION} -T "${LINKER}"
        "${OUTPUT}/start.o" "${OUTPUT}/values${level}.o" -o "${image}")
    execute_process(COMMAND "${GDB}" -batch -nx -ex "set confirm off"
        -ex "set pagination off" -ex "file '${image}'"
        -ex "target remote | exec '${QEMU}' -M malta -cpu ${QEMU_CPU} -m 64M -bios none -kernel '${image}' -display none -serial none -monitor none -no-reboot -S -gdb stdio"
        -ex "break debug_info_gdb_values.x:5 if v == 20" -ex "continue"
        -ex "up" -ex "print i" -ex "print total" -ex "print count" -ex "delete"
        -ex "break debug_info_gdb_values.x:5 if v == 1304" -ex "continue"
        -ex "up" -ex "info locals" -ex "up" -ex "info locals" -ex "kill"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr
        TIMEOUT 60)
    set(session "${stdout}\n${stderr}")
    expect("gdb values ${level}" "${session}"
        "Breakpoint 1, bump [(]v=20[)]"
        "\n[$]1 = 2\n[$]2 = 16\n[$]3 = 8\n"
        "Breakpoint 2, bump [(]v=1304[)]"
        "\nt = <optimized out>\n"
        "\nfirst = <optimized out>\n" "\nsecond = 304\n" "\nthird = <optimized out>\n")
    # -Og keeps every value of crowd until the call; -O2 may compute some
    # later, but never shows another value.
    set(values a=912 b=1520 c=2128 d=3344 e=3952 f=5168 g=5776 h=6992 j=8816
        k=9424 m=11248 n=12464)
    foreach(pair IN LISTS values)
        string(REPLACE "=" ";" pair "${pair}")
        list(GET pair 0 name)
        list(GET pair 1 value)
        if(level STREQUAL "-Og")
            expect("gdb values ${level}" "${session}" "\n${name} = ${value}\n")
        else()
            expect("gdb values ${level}" "${session}"
                "\n${name} = (${value}|<optimized out>)\n")
        endif()
    endforeach()
    if(LLVM_DWARFDUMP)
        run("verify values ${level}" "${LLVM_DWARFDUMP}" --verify "${OUTPUT}/values${level}.o")
        expect("verify values ${level}" "${stdout}" "No errors[.]")
    endif()
endforeach()
# At -Og crowd's variables are in registers and, while the call runs, in
# frame homes.
if(LLVM_DWARFDUMP)
    run("values locations" "${LLVM_DWARFDUMP}" --debug-info "${OUTPUT}/values-Og.o")
    string(REGEX MATCH "DW_AT_name\t[(]\"crowd\"[)].*DW_AT_name\t[(]\"entry\"[)]" crowd "${stdout}")
    expect("values locations" "${crowd}" "DW_OP_reg[0-9]+ " "DW_OP_fbreg [+-]?[0-9]+")
endif()
