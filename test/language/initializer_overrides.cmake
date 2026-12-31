# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Brace lists that start from a value: a base of the list's own type, an
# aggregate member initialized from a value, and later entries that replace
# parts of either. Every other overlap of entries stays an error, in automatic,
# block-static, and file-scope initializers and in compound literals.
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

# `location` is the line and column the diagnostic names.
function(reject name location expected source)
    compile(${name} "${source}" ${ARGN})
    string(FIND "${diagnostics}" "${name}.x:${location}: error: ${expected}" position)
    if(status EQUAL 0 OR position EQUAL -1)
        message(FATAL_ERROR "${name}: missing '${location}: error: ${expected}'\n${diagnostics}")
    endif()
endfunction()

function(accept name source)
    compile(${name} "${source}" ${ARGN})
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: unexpected rejection\n${diagnostics}")
    endif()
endfunction()

set(types "struct pair { i32 k; i32 l; };\nunion either { i32 a; u32 b; };\nstruct outer { struct pair t; union either u; i32 n; };\n")
set(duplicate "duplicate destination in aggregate initializer")
set(overlap "aggregate initializer entry overlaps the destination of an earlier entry")

if(TEST_ARCH STREQUAL "x86_64")
    # A value, then a part of it; the same aggregate or part twice is an error.
    accept(part_after_value "${types}global i32 f(in struct pair x) {
    struct outer o = { .t = x, .t.l = 41, .n = 1 };
    return o.t.k + o.t.l;
}")
    reject(whole_twice 5:32 "${duplicate}" "${types}global i32 f(in struct pair x, in struct pair y) {
    struct outer o = { .t = x, .t = y }; return o.n; }")
    reject(part_twice 5:42 "${duplicate}" "${types}global i32 f(in struct pair x) {
    struct outer o = { .t = x, .t.l = 1, .t.l = 2 }; return o.n; }")
    reject(part_before_whole 5:34 "${overlap}" "${types}global i32 f(in struct pair x) {
    struct outer o = { .t.l = 1, .t = x }; return o.n; }")
    reject(part_after_list 5:39 "${overlap}" "${types}global i32 f() {
    struct outer o = { .t = { 1, 2 }, .t.l = 3 }; return o.n; }")
    reject(union_second_member 5:42 "${overlap}" "${types}global i32 f(in union either v) {
    struct outer o = { .u = v, .u.a = 1, .u.b = 2 }; return o.n; }")
    reject(union_two_members 5:32 "excess entry in union initializer" "${types}global i32 f() {
    union either e = { .a = 1, .b = 2 }; return e.a; }")
    reject(file_part_twice 5:45 "${duplicate}" "${types}static const struct pair p = { 1, 2 };
global struct outer o = { .t = p, .t.k = 1, .t.k = 2 };")

    # The base: only designated entries may follow it, and it has the list's type.
    accept(base_then_designators "${types}global i32 f(in struct outer x) {
    struct outer o = { x, .t.l = 5, .u.b = 6u32 };
    return o.t.k + o.t.l + o.n;
}")
    reject(positional_after_base 5:26 "excess entry in aggregate initializer" "${types}global i32 f(in struct pair x) {
    struct pair p = { x, 5 }; return p.l; }")
    reject(positional_after_array_base 2:45 "excess entry in aggregate initializer" "global i32 f() {
    i32 a[3] = { 1, 2, 3 }; i32 b[3] = { a, 4 }; return b[0]; }")
    reject(base_wrong_record 6:24 "a first entry of type 'struct pair' is neither a base of type 'struct other' nor a value of its first member"
        "${types}struct other { i32 k; i32 l; };\nglobal i32 f(in struct pair x) {
    struct other o = { x, .l = 1 }; return o.k; }")
    reject(file_base_wrong_record 6:33 "a first entry of type 'const struct pair' is neither a base of type 'const struct other' nor a value of its first member"
        "${types}struct other { i32 k; i32 l; };\nstatic const struct pair p = { 1, 2 };
static const struct other o = { p, .l = 1 };")
    reject(member_wrong_array 2:61 "aggregate initializer requires a brace list or an array of type 'i32[3]', not 'i32[2]'"
        "struct row { i32 v[3]; };\nglobal i32 f() { i32 a[2] = { 1, 2 }; struct row r = { .v = a }; return r.v[0]; }")
    reject(array_declaration_value 1:47 "aggregate initializer requires a brace list"
        "global i32 f() { i32 a[4] = { 1 }; i32 b[4] = a; return b[0]; }")

    # A vector's list follows the rules of an array of its lanes.
    set(lanes "typedef i32 word4 [[vector_size(16)]];\nstruct line { i32 n; word4 v; };\n")
    accept(vector_lists "${lanes}static const word4 k = { 1, 2, [3] = 4 };
global i32 f(in word4 x) {
    struct line l = { 1, .v = x, .v[2] = 3 };
    const word4 y = { k, [0 ... 1] = l.n };
    return y[0] + l.v[2];
}")
    reject(vector_excess 3:48 "vector initializer has no such lane"
        "${lanes}global word4 f() { return (word4){ 1, 2, 3, 4, 5 }; }")
    reject(vector_outside 3:36 "vector initializer has no such lane"
        "${lanes}global word4 f() { return (word4){ [4] = 1 }; }")
    reject(vector_lane_twice 3:45 "${duplicate}"
        "${lanes}global word4 f() { return (word4){ [1] = 1, [1] = 2 }; }")
    reject(vector_member 3:36 "member designator requires a record destination"
        "${lanes}global word4 f() { return (word4){ .x = 1 }; }")
    reject(vector_pointer 3:42 "implicit conversion from pointer 'void *' to integer 'i32' requires an explicit cast"
        "${lanes}global word4 f(in void *p) { word4 v = { p }; return v; }")
    reject(vector_positional_after_base 3:49 "excess entry in aggregate initializer"
        "${lanes}global word4 f(in word4 x) { return (word4){ x, 1 }; }")
    reject(vector_static_runtime 3:47 "runtime local or parameter is not a translation-time value"
        "${lanes}global word4 f(in i32 n) { static word4 v = { n }; return v; }")
endif()
set(targets_x86_64 x86_64-unknown-linux-gnu)
set(targets_mips mips-unknown-elf)
set(targets_aarch64 aarch64-none-elf)
foreach(target IN LISTS targets_${TEST_ARCH})
    reject(variable_length_base_${target} 1:60 "a variable-length array cannot take its initial value from an expression"
        "global i32 f(in i32 n) { i32 a[2] = { 1, 2 }; i32 v[n] = { a, [0] = 1 }; return v[0]; }" -target ${target})
endforeach()
if(TEST_ARCH STREQUAL "x86_64")
    reject(literal_positional_after_base 5:31 "excess entry in aggregate initializer" "${types}global i32 f(in struct pair x) {
    return ((struct pair){ x, 7 }).l; }")
    # A base in a static initializer is a translation-time value.
    reject(static_runtime_base 5:32 "runtime/static storage cannot be read during translation-time evaluation: 'p' is not const"
        "${types}static struct pair p = { 1, 2 };
static const struct pair q = { p, .l = 3 };")

    # A u8 array's leading string may be followed by designated replacements.
    accept(string_then_designators "global u8 f(in u8 c) {
    u8 s[8] = { \"abc\", [1] = c, [5] = 'z' };
    return s[1];
}
global u8 table[] = { \"xyz\", [0] = 'X' };
\$::static_assert(sizeof(table) == 4, \"bound from the string\");")
    reject(string_then_positional 1:35 "excess entry in u8 array initializer"
        "global u8 f() { u8 s[4] = { \"ab\", 'c' }; return s[0]; }")
    reject(string_then_outside 1:34 "array initializer designator is out of range"
        "global u8 f() { u8 s[] = { \"ab\", [3] = 'c' }; return s[0]; }")

    # A base satisfies exhaustive.
    accept(exhaustive_base "struct version [[exhaustive]] { u16 major; u16 minor; };
static const struct version current = { .major = 1, .minor = 4 };
global struct version next = { current, .minor = 5 };")
    reject(exhaustive_without_base 2:30 "initializer of exhaustive record 'version' does not name member 'major'"
        "struct version [[exhaustive]] { u16 major; u16 minor; };\nglobal struct version next = { .minor = 5 };")
    # A range acts as a base for each element it selects: a later entry may
    # replace a selected element, or any part of one, also with another range.
    # Every other overlap with a range entry stays an error.
    accept(range_then_element "global u8 a[8] = { [0 ... 7] = 2, [3] = 7, [5 ... 6] = 4 };
global i32 f(in i32 v) { u8 b[8] = { [0 ... 7] = (u8)v, [3] = 7 }; return b[3]; }")
    accept(range_then_part "${types}global struct pair p[4] = { [0 ... 3] = { 1, 2 }, [1].l = 3, [2] = { .l = 4 } };
global i32 f(in struct pair x) { struct pair q[4] = { [0 ... 3] = x, [1] = x, [1].k = 5 }; return q[1].k; }")
    accept(range_then_row "global i32 g[2][4] = { [0 ... 1][0 ... 3] = 1, [1] = { 2 }, [0][1 ... 2] = 3 };")
    accept(range_then_union_member "${types}global struct outer o[2] = { [0 ... 1].u.a = 1, [1].u.b = 2u32 };")
    accept(range_literal_base "global u8 a[8] = { (u8[8]){ [0 ... 7] = 6 }, [4] = 1 };")
    reject(range_after_entry 1:29 "${duplicate}" "global u8 a[8] = { [4] = 1, [0 ... 7] = 6 };")
    reject(range_override_twice 1:44 "${duplicate}" "global u8 a[8] = { [0 ... 7] = 6, [4] = 1, [4] = 2 };")
    reject(range_row_outside 1:42 "${overlap}" "global i32 g[2][4] = { [0][0 ... 3] = 1, [0] = { 2 } };")
    reject(range_member_outside 2:57 "${overlap}" "struct lanes { i32 lane[2]; i32 tail; };
global i32 f() { struct lanes s = { .lane[0 ... 1] = 1, .lane = { 2, 3 } }; return s.tail; }")
    reject(range_union_outside 2:61 "${overlap}" "union bank { i32 lane[2]; i64 whole; };
global i64 f() { union bank b[2] = { [1].lane[0 ... 1] = 1, [1].whole = 2 }; return b[1].whole; }")
    reject(range_part_then_element 5:59 "${overlap}" "${types}global i32 f() {
    struct pair p[4] = { [0 ... 3] = { 1, 2 }, [2].l = 7, [2] = { 3 } }; return p[2].k; }")
    reject(range_list_duplicate 5:48 "${duplicate}" "${types}global i32 f() {
    struct pair p[4] = { [0 ... 3] = { .k = 1, .k = 2 } }; return p[0].k; }")
    reject(literal_range_override_twice 1:58 "${duplicate}"
        "global u8 f() { return ((u8[4]){ [0 ... 3] = 1, [1] = 2, [1] = 3 })[1]; }")
    reject(block_static_range_after_entry 1:45 "${duplicate}"
        "global u8 f() { static u8 a[4] = { [1] = 2, [0 ... 3] = 1 }; return a[1]; }")
    # A compound literal in a static initializer outside a function is a static
    # object whose initial value that initializer may use, const or not.
    accept(static_literal_values "global u8 a[8] = { (u8[8]){ 1, 2 }, [5] = 7 };
struct quad { u8 b[4]; i32 k; };
global struct quad q = { .b = (u8[4]){ 1, 2, 3, 4 }, .k = 5 };
global u8 rows[2][4] = { [1] = (u8[4]){ 6, 7 } };
global struct quad copies[2] = { (struct quad[2]){ { { 1 }, 2 } }, [1].k = 3 };")
elseif(TEST_ARCH STREQUAL "mips")
    # The same rules on MIPS.
    reject(mips_part_before_whole 5:34 "${overlap}" "${types}global i32 f(in struct pair x) {
    struct outer o = { .t.l = 1, .t = x }; return o.n; }" -target mips-unknown-elf)
    accept(mips_base "${types}static const struct outer o = { .t = { 1, 2 }, .n = 3 };
global struct outer p = { o, .t.k = 4 };" -target mips-unknown-elf)
    reject(mips_range_row_outside 1:42 "${overlap}" "global i32 g[2][4] = { [0][0 ... 3] = 1, [0] = { 2 } };"
        -target mips-unknown-elf)
endif()
