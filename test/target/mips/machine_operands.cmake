# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")
set(source "${CMAKE_CURRENT_LIST_DIR}/machine_operands.x")
function(expect pattern)
    if(NOT text MATCHES "${pattern}")
        message(FATAL_ERROR "${cpu} ${level} lacks /${pattern}/\n${text}")
    endif()
endfunction()

foreach(cpu vr4300 mips32r2)
    set(flags -target mips-unknown-elf -march=${cpu} -mdata-bases=mips-gp)
    if(cpu STREQUAL vr4300)
        list(APPEND flags -DWIDE=1)
    endif()
    foreach(level O0 O2)
        execute_process(COMMAND "${CC}" -S -${level} ${flags} "${source}" -o -
            RESULT_VARIABLE status OUTPUT_VARIABLE text ERROR_VARIABLE err)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "compile failed\n${err}")
        endif()
        execute_process(COMMAND "${CC}" -c -${level} ${flags} "${source}" -o "${OUTPUT}/${cpu}-${level}.o"
            RESULT_VARIABLE status ERROR_VARIABLE err)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "object failed\n${err}")
        endif()
        expect("\tmtc0\t[$]zero,[$]11\n")
        expect("\tmtc0\t[$]zero,[$]9\n")
        expect("\tctc1\t[$]zero,[$]31\n")
        expect("\tcache\t17,")
        expect("\tjal\tnext_word\n")
        expect("\t[^\n]*,[$]gp\n")
        if(cpu STREQUAL vr4300)
            expect("\tdmtc0\t[$]zero,[$]10\n")
        else()
            expect("\tmtc0\t[$]zero,[$]16,1\n")
        endif()
        foreach(name enter enter_raw enter_address)
            expect("\n${name}:\n\t[.]frame[^\n]*\n([^\n]*:\n)*\tj\treceive\n\tnop\n[.]end ${name}\n")
        endforeach()
        expect("\tjal\treceive\n\tnop\n[.]end enter_link\n")
        expect("\tj\t[^\n]*landing\"\n\tnop\n[.]end land\n")
        expect("\tjal\t[^\n]*landing\"\n\tnop\n[.]end land_link\n")
    endforeach()
endforeach()

function(reject name reason source)
    file(WRITE "${OUTPUT}/${name}.x" "${source}\n")
    execute_process(COMMAND "${CC}" -S -mprofile=vr4300-o32 -O2 "${OUTPUT}/${name}.x"
                            -o "${OUTPUT}/${name}.s" RESULT_VARIABLE status ERROR_VARIABLE err)
    set(where "[0-9]+:[0-9]+")
    if(name MATCHES "^write_")
        set(where "2:5")
    elseif(name MATCHES "^output_")
        set(where "2:14")
    endif()
    if(status EQUAL 0 OR NOT err MATCHES "${name}[.]x:${where}: error: [^\n]*${reason}")
        message(FATAL_ERROR "expected ${reason} in ${name}\n${err}")
    endif()
endfunction()
foreach(reg zero sp fp gp)
    reject(write_${reg} "read-only register '${reg}'"
        "global void change() { register u32 cell \"${reg}\";\n    cell = 7u32; }")
    reject(output_${reg} "read-only register '${reg}'"
        "global void change() { register u32 cell \"${reg}\";\n    $::_mfc0(cell, 9); }")
endforeach()
reject(update "read-only register 'sp'" [=[global void increment() {
    register uptr cursor "sp";
    cursor++;
}]=])
reject(initializer "read-only register 'fp'" [=[global void init() { register u32 x "fp" = 1u32; }]=])
reject(copy_out "read-only register 'gp'" [=[void change(out u32 x);
global void caller() { register u32 x "gp"; change(x); }]=])
reject(width "no typed form" [=[global void wide() { $::_mtc0(0u64, 9); }]=])
reject(destination "no typed form" [=[global void expr(in u32 x) { $::_mfc0(x + 1u32, 9); }]=])
reject(managed "musttail" [=[void next(); global void bad() { goto next; }]=])
reject(link "outside its clobber contract" [=[void next();
[[naked, clobber()]] global void bad() { $::_jal(next); }]=])
reject(contract "clobber 't2'.*parameter count" [=[
[[naked, clobber("t2")]] global void sink(in u32 x "a0") {
    register uptr back "ra";
    global label step:
    $::_jr(back);
}
[[naked, clobber("a0")]] global void bad() { goto sink::step; }
]=])
