# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A symbol address is formed in the register its value takes, not staged
# through RAX, and with RAX and RCX as colors the physics loop keeps every
# value in a register.
cmake_minimum_required(VERSION 3.20)

foreach(required CC SOURCE OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
execute_process(
    COMMAND "${CC}" -S -O2 -fno-eval-calls -target x86_64-unknown-linux-gnu
            "${SOURCE}" -o "${OUTPUT}.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "scratch-color compilation failed\n${stdout}\n${stderr}")
endif()
file(READ "${OUTPUT}.s" assembly)
string(FIND "${assembly}" "\nphysics:\n" start)
string(SUBSTRING "${assembly}" ${start} -1 physics)
string(FIND "${physics}" "\n.size physics," end)
string(SUBSTRING "${physics}" 0 ${end} physics)
string(REGEX MATCHALL "leaq[\t ]+[A-Za-z0-9_]+[(]%rip[)], %r" addresses "${physics}")
list(LENGTH addresses address_count)
if(NOT address_count EQUAL 4 OR
   physics MATCHES "leaq[\t ]+[A-Za-z0-9_]+[(]%rip[)], %rax[\r\n]+[\t ]+movq[\t ]+%rax, ")
    message(FATAL_ERROR "physics stages its array addresses through RAX\n${physics}")
endif()
if(physics MATCHES "[(]%rsp[)]")
    message(FATAL_ERROR "physics keeps values in frame homes\n${physics}")
endif()

string(FIND "${assembly}" "\ncrowded:\n" start)
string(FIND "${assembly}" "\n.size crowded," end)
if(start LESS 0 OR end LESS start)
    message(FATAL_ERROR "missing crowded body")
endif()
math(EXPR length "${end} - ${start}")
string(SUBSTRING "${assembly}" ${start} ${length} crowded)
string(REGEX MATCHALL "mov[bwlq][\t ]+%[a-z0-9]+, [-0-9]*[(]%rsp[)]\n[\t ]+mov[bwlq][\t ]+[-0-9]*[(]%rsp[)], %[a-z0-9]+" pairs "${crowded}")
foreach(pair IN LISTS pairs)
    if(pair MATCHES ", ([-0-9]*)[(]%rsp[)]\n[\t ]+mov[bwlq][\t ]+([-0-9]*)[(]%rsp[)]" AND
       CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_2)
        message(FATAL_ERROR "crowded round-trips an adjacent scalar through its home\n${pair}")
    endif()
endforeach()

# Include PHI edge copies and folded memory operands in the count. These
# pressure loops have live values that can occupy RCX between fixed CL uses.
# Noninterfering PHI partners share a spill home on the crowded edges.
foreach(name crowded rotate_phis)
    string(FIND "${assembly}" "\n${name}:\n" start)
    string(FIND "${assembly}" "\n.size ${name}," end)
    if(start LESS 0 OR end LESS start)
        message(FATAL_ERROR "missing ${name} body")
    endif()
    math(EXPR length "${end} - ${start}")
    string(SUBSTRING "${assembly}" ${start} ${length} body)
    string(REGEX MATCHALL "[(]%rsp[)]" homes "${body}")
    list(LENGTH homes accesses)
    if((name STREQUAL "crowded" AND accesses GREATER 141) OR
       (name STREQUAL "rotate_phis" AND accesses GREATER 59))
        message(FATAL_ERROR "${name} still uses ${accesses} frame operands")
    endif()
endforeach()
