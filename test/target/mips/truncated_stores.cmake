# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(compile label)
    execute_process(COMMAND "${CC}" -S -O2 ${ARGN} "${SOURCE}" -o "${OUTPUT}-${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}-${label}.s" assembly)
    set(assembly "${assembly}" PARENT_SCOPE)
endfunction()

function(expect function pattern present)
    string(FIND "${assembly}" "\n${function}:\n" start)
    string(FIND "${assembly}" "\n.end ${function}\n" end)
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "Missing function ${function}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} body)
    if((present AND NOT body MATCHES "${pattern}") OR
       (NOT present AND body MATCHES "${pattern}"))
        message(FATAL_ERROR "${function} did not match expectation for '${pattern}'\n${body}")
    endif()
endfunction()

foreach(profile vr4300-o32 n64)
    compile(${profile} -mprofile=${profile} -ffp-exception-behavior=strict)
    expect(write_word "\ttrunc[.]w[.]s\t" TRUE)
    expect(write_word "\tswc1\t" TRUE)
    expect(write_word "\t(mfc1|sw)\t" FALSE)
    expect(write_copies "\ttrunc[.]w[.]d\t" TRUE)
    expect(write_copies "\tswc1\t" TRUE)
    expect(write_copies "\t(mfc1|sw)\t" FALSE)
    expect(write_and_add "\tmfc1\t" TRUE)
endforeach()

compile(no-combine -mprofile=vr4300-o32 -fno-machine-combine)
expect(write_word "\tmfc1\t" TRUE)
expect(write_word "\tswc1\t" FALSE)
