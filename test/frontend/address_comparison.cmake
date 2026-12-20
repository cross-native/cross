# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Translation-time evaluation compares addresses without emitted ones:
# positions in one object by offset, distinct objects and functions unequal,
# null unequal to every object or function, and an error where the layout or
# linking decides: an order or difference across objects, a one-past pointer
# against another object, two string literals, two labels, a weak entity.
cmake_minimum_required(VERSION 3.20)

foreach(required CC OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} must name a value")
    endif()
endforeach()
file(MAKE_DIRECTORY "${OUTPUT}")

set(declarations [=[
struct pair { i32 arr[2]; i32 b; };
struct named { const u8 *name; i32 id; };
static const i32 t[2] = { 1, 2 };
static const i32 u[2] = { 3, 4 };
static const i32 *const p = &t[0];
static const struct pair s = { { 1, 2 }, 3 };
static const struct pair *const ps = &s;
static i32 g(in i32 x) { return x; }
static i32 h(in i32 x) { return -x; }
static i32 (*const fp)(in i32 x) = g;
static const u8 *const s1 = "abc";
static const u8 *const s2 = "abc";
static const struct named hero = { "hero", 1 };
static const struct named heavy = { hero, .id = 2 };
[[weak]] global const i32 w = 1;
[[noinline]] global void scan() { digit: ; other: ; }
]=])

function(compile name source)
    file(WRITE "${OUTPUT}/${name}.x" "${declarations}${source}\nglobal i32 keep() { return t[0] + u[0]; }\n")
    execute_process(COMMAND "${CC}" -S -O2 ${ARGN} "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    set(status "${status}" PARENT_SCOPE)
    set(diagnostics "${out}${err}" PARENT_SCOPE)
endfunction()

set(accepted [=[
$::static_assert(p == &t[0] && &t[1] != &t[0] && p + 1 == &t[1], "one object: equality");
$::static_assert(&t[0] < &t[1] && &t[1] <= &t[1] && &t[2] > &t[1] && &t[0] >= p, "one object: order");
$::static_assert(&t[2] - &t[0] == 2 && p - &t[1] == -1, "one array: difference");
$::static_assert(&s.arr[0] < &s.b && &s.arr[2] - &s.arr[0] == 2 && (const i32 *)ps == &s.arr[0], "members");
$::static_assert(s.arr + 1 == &s.arr[1] && ps->arr + 2 == &s.arr[2], "views and addresses of one object");
$::static_assert(heavy.name == hero.name, "a copied string address");
$::static_assert(&t[0] != &u[0] && !(&t[1] == &u[1]) && p != &u[1], "distinct objects");
$::static_assert(fp == g && fp != h && g != h, "functions");
$::static_assert(scan::digit == scan::digit, "one label");
$::static_assert(p != 0 && fp != 0 && &t[0] != 0 && s1 != 0 && 0 != ps, "null");
$::static_assert(s1 + 1 == &s1[1] && s1 < s1 + 3 && (s1 + 3) - s1 == 3, "one string");
$::static_assert(s1 != (const u8 *)&t[0], "a string and an object");
[[eval_only]] static bool local_differs() {
    i32 local[2] = { 0, 0 };
    return &local[0] != &t[0] && &local[1] - &local[0] == 1;
}
$::static_assert(local_differs(), "translation-time storage and an object");
[[eval_only]] static i32 truth() { return p && fp ? 1 : 2; }
enum truths { by_call = truth(), by_condition = p ? 1 : 2, by_not = !p };
$::static_assert(by_call == 1 && by_condition == 1 && by_not == 0, "addresses as truth values");
$::static_assert((const i32 *)0x1000 == (const i32 *)0x1000 && (const i32 *)0x1000 < (const i32 *)0x2000 &&
                 (const i32 *)0x1008 - (const i32 *)0x1000 == 2, "absolute addresses");
]=])
set(targets_x86_64 x86_64-unknown-linux-gnu)
set(targets_mips mips-unknown-elf mips64-unknown-elf)
foreach(target IN LISTS targets_${TEST_ARCH})
    compile(accepted_${target} "${accepted}" -target ${target})
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "accepted (${target}): unexpected rejection\n${diagnostics}")
    endif()
endforeach()

if(NOT TEST_ARCH STREQUAL "x86_64")
    return()
endif()

# `location` is the line and column that the diagnostic names, counted from
# the first line after the declarations.
function(reject name location expected source)
    compile(${name} "${source}" -target x86_64-unknown-linux-gnu)
    string(REGEX MATCHALL "\n" newlines "${declarations}")
    list(LENGTH newlines offset)
    string(REGEX MATCH "^([0-9]+):([0-9]+)$" parts "${location}")
    math(EXPR line "${CMAKE_MATCH_1} + ${offset}")
    set(at "${line}:${CMAKE_MATCH_2}")
    string(FIND "${diagnostics}" "${name}.x:${at}: error: ${expected}" position)
    if(status EQUAL 0 OR position EQUAL -1)
        message(FATAL_ERROR "${name}: missing '${at}: error: ${expected}'\n${diagnostics}")
    endif()
endfunction()

reject(order 1:24 "the order of addresses of distinct objects depends on their emitted layout"
    [=[$::static_assert(&t[0] < &u[0], "");]=])
reject(difference 1:24 "the difference of addresses of distinct objects depends on their emitted layout"
    [=[$::static_assert(&u[0] - &t[0] == 2, "");]=])
reject(one_past 1:24 "the one-past pointer of an object and the address of another object compare by their emitted layout"
    [=[$::static_assert(&t[2] != &u[0], "");]=])
reject(other_array 2:26 "translation-time pointer subtraction requires positions in one array"
    [=[static const struct pair q[2] = { { { 1, 2 }, 3 }, { { 4, 5 }, 6 } };
$::static_assert(&q[1].b - &q[0].b == 3, "");]=])
reject(string_literals 1:21 "string literals may share storage"
    [=[$::static_assert(s1 != s2, "");]=])
reject(fresh_literals 1:24 "string literals may share storage"
    [=[$::static_assert("abc" != "abc", "");]=])
reject(absolute 1:38 "emitted object addresses cannot be inspected during translation-time evaluation"
    [=[$::static_assert((const i32 *)0x1000 != &t[0], "");]=])
reject(weak_null 1:21 "whether the address of weak 'w' is null depends on linking"
    [=[$::static_assert(&w != 0, "");]=])
reject(weak_object 1:21 "the address of 'w' may be another entity's"
    [=[$::static_assert(&w != &t[0], "");]=])
reject(weak_truth 1:32 "whether the address of weak 'w' is null depends on linking"
    [=[[[eval_only]] static i32 f() { if (&w) return 1; return 2; }
enum e { v = f() };]=])
reject(function_order 1:21 "function addresses have no translation-time order"
    [=[$::static_assert(fp < g, "");]=])
reject(labels 1:30 "comparison of distinct code labels depends on emitted addresses"
    [=[$::static_assert(scan::digit != scan::other, "");]=])
reject(weak_assert 1:1 "whether the address of weak 'w' is null depends on linking"
    [=[$::static_assert(&w, "");]=])
reject(weak_initializer 1:21 "whether the address of weak 'w' is null depends on linking"
    [=[global bool known = &w;]=])
