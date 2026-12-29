# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# At -O2, records cross call and return boundaries through memory once: an
# argument copies from its pointer into its registers and stack slots, a
# returned record from its pointer into the caller's memory, a returned
# literal is built there, a call delivers its record into a local, a
# returned record that may overlap its destination copies once in the
# direction the overlap needs, a literal whose entries read its
# destination initializes it after reading them, and a returned local is
# built in the caller's memory.

cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile label)
    execute_process(COMMAND "${CC}" -S -O2 ${ARGN} "${SOURCE}" -o "${OUTPUT}/${label}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed to compile\n${stdout}\n${stderr}")
    endif()
    file(READ "${OUTPUT}/${label}.s" text)
    string(REPLACE ";" "," text "${text}")
    set(assembly "${text}" PARENT_SCOPE)
    set(label "${label}" PARENT_SCOPE)
endfunction()

# Sets `body` to the text of function `name`.
function(function_body name)
    string(FIND "${assembly}" "\n${name}:\n" start)
    string(FIND "${assembly}" "\n.size ${name}," end)
    if(start EQUAL -1 OR end EQUAL -1)
        message(FATAL_ERROR "${label}: no function ${name}\n${assembly}")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} text)
    set(body "${text}" PARENT_SCOPE)
endfunction()

# Function `name` has `count` instructions that match `pattern`.
function(expect_count name pattern count)
    function_body(${name})
    string(REGEX MATCHALL "\n\t${pattern}" found "${body}")
    list(LENGTH found actual)
    if(NOT actual EQUAL count)
        message(FATAL_ERROR
            "${label}: ${name} has ${actual} instructions matching '${pattern}', not ${count}\n${body}")
    endif()
endfunction()

function(check_result_transfer jump call)
    foreach(level O2 Os)
        compile(sibling-${level} -${level} -fcheck-machine-writes ${ARGN})
        expect_count(relay "${jump}[\t ]+make" 1)
        expect_count(live_frame "${call}[\t ]+inspect_seed" 1)
        expect_count(changed "${call}[\t ]+make" 1)
    endforeach()
    compile(disabled -fno-optimize-sibling-calls ${ARGN})
    expect_count(relay "${call}[\t ]+make" 1)
endfunction()

if(TEST_ARCH STREQUAL "mips")
    check_result_transfer(j jal -mprofile=vr4300-o32)
    check_result_transfer(j jal -mprofile=mips64-n64)
    foreach(profile vr4300-o32 n64)
        compile(${profile} -mprofile=${profile})
        foreach(name pass_pointer return_pointer return_literal into_local returned_huge named
                     literal_reads)
            expect_count(${name} "(lbu|sb)[\t ]" 0)
        endforeach()
        # Twelve words to the stack and four to a0-a3, besides $ra.
        expect_count(pass_pointer "lw[\t ]" 17)
        expect_count(pass_pointer "sw[\t ]" 13)
        # Sixteen words copy directly between the argument and result objects.
        expect_count(return_pointer "lw[\t ]" 16)
        expect_count(return_pointer "sw[\t ]" 16)
        expect_count(return_literal "lw[\t ]" 0)
        expect_count(into_local "(lw|ld)[\t ]" 3)
        expect_count(into_local "(sw|sd)[\t ]" 1)
        expect_count(returned_huge "sltu[\t ]" 1)
        expect_count(returned_huge "lw[\t ]" 8)
        expect_count(returned_huge "sw[\t ]" 8)
        expect_count(named "lw[\t ]" 0)
        expect_count(literal_reads "lw[\t ]" 1)
        expect_count(literal_reads "addiu[\t ]+[$]sp" 0)
    endforeach()

    # Under the x64 Cross ABI the record's eight doublewords travel in a0-a7,
    # each from its pointer in two parts.
    compile(x64 -mprofile=mips64-n64)
    expect_count(pass_pointer "(lw|sw|ld|sd)[\t ]" 0)
    expect_count(pass_pointer "(ldl|ldr)[\t ]" 16)

    # Release 6 supports ordinary unaligned integer loads.
    compile(mips64r6 -target mips64-unknown-elf -mabi=n64 -march=mips64r6)
    expect_count(pass_pointer "ld[\t ]" 8)
    expect_count(pass_pointer "(lw|sw|sd|dsll32|dsrl32)[\t ]" 0)
    return()
endif()

foreach(abi x sysv_abi ms_abi)
    check_result_transfer("jmpq?" "callq?" -target x86_64-unknown-linux-gnu -mabi=${abi})
endforeach()

compile(x86_64 -target x86_64-unknown-linux-gnu)
expect_count(pass_pointer "movdqu[\t ]" 8)
expect_count(pass_pointer "movdqu[\t ][^\n]*[(]%rsp[)], " 0)
expect_count(return_pointer "movdqu[\t ]" 8)
expect_count(into_local "movdqu[\t ]" 0)
expect_count(returned_huge "cmpq[\t ]" 1)
expect_count(returned_huge "movdqu[\t ]" 64)
expect_count(literal_reads "[a-z]+[\t ][^\n]*%rsp" 0)
expect_count(named "movdqu[\t ]" 4)

foreach(abi x sysv_abi)
    compile(x86_64-${abi} -target x86_64-unknown-linux-gnu -mabi=${abi})
    expect_count(pass_words "movq[	 ][^
]*[0-8][(]%r[a-z0-9]+[)]" 2)
    expect_count(pass_words "(mov[a-z]+)[	 ][^
]*[(]%rsp[)]" 0)
endforeach()

# A later argument mutates the record. Its earlier load is held in a GPR
# across that call, and the promoted narrow record loads directly into a GPR.
set(SOURCE "${CMAKE_CURRENT_LIST_DIR}/record_boundaries.x")
foreach(abi x sysv_abi ms_abi)
    compile(x86_64-snapshot-${abi} -target x86_64-unknown-linux-gnu
            -mabi=${abi} -fno-private-abi)
    string(REGEX MATCH "\n(__cross_static_[0-9]+_snapshot8):\n" unused "${assembly}")
    expect_count(${CMAKE_MATCH_1} "mov[a-z]+[\t ][^\n]*[(]%rsp[)]" 0)
endforeach()
set(SOURCE "${CMAKE_CURRENT_LIST_DIR}/record_transport.x")
compile(x86_64-promoted -target x86_64-unknown-linux-gnu -mabi=sysv_abi
        "--model=${CMAKE_CURRENT_LIST_DIR}/../../model/record_transport.y")
expect_count(pass_promoted "movsbq[\t ]" 1)
expect_count(pass_promoted "mov[a-z]+[\t ][^\n]*[(]%rsp[)]" 0)
