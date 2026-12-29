# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A returned record variable built in the caller's memory has a location
# through the hidden result pointer: at -O0 and -O2 through the pointer's
# home on x86-64 and MIPS, and at -O2 through the register that holds it on
# the other targets, where -O0 keeps the variable in the frame. -g changes no
# instruction, and, when the host has gdb, a native -O0 program reads the
# variable at its return.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE RUNNER HOST_CXX OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
find_program(LLVM_DWARFDUMP NAMES llvm-dwarfdump REQUIRED)
file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}")

function(run label)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE status
        OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr TIMEOUT 60)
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

# The instruction lines of an assembly file, before its debugging sections.
function(code_lines output path)
    file(READ "${path}" text)
    string(FIND "${text}" "\n.section .debug_" cut)
    if(NOT cut EQUAL -1)
        string(SUBSTRING "${text}" 0 ${cut} text)
    endif()
    string(REGEX MATCHALL "\n\t[^\n]*" lines "${text}")
    set(${output} "${lines}" PARENT_SCOPE)
endfunction()

set(location "DW_TAG_variable\n[^\n]*DW_AT_name\t[(]\"r\"[)]\n[^\n]*DW_AT_decl_file[^\n]*\n[^\n]*DW_AT_decl_line\t[(]11[)]\n[^\n]*DW_AT_type[^\n]*\n[^\n]*DW_AT_location\t[(]")
if(TEST_ARCH MATCHES "^(x86_64|mips)$")
    set(place-O0 "DW_OP_[a-z0-9]+ [^,\n]+, DW_OP_deref[)]")
    set(place-O2 "${place-O0}")
else()
    set(place-O0 "DW_OP_fbreg -?[0-9]+[)]")
    set(place-O2 "0x[0-9a-f]+: *\n *[[]0x[0-9a-f]+, 0x[0-9a-f]+[)]: DW_OP_breg[0-9]+ [^,\n]*[+]0[)]")
endif()
set(configs_x86_64 "x86_64\;-target\;x86_64-unknown-linux-gnu")
set(configs_mips "o32\;-mprofile=vr4300-o32" "n64\;-target\;mips64-unknown-elf\;-mabi=n64")
set(configs_aarch64 "aarch64\;-target\;aarch64-unknown-linux-gnu")
set(configs_arm "a32\;-target\;armv7-unknown-linux-gnueabihf" "t16\;-target\;thumbv6m-none-eabi")
set(configs_powerpc "powerpc\;-target\;powerpc-unknown-linux-gnu")
foreach(config IN LISTS configs_${TEST_ARCH})
    list(POP_FRONT config name)
    foreach(level -O0 -O2)
        set(base "${OUTPUT}/${name}${level}")
        run("cc ${name} ${level}" "${CC}" -c -g ${level} ${config} "${SOURCE}" -o "${base}.o")
        run("info ${name} ${level}" "${LLVM_DWARFDUMP}" --debug-info "${base}.o")
        expect("${name} ${level}" "${stdout}" "${location}${place${level}}")
        run("cc -S ${name} ${level}" "${CC}" -S ${level} ${config} "${SOURCE}" -o "${base}.s")
        run("cc -S -g ${name} ${level}" "${CC}" -S -g ${level} ${config} "${SOURCE}" -o "${base}-g.s")
        code_lines(plain "${base}.s")
        code_lines(described "${base}-g.s")
        if(NOT plain STREQUAL described)
            message(FATAL_ERROR "-g changed the ${name} ${level} code")
        endif()
    endforeach()
endforeach()

if(NOT TEST_ARCH STREQUAL "x86_64")
    return()
endif()

find_program(GDB NAMES gdb)
if(NOT GDB OR NOT HOST_TARGET STREQUAL "x86_64-unknown-linux-gnu")
    message(STATUS "skipping the native gdb session: gdb on an x86-64 Linux host is required")
    return()
endif()
run("cc native" "${CC}" -c -g -O0 -mabi=sysv_abi -target x86_64-unknown-linux-gnu
    "${SOURCE}" -o "${OUTPUT}/native.o")
run("link native" "${HOST_CXX}" -g "-DCROSS_ENTRY=result_entry" "${RUNNER}"
    "${OUTPUT}/native.o" -o "${OUTPUT}/native")
execute_process(COMMAND "${GDB}" -batch -nx -ex "break debug_info_result.x:14" -ex "run"
        -ex "print r.v[0]" -ex "print r.v[5]" -ex "kill" "${OUTPUT}/native"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr TIMEOUT 60)
expect("gdb" "${stdout}\n${stderr}"
    "Breakpoint 1, made [(]x=41[)] at [^\n]*debug_info_result[.]x:14\n"
    "\n[$]1 = 41\n[$]2 = 42\n")
