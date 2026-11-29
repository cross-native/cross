# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")

function(compile name)
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu
        -mmangling=itanium -S ${ARGN} -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} failed\n${err}")
    endif()
    file(READ "${OUTPUT}/${name}.s" assembly)
    string(REPLACE "\t" " " assembly "${assembly}")
    set(${name} "${assembly}" PARENT_SCOPE)
endfunction()

function(expect_symbol assembly declaration name type)
    string(LENGTH "${name}" name_size)
    string(LENGTH "${type}" type_size)
    set(symbol "_Z${name_size}${name}Pu${type_size}${type}")
    string(FIND "${${assembly}}" "${declaration} \"${symbol}\"" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "${assembly} lacks ${declaration} of '${symbol}'\n${${assembly}}")
    endif()
endfunction()

file(WRITE "${OUTPUT}/types.h" [=[
namespace geometry {
    typedef struct { i32 x; } *Pointer, Array[2], Factory(), Point, Alias;
    typedef union { i32 bits; } Word;
    typedef enum { pale = 1 } Shade;
}
]=])
file(WRITE "${OUTPUT}/define.x" [=[
#include "types.h"
global i32 weigh(in geometry::Alias *p) { return p->x; }
global i32 read(in geometry::Word *p) { return p->bits; }
global i32 tint(in geometry::Shade *p) { return (i32)*p; }
]=])
file(WRITE "${OUTPUT}/use.x" [=[
#include "types.h"
typedef geometry::Point Renamed;
global i32 weigh(in Renamed *p);
global i32 read(in geometry::Word *p);
global i32 tint(in geometry::Shade *p);
global i32 use(in geometry::Point *p, in geometry::Word *w, in geometry::Shade *s) {
    return weigh(p) + read(w) + tint(s);
}
]=])
compile(definition "${OUTPUT}/define.x")
compile(reference "${OUTPUT}/use.x")
foreach(assembly definition reference)
    if(assembly STREQUAL "definition")
        set(prefix .globl)
    else()
        set(prefix call)
    endif()
    expect_symbol(${assembly} ${prefix} weigh "struct geometry::Point")
    expect_symbol(${assembly} ${prefix} read "union geometry::Word")
    expect_symbol(${assembly} ${prefix} tint "enum geometry::Shade")
endforeach()

file(WRITE "${OUTPUT}/debug.x" [=[
#include "types.h"
struct Sample<T> { T value; };
global i32 inspect(in struct Sample<geometry::Point> *p) { return p->value.x; }
]=])
compile(debug -g "${OUTPUT}/debug.x")
expect_symbol(debug .globl inspect "struct Sample<struct geometry::Point>")
if(NOT debug MATCHES "[.]asciz \"Sample<struct <local:")
    message(FATAL_ERROR "the mangling-only typedef name reached DWARF\n${debug}")
endif()

file(WRITE "${OUTPUT}/left.x" [=[
typedef struct { i32 value; } First;
global i32 left(in First *p) { return p->value; }
]=])
file(WRITE "${OUTPUT}/right.x" [=[
typedef struct { i32 value; } Second;
global i32 right(in Second *p) { return p->value; }
]=])
compile(left_first "${OUTPUT}/left.x" "${OUTPUT}/right.x")
compile(right_first "${OUTPUT}/right.x" "${OUTPUT}/left.x")
foreach(name left right)
    expect_symbol(left_first .globl ${name} "struct First")
    expect_symbol(right_first .globl ${name} "struct Second")
endforeach()

file(WRITE "${OUTPUT}/pointer.x" [=[
typedef struct { i32 value; } *PointerOnly;
global i32 pointer_first(in PointerOnly p) { return p->value; }
]=])
compile(pointer_first "${OUTPUT}/pointer.x" "${OUTPUT}/left.x")
compile(pointer_alone "${OUTPUT}/pointer.x")
foreach(assembly pointer_first pointer_alone)
    string(REGEX MATCH "[.]globl \"_Z13pointer_first[^\"\n]+\""
        ${assembly}_symbol "${${assembly}}")
    if(NOT ${assembly}_symbol)
        message(FATAL_ERROR "missing link name in ${assembly}\n${${assembly}}")
    endif()
endforeach()
if(NOT pointer_first_symbol STREQUAL pointer_alone_symbol)
    message(FATAL_ERROR "a later typedef renamed a merged type's first definition")
endif()

# The same anonymous signature can still have different spellings by unit.
set(anonymous [=[
typedef struct { i32 x; } *PointerOnly, ArrayOnly[2], FunctionOnly();
global i32 indirect(in PointerOnly p) { return p->x; }
global i32 unnamed(in struct { i32 x; } *p) { return p->x; }
]=])
foreach(unit one two)
    file(WRITE "${OUTPUT}/${unit}.x" "${anonymous}")
    compile(${unit} "${OUTPUT}/${unit}.x")
endforeach()
foreach(symbol indirect unnamed)
    foreach(unit one two)
        string(REGEX MATCH "[.]globl \"_Z[0-9]+${symbol}[^\"\n]+\"" ${unit}_symbol "${${unit}}")
        if(NOT ${unit}_symbol)
            message(FATAL_ERROR "${symbol}: missing link name in ${unit}\n${${unit}}")
        endif()
    endforeach()
    if(one_symbol STREQUAL two_symbol)
        message(FATAL_ERROR "${symbol}: expected distinct anonymous spellings\n${one_symbol}")
    endif()
endforeach()
