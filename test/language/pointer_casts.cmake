# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# An explicit cast converts between any object pointer types and may discard
# qualifiers; implicit conversions stay strict, and function and object
# pointers stay distinct. Runtime code, static initializers, and
# translation-time evaluation agree.
cmake_minimum_required(VERSION 3.20)

foreach(required CC OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile name source)
    file(WRITE "${OUTPUT}/${name}.x" "${source}\n")
    if(NOT ARGN)
        set(ARGN -target x86_64-unknown-linux-gnu)
    endif()
    execute_process(COMMAND "${CC}" -S -O2 ${ARGN} "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    set(status "${status}" PARENT_SCOPE)
    set(diagnostics "${out}${err}" PARENT_SCOPE)
endfunction()

function(reject name expected source)
    compile(${name} "${source}" ${ARGN})
    set(diagnostics "${diagnostics}" PARENT_SCOPE)
    string(FIND "${diagnostics}" "error: ${expected}" position)
    if(status EQUAL 0 OR position EQUAL -1 OR
       NOT diagnostics MATCHES "${name}\\.x:[0-9]+:[0-9]+: error:")
        message(FATAL_ERROR "${name}: missing '${expected}'\n${diagnostics}")
    endif()
endfunction()

function(accept name source)
    compile(${name} "${source}" ${ARGN})
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: unexpected rejection\n${diagnostics}")
    endif()
endfunction()

# C idioms: freeing through a const pointer, a type-erased realloc helper,
# and an unaligned word view, plus volatile and nested qualifiers.
set(casts [=[
typedef u32 U32;
[[abi("sysv_abi")]] void free(void *p);
global void release(const u8 *p) { free((void *)p); }
global void **erase(u8 **pp) { return (void **)pp; }
global U32 *words(u8 *p) { return (U32 *)p; }
global u8 *writable(const u8 *p) { return (u8 *)p; }
global u32 *plain(volatile u32 *p) { return (u32 *)p; }
global const u8 **deeper(u8 **pp) { return (const u8 **)pp; }
global u32 [[atomic]] *atomic_view(u32 *p) { return (u32 [[atomic]] *)p; }
static const u32 table[2] = {1u32, 2u32};
static u8 raw[8];
global u32 *table_view = (u32 *)&table[1];
global u32 *raw_words = (u32 *)raw;
global void **raw_erased = (void **)&raw_words;
static u32 read_through() {
    u32 cells[2] = {5u32, 6u32};
    const u32 *view = &cells[1];
    return *(u32 *)view;
}
global u32 evaluated = read_through();
$::static_assert(read_through() == 6u32, "a read through a cast-away const pointer");
]=])
if(TEST_ARCH STREQUAL "mips")
    string(REPLACE "[[abi(\"sysv_abi\")]] " "" mips_casts "${casts}")
    accept(casts_mips "${mips_casts}" -target mips-unknown-elf)
    return()
endif()

accept(casts_x86_64 "${casts}")
file(READ "${OUTPUT}/casts_x86_64.s" assembly)
if(NOT assembly MATCHES "table_view:\n\t\\.quad [A-Za-z0-9_]*table\\+4\n" OR
   NOT assembly MATCHES "evaluated:\n\t\\.long 6\n")
    message(FATAL_ERROR "cast static initializers are wrong\n${assembly}")
endif()

set(implicit "implicit pointer conversion discards qualifiers or uses incompatible pointee types")
reject(implicit_const "${implicit}" "global u8 *f(const u8 *p) { return p; }")
reject(implicit_unrelated "${implicit}" "global u32 *f(u8 *p) { return p; }")
reject(implicit_nested "${implicit}" "global const u8 **f(u8 **pp) { return pp; }")
set(mixed "explicit cast cannot convert between a function pointer and an object pointer")
reject(function_to_object "${mixed}"
    "typedef u32 (*fn)(in u32 x);\nglobal void *f(in fn value) { return (void *)value; }")
reject(object_to_function "${mixed}"
    "typedef u32 (*fn)(in u32 x);\nglobal fn f(in u32 *value) { return (fn)value; }")
reject(static_function_to_object "${mixed}"
    "static u32 target(in u32 x) { return x; }\nglobal void *saved = (void *)&target;")
if(NOT diagnostics MATCHES "static_function_to_object\\.x:2:22: error:")
    message(FATAL_ERROR "expected a diagnostic at the cast: ${diagnostics}")
endif()
reject(static_nested_cast "${mixed}"
    "typedef void (*fn)();\nstatic u32 object;\nglobal fn callbacks[1] = { (fn)&object };")
if(NOT diagnostics MATCHES "static_nested_cast\\.x:3:28: error:")
    message(FATAL_ERROR "expected a diagnostic at the nested cast: ${diagnostics}")
endif()
set(write_const "translation-time evaluation cannot modify a const object")
reject(evaluated_const "${write_const}" [=[static u32 change() {
    const u32 cell = 1;
    *(u32 *)&cell = 2;
    return cell;
}
global u32 evaluated = $::eval(change());]=])
if(NOT diagnostics MATCHES "evaluated_const\\.x:3:5: error:")
    message(FATAL_ERROR "expected a diagnostic at the const store: ${diagnostics}")
endif()
reject(evaluated_const_member "${write_const}" [=[struct pair { const u32 x; u32 y; };
static u32 change() {
    struct pair p = { 1, 2 };
    *(u32 *)&p.x = 3;
    return p.x;
}
global u32 evaluated = $::eval(change());]=])
if(NOT diagnostics MATCHES "evaluated_const_member\\.x:4:5: error:")
    message(FATAL_ERROR "expected a diagnostic at the const member store: ${diagnostics}")
endif()
