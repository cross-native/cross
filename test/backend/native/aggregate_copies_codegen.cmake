# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# At -O2, record copies and initializers move register-wide units without a
# temporary: a copy between pointers loads its words and stores them, a
# larger one does so in address order, in a loop on MIPS, without comparing
# the addresses, a literal assigned to an object initializes it in place, a
# derived literal reads its base and stores the destination, a literal whose
# base is its destination stores only what it changes, and an initializer
# whose entries cover the object stores only them. A volatile record keeps
# its aligned accesses, and -fno-tree-sra keeps the copy through a home, in
# words.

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

if(TEST_ARCH STREQUAL "mips")
    foreach(profile vr4300-o32 n64)
        compile(${profile} -mprofile=${profile})
        foreach(name copy_row with_dash update_harm literal_row literal_distinct literal_forward literal_backward)
            expect_count(${name} "(lbu|sb|addiu[\t ]+[$]sp)[\t ]" 0)
        endforeach()
        expect_count(copy_row "lw[\t ]" 8)
        expect_count(copy_row "sw[\t ]" 8)
        expect_count(copy_big "(beq|bne|beqz|bnez|bgez|bltz|blez|bgtz)[\t ]" 1)
        expect_count(copy_big "sltu[\t ]" 0)
        expect_count(copy_big "lw[\t ]" 4)
        expect_count(copy_big "sw[\t ]" 4)
        expect_count(with_dash "lw[\t ]" 7)
        expect_count(with_dash "sw[\t ]" 8)
        expect_count(literal_row "(lw|bne|beq)[\t ]" 0)
        expect_count(literal_row "sw[\t ]" 8)
        expect_count(update_harm "lw[\t ]" 0)
        expect_count(update_harm "sw[\t ]" 1)
        expect_count(pair_entries "(sb|sw[\t ]+[$]zero)[\t ,]" 0)
        expect_count(store_device "sb[\t ]" 0)
        expect_count(store_device "sw[\t ][^\n]*[(][$]t0[)]" 2)
        expect_count(store_port16 "sh[\t ][^\n]*[(][$]t0[)]" 3)
        expect_count(store_port64 "sd[\t ][^\n]*[(][$]t0[)]" 2)
        expect_count(read_port64 "ld[\t ][^\n]*[(][$]t0[)]" 2)
        expect_count(store_packed_port "sb[\t ][^\n]*[(][$]t0[)]" 5)
        function_body(store_device)
        if(NOT body MATCHES "sw[\t ]+[^\n]*,0[(][$]t0[)][^~]*sw[\t ]+[^\n]*,4[(][$]t0[)]")
            message(FATAL_ERROR "volatile words are written out of order\n${body}")
        endif()
        function_body(literal_overlap)
        if(NOT body MATCHES "(addiu|daddiu)[\t ]+[$]sp,[$]sp,-")
            message(FATAL_ERROR "possibly overlapping literal lost its temporary\n${body}")
        endif()
        compile(${profile}-no-tree-sra -mprofile=${profile} -fno-tree-sra)
        expect_count(copy_row "addiu[\t ]+[$]sp,[$]sp,-" 1)
        expect_count(copy_row "lbu[\t ]" 0)
    endforeach()
    return()
endif()

if(TEST_ARCH STREQUAL "x86_64")
    compile(x86_64 -target x86_64-unknown-linux-gnu)
    foreach(name copy_row literal_row with_dash update_harm literal_distinct literal_forward literal_backward)
        expect_count(${name} "[a-z]+[\t ][^\n]*%rsp" 0)
    endforeach()
    expect_count(copy_row "movdqu[\t ]" 4)
    expect_count(copy_big "(cmp[a-z]*|j[a-z]+)[\t ]" 0)
    expect_count(copy_big "movdqu[\t ]" 32)
    expect_count(literal_row "(movb|jb|jne)[\t ]" 0)
    expect_count(literal_row "movdqu[\t ]" 2)
    expect_count(update_harm "mov[lq][\t ][^\n]*[(]" 1)
    expect_count(pair_entries "movb[\t ]" 0)
endif()
if(TEST_ARCH STREQUAL "aarch64")
    compile(aarch64-literals -target aarch64-none-elf)
    foreach(name literal_distinct literal_forward literal_backward)
        expect_count(${name} "(sub sp|[a-z]+ [^
]*[[]sp)" 0)
    endforeach()
endif()

# A cleared unit supplies the first field read. The intervening write may
# alias the field, so its second read must still go to memory.
set(SOURCE "${CMAKE_CURRENT_LIST_DIR}/aggregate_copies.x")
if(TEST_ARCH STREQUAL "aarch64")
    compile(aarch64-fields -target aarch64-none-elf)
    expect_count(cleared_field "ldr[a-z]* " 1)
    expect_count(copied_field "(ldr|str|ldp|stp)[a-z]* " 0)
endif()
if(TEST_ARCH STREQUAL "x86_64")
    compile(x86-fields -target x86_64-unknown-linux-gnu)
    expect_count(cleared_field "[a-z]+[\t ]+[0-9]*[(][^)]*[)]," 1)
    expect_count(copied_field "[a-z]+[\t ][^\n]*[(]" 0)
endif()

if(TEST_ARCH STREQUAL "aarch64")
    compile(aarch64-no-allocation -target aarch64-none-elf -O1 -fno-register-allocation)
    expect_count(cleared_field "(ldr|str|ldp|stp)[ ]+q[0-9]" 0)
endif()
if(TEST_ARCH STREQUAL "x86_64")
    compile(x86-no-allocation -target x86_64-unknown-linux-gnu -O1 -fno-register-allocation)
    expect_count(cleared_field "movdqu[\t ]+%xmm" 2)
    expect_count(cleared_field "[a-z]+[\t ][^\n]*%xmm[^\n]*%rsp" 0)
endif()

if(TEST_ARCH STREQUAL "aarch64")
    # A record swapped whole in a loop keeps its wide portion in a register.
    set(SOURCE "${CMAKE_CURRENT_LIST_DIR}/record_phi_copies.x")
    compile(aarch64-whole-copies -target aarch64-none-elf)
    expect_count("\"rotate::<struct Bytes<19uptr>>\"" "(ldr|ldur|str|stur) q[0-9]+, \\[sp" 0)
endif()
