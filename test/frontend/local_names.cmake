# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Link names of local definitions: the `plain` mangling, which the n64
# profile selects, keeps static functions' and objects' source names and
# section names; a repeat in another input of the same command takes `.1`;
# an exact link name that two definitions share is still an error; `cross`
# keeps names derived from the source unit; and a user mangling's `local`
# rule applies to local definitions only.
cmake_minimum_required(VERSION 3.20)

foreach(required CC OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a path")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

file(WRITE "${OUTPUT}/first.x"
    "static i32 count;\n"
    "static const u16 steps[4] = { 1u16, 2u16, 3u16, 5u16 };\n"
    "[[noinline]] static i32 bump(in i32 x) { count += x; return count + (i32)steps[x & 3]; }\n"
    "global i32 first(in i32 x) { return bump(x) + bump(x + 1); }\n")
file(WRITE "${OUTPUT}/second.x"
    "static i32 count = 4;\n"
    "[[noinline]] static i32 bump(in i32 x) { count -= x; return count; }\n"
    "global i32 second(in i32 x) { return bump(x); }\n")
file(WRITE "${OUTPUT}/exact.x"
    "[[link_name(\"same\")]] static i32 one;\n"
    "[[link_name(\"same\")]] static i32 two;\n"
    "global i32 sum() { return one + two; }\n")
file(WRITE "${OUTPUT}/user.xm"
    "mangling \"prefixed\" {\n"
    "    entity = name;\n"
    "    label = name;\n"
    "    generic = concat(entity, \"::<\", arguments(\",\", text, text), \">\");\n"
    "    local = concat(\"L_\", name);\n"
    "}\n")

function(compile name)
    execute_process(COMMAND "${CC}" -S -O2 ${ARGN} -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    set(status "${status}" PARENT_SCOPE)
    set(diagnostics "${out}${err}" PARENT_SCOPE)
    if(EXISTS "${OUTPUT}/${name}.s")
        file(READ "${OUTPUT}/${name}.s" text)
        set(text "${text}" PARENT_SCOPE)
    endif()
endfunction()

function(expect name)
    foreach(pattern IN LISTS ARGN)
        if(NOT text MATCHES "${pattern}")
            message(FATAL_ERROR "${name} lacks '${pattern}'\n${diagnostics}\n${text}")
        endif()
    endforeach()
endfunction()

if(TEST_ARCH STREQUAL "x86_64")
    compile(user -target x86_64-unknown-linux-gnu --model=${OUTPUT}/user.xm -mmangling=prefixed
        "${OUTPUT}/first.x")
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "user mangling failed\n${diagnostics}")
    endif()
    expect(user "\nL_bump:\n" "\nfirst:\n")
    return()
endif()

compile(n64 -mprofile=n64 -ffunction-sections -fdata-sections "${OUTPUT}/first.x")
if(NOT status EQUAL 0)
    message(FATAL_ERROR "n64 failed\n${diagnostics}")
endif()
expect(n64 "\"[.]text[.]bump\"" "\nbump:\n" "\"[.]bss[.]count\"" "\ncount:\n" "\"[.]rodata[.]steps\"")
if(text MATCHES "__cross_static")
    message(FATAL_ERROR "n64 keeps a source-unit name\n${text}")
endif()

compile(both -mprofile=n64 "${OUTPUT}/first.x" "${OUTPUT}/second.x")
if(NOT status EQUAL 0)
    message(FATAL_ERROR "both failed\n${diagnostics}")
endif()
expect(both "\nbump:\n" "\nbump[.]1:\n" "\ncount:\n" "\ncount[.]1:\n" "jal\tbump[.]1\n")

compile(exact -mprofile=n64 "${OUTPUT}/exact.x")
if(status EQUAL 0 OR NOT diagnostics MATCHES "link symbol 'same' is shared")
    message(FATAL_ERROR "exact names that collide were accepted\n${diagnostics}")
endif()

compile(cross -mprofile=vr4300-o32 "${OUTPUT}/first.x")
expect(cross "\n__cross_static_[0-9]+_bump:\n")
