# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Selectable warnings: each warning with and without its cause, the groups,
# -Werror and its forms, -w, unknown options, profiles, [[maybe_unused]], and
# [[fallthrough]]. warning_output.cmake checks that warnings leave the output
# unchanged.
cmake_minimum_required(VERSION 3.20)

foreach(required CC CPP OUTPUT)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} is required")
    endif()
endforeach()
file(REMOVE_RECURSE "${OUTPUT}")
file(MAKE_DIRECTORY "${OUTPUT}")

# compile(CASE SOURCE FLAGS...) sets `status` and `err`.
function(compile case source)
    file(WRITE "${OUTPUT}/${case}.x" "${source}")
    if(NOT warning_target)
        set(warning_target -target x86_64-unknown-linux-gnu)
    endif()
    execute_process(COMMAND "${CC}" -S ${warning_target} ${ARGN}
        "${OUTPUT}/${case}.x" -o "${OUTPUT}/${case}.s"
        RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE error)
    set(status "${result}" PARENT_SCOPE)
    set(err "${out}${error}" PARENT_SCOPE)
endfunction()

# The expect functions also set `err` for further checks.
function(expect case source pattern)
    compile(${case} "${source}" ${ARGN})
    if(NOT status EQUAL 0 OR NOT err MATCHES "${pattern}")
        message(FATAL_ERROR "${case}: expected '${pattern}'\n${err}")
    endif()
    set(err "${err}" PARENT_SCOPE)
endfunction()

# Fails unless `err` holds COUNT warnings.
function(expect_count case count)
    string(REGEX MATCHALL "warning:" reports "${err}")
    list(LENGTH reports total)
    if(NOT total EQUAL count)
        message(FATAL_ERROR "${case}: expected ${count} warnings, got ${total}\n${err}")
    endif()
endfunction()

function(expect_clean case source)
    compile(${case} "${source}" ${ARGN})
    if(NOT status EQUAL 0 OR NOT err STREQUAL "")
        message(FATAL_ERROR "${case}: expected no diagnostic\n${err}")
    endif()
endfunction()

function(expect_error case source pattern)
    compile(${case} "${source}" ${ARGN})
    if(NOT status EQUAL 1 OR NOT err MATCHES "${pattern}")
        message(FATAL_ERROR "${case}: expected error '${pattern}'\n${err}")
    endif()
    set(err "${err}" PARENT_SCOPE)
endfunction()

# --- -Wunused-variable ---

set(unused_local [=[
global u32 f(in u32 a) {
    u32 spare = a;
    return 1;
}
]=])
expect(unused_local "${unused_local}"
    "unused_local.x:2:9: warning: unused variable 'spare' \\[-Wunused-variable\\]" -Wunused-variable)
expect_clean(unused_local_default "${unused_local}")
expect_clean(unused_local_marked [=[
global u32 f(in u32 a) {
    [[maybe_unused]] u32 spare = a;
    u32 used = a;
    (void)used;
    return 1;
}
]=] -Wall)
expect(unused_block_static [=[
global u32 f() {
    static u32 calls;
    return 1;
}
]=] "unused_block_static.x:2:16: warning: unused variable 'calls'" -Wall)
file(WRITE "${OUTPUT}/table.xh" "static const u32 header_table[2] = { 1, 2 };\n")
expect(unused_static_object [=[
#include "table.xh"
static u32 counter;
static const u32 table[1] = { 3 };
[[maybe_unused]] static u32 spare;
static u32 used = 4;
global u32 read() { return used; }
]=] "unused_static_object.x:2:12: warning: 'counter' defined but not used \\[-Wunused-variable\\]" -Wall)
if(NOT err MATCHES "unused_static_object.x:3:18: warning: 'table' defined but not used")
    message(FATAL_ERROR "unused_static_object: a const object in the input file\n${err}")
endif()
# Not header_table, which an included file defines, nor spare or used.
expect_count(unused_static_object 2)

# --- -Wunused-parameter ---

set(unused_parameter [=[
global u32 f(in u32 used, in u32 spare, in u32, in u32 [[maybe_unused]] marked, out u32 result) {
    result = used;
    return used;
}
[[macro]]
static $::meta::tokens constant(in $::meta::tokens input) {
    return $::quote { 1u32 };
}
global u32 g() { return constant!(); }
]=])
expect(unused_parameter "${unused_parameter}"
    "unused_parameter.x:1:34: warning: unused parameter 'spare' \\[-Wunused-parameter\\]" -Wall -Wextra)
# Not the unnamed, marked, or output parameter, nor the macro's input.
expect_count(unused_parameter 1)
expect(unused_parameter_unused "${unused_parameter}" "unused parameter 'spare'" -Wunused -Wextra)
# As in GCC, -Wextra alone does not enable it: -Wunused must be on too.
expect_clean(unused_parameter_extra "${unused_parameter}" -Wextra)
expect_clean(unused_parameter_all "${unused_parameter}" -Wall)
# A naked function reads its parameters through their locations.
expect_clean(unused_parameter_naked [=[
[[naked]] global void f(in u32 value "edi") {
    $::_ret();
}
]=] -Wall -Wextra)

# --- -Wunused-function ---

set(unused_function [=[
static u32 spare() { return 1; }
static u32 called() { return 2; }
static u32 square(in u32 x) { return x * x; }
static u32 addressed() { return 3; }
static inline u32 hinted() { return 4; }
[[maybe_unused]] static u32 marked() { return 5; }
[[used]] static u32 kept() { return 6; }
static $::meta::tokens helper(in $::meta::tokens input) { return input; }
global u32 answer = square(6);
global u32 (*pointer)() = addressed;
global u32 entry() { return called(); }
]=])
expect(unused_function "${unused_function}"
    "unused_function.x:1:12: warning: 'spare' defined but not used \\[-Wunused-function\\]" -Wall)
expect_count(unused_function 1)
expect_clean(unused_function_default "${unused_function}")
# An alias names the definition it aliases by link name.
expect(unused_alias [=[
[[link_name("cross_target")]] static u32 target() { return 7; }
[[alias("cross_target")]] global u32 exported();
static u32 lonely() { return 8; }
]=] "unused_alias.x:3:12: warning: 'lonely' defined but not used" -Wall)
expect_count(unused_alias 1)
expect_clean(unused_function_disabled "${unused_function}" -Wall -Wno-unused-function)

# --- -Wimplicit-fallthrough and [[fallthrough]] ---

set(fallthrough [=[
[[noreturn]] void stop();
global u32 f(in u32 x) {
    switch (x) {
    case 0:
        x = 1;
    case 1:
        x = 2;
        break;
    case 2:
        x = 3;
        [[fallthrough]];
    case 3:
    case 4:
        if (x > 3) return 1; else return 2;
    case 5:
        stop();
    case 6:
        for (;;) {}
    case 7:
        $::unreachable();
    case 8:
        if (x == 8) { x = 9; [[fallthrough]]; } else { return 3; }
    case 9:
        while (1) { if (x == 0) break; }
    default:
        break;
    }
    return x;
}
]=])
expect(fallthrough "${fallthrough}"
    "fallthrough.x:5:9: warning: this statement may fall through \\[-Wimplicit-fallthrough\\]" -Wextra)
if(NOT err MATCHES "fallthrough.x:6:5: note: here" OR
   NOT err MATCHES "fallthrough.x:24:9: warning: this statement may fall through")
    message(FATAL_ERROR "fallthrough: missing note or the loop that breaks\n${err}")
endif()
string(REGEX MATCHALL "may fall through" reports "${err}")
list(LENGTH reports count)
if(NOT count EQUAL 2)
    message(FATAL_ERROR "fallthrough: expected two reports\n${err}")
endif()
expect_clean(fallthrough_default "${fallthrough}")
# A fallthrough statement in an if without else, or before the first label,
# is placed well; the if itself may still fall through.
set(fallthrough_if [=[
global u32 f(in u32 x) {
    switch (x) {
    [[fallthrough]];
    case 0:
        if (x == 0) [[fallthrough]];
    case 1:
        return 1;
    }
    return 0;
}
]=])
expect(fallthrough_if "${fallthrough_if}" "fallthrough_if.x:5:9: warning: this statement may fall through" -Wextra)
expect_count(fallthrough_if 1)
expect_clean(fallthrough_if_default "${fallthrough_if}")
# A switch with its own default label, whose last statement cannot complete
# normally and that no break leaves, cannot complete normally either.
set(fallthrough_switch [=[
u32 g(in u32 v);
global u32 f(in u32 op, in u32 sub) {
    switch (op) {
    case 0:
        switch (sub) {
        case 1:
            return g(1);
        default:
            return 0;
        }
    case 1:
        switch (sub) {
        case 1:
            return g(2);
        }
    case 2:
        switch (sub) {
        default:
            if (sub == 3) break;
            return g(3);
        }
    case 3:
        switch (sub) {
        default:
            for (;;) { if (sub == 4) break; }
            return g(4);
        }
    default:
        return 1;
    }
}
]=])
expect(fallthrough_switch "${fallthrough_switch}"
    "fallthrough_switch.x:12:9: warning: this statement may fall through" -Wextra)
if(NOT err MATCHES "fallthrough_switch.x:17:9: warning: this statement may fall through")
    message(FATAL_ERROR "fallthrough_switch: no report for the switch that a break leaves\n${err}")
endif()
expect_count(fallthrough_switch 2)
expect_error(fallthrough_outside [=[
global void f() {
    [[fallthrough]];
}
]=] "fallthrough_outside.x:2:7: error: a fallthrough statement must precede a case or default label")
expect_error(fallthrough_not_last [=[
global void f(in u32 x) {
    switch (x) {
    case 0:
        [[fallthrough]];
        x = 1;
    case 1:
        break;
    }
}
]=] "fallthrough_not_last.x:4:11: error: a fallthrough statement must precede")
expect_error(fallthrough_end [=[
global void f(in u32 x) {
    switch (x) {
    case 0:
        x = 1;
        [[fallthrough]];
    }
}
]=] "fallthrough_end.x:5:11: error: a fallthrough statement must precede")
expect_error(fallthrough_statement [=[
global void f(in u32 x) {
    switch (x) {
    case 0:
        [[fallthrough]] x = 1;
    case 1:
        break;
    }
}
]=] "fallthrough applies only to an empty statement")
expect_error(fallthrough_arguments [=[
global void f(in u32 x) {
    switch (x) {
    case 0:
        [[fallthrough(1)]];
    case 1:
        break;
    }
}
]=] "fallthrough does not take arguments")
expect_error(fallthrough_twice [=[
global void f(in u32 x) {
    switch (x) {
    case 0:
        [[fallthrough, fallthrough]];
    case 1:
        break;
    }
}
]=] "fallthrough_twice.x:4:24: error: an empty statement has at most one fallthrough attribute")
expect_error(maybe_unused_record [=[
struct point [[maybe_unused]] { u32 x; };
]=] "attribute 'maybe_unused' is valid only on a function, object, or parameter")

# --- -Wunreachable-code ---

# The first statement of each run that follows a statement unable to complete
# normally, with a note at that statement.
set(unreachable [=[
[[noreturn]] void stop();
global u32 f(in u32 x) {
    if (x == 0) {
        return 1;
        x = 2;
    }
    switch (x) {
    case 1:
        stop();
        break;
    case 2:
        return 3;
    case 3:
        goto done;
        x = 4;
        x = 5;
    default:
        break;
    }
    while (x < 10) {
        x = x + 1;
        continue;
        x = 0;
    }
    if (x == 11) return 1; else return 2;
    x = 6;
done:
    return x;
}
]=])
expect(unreachable "${unreachable}" "unreachable.x:5:9: warning: unreachable statement \\[-Wunreachable-code\\]")
foreach(report "5:9: warning" "4:9: note" "10:9: warning" "9:9: note" "15:9: warning" "14:9: note"
               "23:9: warning" "22:9: note" "26:5: warning" "25:5: note")
    if(NOT err MATCHES "unreachable.x:${report}")
        message(FATAL_ERROR "unreachable: no ${report}\n${err}")
    endif()
endforeach()
expect_count(unreachable 5)
expect_clean(unreachable_off "${unreachable}" -Wno-unreachable-code)
# A label enters a statement, and a declaration without an initializer or an
# empty statement does nothing.
expect_clean(unreachable_entered [=[
global u32 f(in u32 x) {
    u32 y;
    goto skip;
    [[maybe_unused]] u32 spare;
    ;
skip:
    y = x;
    if (x == 0) {
        goto inside;
    } else {
        return y;
    }
    {
    inside:
        y = y + 1;
    }
    return y;
}
]=])
# A target return terminates the naked body. The discarded statement
# gets the same warning and note as after a source-level return.
expect(unreachable_instruction [=[
[[naked, clobber("flags")]]
global u64 answer() -> "rax" {
    register u64 result "rax";
    result = 42;
    $::_ret();
    result = 43;
}
]=] "unreachable_instruction.x:6:5: warning: unreachable statement \\[-Wunreachable-code\\]")
if(NOT err MATCHES "unreachable_instruction.x:5:5: note: control does not continue past this statement")
    message(FATAL_ERROR "unreachable_instruction: missing note\n${err}")
endif()
# A switch that cannot complete normally ends control like an if whose
# branches all do.
expect(unreachable_switch [=[
global u32 f(in u32 x) {
    switch (x) {
    case 0:
        return 1;
    default:
        return 2;
    }
    return 3;
}
]=] "unreachable_switch.x:8:5: warning: unreachable statement \\[-Wunreachable-code\\]")
if(NOT err MATCHES "unreachable_switch.x:2:5: note: control does not continue past this statement")
    message(FATAL_ERROR "unreachable_switch: missing note\n${err}")
endif()

# --- -Wsign-compare ---

set(sign_compare [=[
global bool f(in i32 a, in u32 b, in u8 c, in i64 d, in iptr m, in uptr n) {
    bool r = a < b;
    r = m >= n;
    r = c < b;
    r = b > 0;
    r = (a & 0xff) < b;
    r = d < b;
    r = b == 5;
    r = (u32)a < b;
    return r;
}
]=])
expect(sign_compare "${sign_compare}"
    "sign_compare.x:2:16: warning: comparison of integer expressions of different signedness: 'i32' and 'u32' \\[-Wsign-compare\\]"
    -Wextra)
if(NOT err MATCHES "sign_compare.x:3:11: warning: comparison of integer expressions of different signedness: 'iptr' and 'uptr'")
    message(FATAL_ERROR "sign_compare: missing the pointer-width comparison\n${err}")
endif()
string(REGEX MATCHALL "different signedness" reports "${err}")
list(LENGTH reports count)
if(NOT count EQUAL 2)
    message(FATAL_ERROR "sign_compare: expected two reports\n${err}")
endif()
expect_clean(sign_compare_all "${sign_compare}" -Wall)

# --- -Wconversion, -Wsign-conversion, -Wfloat-conversion ---

set(conversion [=[
void take(in u8 value);
global u8 f(in u32 v, in i32 s, in f64 d, in u8 x, in u8 y, in i64 l) {
    u8 a = v;
    take(v);
    u8 b = 300;
    u32 c = -1;
    u32 e = s;
    i32 g = d;
    f32 h = d;
    f32 k = 0.1;
    f64 m = l;
    a = v;
    u8 ok1 = 200;
    u8 ok2 = x + y;
    u8 ok3 = v & 0xff;
    u8 ok4 = (u8)v;
    u8 ok5 = 1 << 7;
    f32 ok6 = 0.5;
    i32 ok7 = 2.0;
    bool ok8 = v;
    i64 ok9 = v;
    a += v;
    return a;
}
]=])
expect(conversion "${conversion}"
    "conversion.x:3:12: warning: conversion from 'u32' to 'u8' may change value \\[-Wconversion\\]" -Wconversion)
foreach(expected
        "conversion.x:4:10: warning: conversion from 'u32' to 'u8' may change value"
        "conversion.x:5:12: warning: conversion from 'i32' to 'u8' changes value from '300' to '44' \\[-Wconversion\\]"
        "conversion.x:6:13: warning: conversion from 'i32' to 'u32' changes value from '-1' to '4294967295' \\[-Wsign-conversion\\]"
        "conversion.x:7:13: warning: conversion to 'u32' from 'i32' may change the sign of the result \\[-Wsign-conversion\\]"
        "conversion.x:8:13: warning: conversion from 'f64' to 'i32' may change value \\[-Wfloat-conversion\\]"
        "conversion.x:9:13: warning: conversion from 'f64' to 'f32' may change value \\[-Wfloat-conversion\\]"
        "conversion.x:10:13: warning: conversion from 'f64' to 'f32' changes the value of a constant"
        "conversion.x:11:13: warning: conversion from 'i64' to 'f64' may change value \\[-Wconversion\\]"
        "conversion.x:12:9: warning: conversion from 'u32' to 'u8' may change value"
        "conversion.x:22:7: warning: conversion from 'u32' to 'u8' may change value")
    if(NOT err MATCHES "${expected}")
        message(FATAL_ERROR "conversion: missing '${expected}'\n${err}")
    endif()
endforeach()
if(err MATCHES "conversion.x:(1[3-9]|2[01]):")
    message(FATAL_ERROR "conversion: a conversion that keeps its value was reported\n${err}")
endif()
compile(conversion_narrow "${conversion}" -Wconversion -Wno-sign-conversion -Wno-float-conversion)
if(NOT status EQUAL 0 OR err MATCHES "sign-conversion|float-conversion" OR NOT err MATCHES "\\[-Wconversion\\]")
    message(FATAL_ERROR "conversion_narrow: -Wno-sign-conversion and -Wno-float-conversion\n${err}")
endif()
# -Wall and -Wextra do not enable -Wconversion; the locals are unused.
expect_clean(conversion_default "${conversion}" -Wall -Wextra -Wno-unused-variable)

# --- -Wenum-conversion ---

set(enum_conversion [=[
typedef enum Res [[underlying(i32)]] { RES_NONE, RES_A = 5, RES_B } Res;
typedef enum Kind { KIND_A, KIND_B } Kind;
struct Row { Res res; Kind kind : 4; u8 raw; };
static const Res table[] = { RES_A, 6, 0 };
static const struct Row row = { .res = 8, .kind = RES_A };
static Res plain(void) { return 5; }
global i32 bad(Res r, Kind k, i32 n) {
    r = n;
    r = n + RES_A;
    r = n ? RES_A : 9;
    if (r == 6 || r == k || r < n) return plain();
    switch (r) {
    case 6: return 1;
    case KIND_B: return 2;
    }
    return bad(7, r, 0);
}
global i32 good(Res r, Kind k, i32 n, struct Row* p) {
    r = r + 1;
    r = RES_A + n;
    r = n ? RES_A : 0;
    r = (Res)n;
    r += 2;
    r++;
    p->kind = k & ~KIND_B;
    p->raw = KIND_B;
    for (i32 i = RES_A; i < RES_B; i++) n += i;
    if (n == RES_A || p->raw == KIND_A || r > RES_A || r == 0 || (r & 3) == 1) n++;
    switch (r) { case RES_A: case RES_A + 7: case (RES_B | 8): case 0: n++; }
    switch (n) { case RES_A: case 3: n++; }
    return good(RES_B, k, r, p) + table[n] + row.res;
}
]=])
expect(enum_conversion "${enum_conversion}"
    "enum_conversion.x:4:37: warning: implicit conversion from 'i32' to 'enum Res' \\[-Wenum-conversion\\]"
    -Wenum-conversion)
foreach(expected IN ITEMS
        "5:40: warning: implicit conversion from 'i32' to 'enum Res'"
        "5:51: warning: implicit conversion from 'enum Res' to 'enum Kind'"
        "6:33: warning: implicit conversion from 'i32' to 'enum Res'"
        "8:9: warning: implicit conversion from 'i32' to 'enum Res'"
        "9:11: warning: implicit conversion from 'i32' to 'enum Res'"
        "10:21: warning: implicit conversion from 'i32' to 'enum Res'"
        "11:11: warning: comparison of 'enum Res' with 'i32'"
        "11:21: warning: comparison of 'enum Res' with 'enum Kind'"
        "11:31: warning: comparison of 'enum Res' with 'i32'"
        "13:10: warning: case value of type 'i32' for 'enum Res'"
        "14:10: warning: case value of type 'enum Kind' for 'enum Res'"
        "16:16: warning: implicit conversion from 'i32' to 'enum Res'"
        "16:19: warning: implicit conversion from 'enum Res' to 'enum Kind'")
    if(NOT err MATCHES "enum_conversion.x:${expected}")
        message(FATAL_ERROR "enum_conversion: missing '${expected}'\n${err}")
    endif()
endforeach()
expect_count(enum_conversion 14)
expect_clean(enum_conversion_default "${enum_conversion}" -Wall -Wextra)

# --- -Warray-bounds ---

set(array_bounds [=[
struct point { f32 x; f32 y; u32 cells[4]; };
struct open { u32 count; u32 items[]; };
enum { room = 4 };
global u32 f(in struct point *p, in u32 (*rows)[3], in i32 k) {
    u32 local = 1;
    return p->cells[room] +
        *&p->cells[5] +
        rows[7][-1] +
        (u32)(&p->x)[k] +
        (&local)[1] +
        (&p->cells)[1][0];
}
]=])
expect(array_bounds "${array_bounds}"
    "array_bounds.x:6:21: warning: subscript 4 is outside the bounds of 'u32\\[4\\]' \\[-Warray-bounds\\]" -Wall)
foreach(pattern IN ITEMS
        "array_bounds.x:7:20: warning: subscript 5 is outside the bounds of 'u32\\[4\\]'"
        "array_bounds.x:8:17: warning: subscript -1 is outside the bounds of 'u32\\[3\\]'"
        "array_bounds.x:9:22: warning: a subscript other than 0 is outside the single object of type 'f32'"
        "array_bounds.x:10:18: warning: subscript 1 is outside the single object of type 'u32'"
        "array_bounds.x:11:21: warning: subscript 1 is outside the single object of type 'u32\\[4\\]'")
    if(NOT err MATCHES "${pattern}")
        message(FATAL_ERROR "array_bounds: expected '${pattern}'\n${err}")
    endif()
endforeach()
expect_count(array_bounds 6)
expect_clean(array_bounds_default "${array_bounds}")
expect_clean(array_bounds_disabled "${array_bounds}" -Wall -Wno-array-bounds)
# Valid subscripts: variable ones of an array, through a pointer, from an
# element's address, of an array without a bound, and the address past the
# end; and those that a constant condition leaves out.
expect_clean(array_bounds_valid [=[
struct point { f32 x; f32 y; u32 cells[4]; };
struct open { u32 count; u32 items[]; };
enum { room = 4 };
static u32 pick<u32 I>(in struct point *p) {
    if (I < room) return p->cells[I];
    return 0;
}
global u32 f(in struct point *p, in u32 k, in struct open *o, in u32 *q) {
    u32 sum = p->cells[3] + p->cells[k] + o->items[9] + q[5] + (&q[2])[1] + (&p->cells[1])[2] + (&*q)[4] +
        (&p->cells)[0][1] + (u32)(&p->x)[0];
    const u32 *end = &p->cells[room];
    const f32 *past = &(&p->x)[1];
    if (room > 8) sum += p->cells[7];
    else sum += p->cells[0];
    sum += room > 8 ? p->cells[8] : p->cells[1];
    if (room > 8 && p->cells[9] != 0) sum += 1;
    return sum + (u32)(end - p->cells) + (u32)(past != &p->x) + pick::<9>(p) + pick::<2>(p);
}
]=] -Wall)

# --- Groups, -Werror, -w, and unknown options ---

expect_clean(order_independent "${unused_local}" -Wno-unused-variable -Wall)
expect_clean(group_off "${unused_local}" -Wall -Wno-unused)
expect_clean(all_off "${unused_local}" -Wall -Wno-all)
expect_clean(inhibit "${unused_local}" -Wall -Werror -w)
expect_error(werror "${unused_local}"
    "werror.x:2:9: error: unused variable 'spare' \\[-Werror=unused-variable\\]" -Wall -Werror)
if(NOT err MATCHES "cc: note: all warnings being treated as errors")
    message(FATAL_ERROR "werror: missing the -Werror note\n${err}")
endif()
expect_error(werror_one "${unused_local}" "error: unused variable 'spare' \\[-Werror=unused-variable\\]"
    -Werror=unused-variable)
if(err MATCHES "all warnings being treated")
    message(FATAL_ERROR "werror_one: -Werror=NAME is not -Werror\n${err}")
endif()
expect_error(werror_group "${unused_local}" "\\[-Werror=unused-variable\\]" -Werror=unused)
expect(werror_exempt "${unused_local}" "warning: unused variable 'spare' \\[-Wunused-variable\\]"
    -Wall -Werror -Wno-error=unused-variable)
expect_error(unknown_warning "${unused_local}" "cc: error: unknown warning option '-Wunused-varible' from -Wunused-varible; did you mean '-Wunused-variable'\\?"
    -Wunused-varible)
expect_clean(unknown_negative_quiet "${unused_local}" -Wno-missing-braces)
expect(unknown_negative_noted "${unused_local}"
    "cc: note: unrecognized command-line option '-Wno-missing-braces' may have been intended to silence earlier diagnostics"
    -Wall -Wno-missing-braces)
expect_error(unknown_werror "${unused_local}" "unknown warning option '-Wmissing-braces'" -Werror=missing-braces)
expect_error(unknown_no_werror "${unused_local}" "unknown warning option '-Wmissing-braces' in '-Wno-error=missing-braces'"
    -Wno-error=missing-braces)
expect_error(warning_value "${unused_local}" "warning option '-Wformat=2' takes no value" -Wformat=2)

# The default warnings are selectable too.
set(directive "#warning check this\nglobal u32 f() { return 1; }\n")
expect(cpp_default "${directive}" "cpp_default.x:1:1: warning: #warning check this \\[-Wcpp\\]")
expect_clean(cpp_disabled "${directive}" -Wno-cpp)
expect_error(cpp_error "${directive}" "error: #warning check this \\[-Werror=cpp\\]" -Werror)
file(WRITE "${OUTPUT}/directive.x" "${directive}")
foreach(flag -Wno-cpp -Werror)
    execute_process(COMMAND "${CPP}" ${flag} "${OUTPUT}/directive.x" -o "${OUTPUT}/directive${flag}.i"
        RESULT_VARIABLE result ERROR_VARIABLE error)
    if((flag STREQUAL "-Wno-cpp" AND (NOT result EQUAL 0 OR NOT error STREQUAL "")) OR
       (flag STREQUAL "-Werror" AND (NOT result EQUAL 1 OR NOT error MATCHES "\\[-Werror=cpp\\]")))
        message(FATAL_ERROR "cpp ${flag}: unexpected result ${result}\n${error}")
    endif()
endforeach()
set(packed [=[
struct record [[packed]] { u8 tag; u32 value; };
global u32 *member(in struct record *r) { return &r->value; }
]=])
expect(packed_default "${packed}" "\\[-Waddress-of-packed-member\\]")
expect_clean(packed_disabled "${packed}" -Wno-address-of-packed-member)

# -Wvarargs: a va_list record that an earlier call may have advanced is passed
# again. Restarting the binding, or exclusive paths, are quiet; ms_abi's
# va_list is a cursor that a callee cannot advance.
set(varargs [=[
[[abi("sysv_abi")]] i32 vprintf(in const u8 *format, in void *arguments);
[[abi("sysv_abi"), variadic(void *arguments "va_list")]]
global i32 again(in i32 passes, in const u8 *format, ...) {
    i32 total = 0;
    for (i32 pass = 0; pass < passes; pass++)
        total += vprintf(format, arguments);
    return total;
}
[[abi("sysv_abi"), variadic(void *arguments "va_list")]]
global i32 restarted(in i32 passes, in const u8 *format, ...) {
    i32 total = 0;
    for (i32 pass = 0; pass < passes; pass++) {
        $::variadic_start(arguments);
        total += vprintf(format, arguments);
    }
    return total;
}
[[abi("sysv_abi"), variadic(void *arguments "va_list")]]
global i32 either(in i32 which, in const u8 *format, ...) {
    if (which) return vprintf(format, arguments);
    return vprintf("-", arguments);
}
[[abi("ms_abi")]] i32 ms_vprintf(in const u8 *format, in void *arguments);
[[abi("ms_abi"), variadic(void *arguments "va_list")]]
global i32 cursor(in const u8 *format, ...) {
    return ms_vprintf(format, arguments) + ms_vprintf(format, arguments);
}
]=])
expect(varargs_default "${varargs}"
    "varargs_default.x:6:34: warning: variadic binding 'arguments' designates unspecified arguments if an earlier callee read through it. Use \\$::variadic_start\\(arguments\\) to restart at the first argument \\[-Wvarargs\\]")
expect_count(varargs_default 1)
if(NOT err MATCHES "varargs_default.x:2:35: note: 'arguments' was bound here")
    message(FATAL_ERROR "varargs_default: no note at the binding\n${err}")
endif()
expect_clean(varargs_disabled "${varargs}" -Wno-varargs)

# A profile sets warnings like other options.
file(WRITE "${OUTPUT}/profile.y" [=[
profile "strict" {
    target = "x86_64-unknown-linux-gnu";
    abi = "x";
    w.all = true;
    w.error = true;
}
]=])
compile(profile "${unused_local}" "--model=${OUTPUT}/profile.y" -mprofile=strict)
if(NOT status EQUAL 1 OR NOT err MATCHES "\\[-Werror=unused-variable\\]")
    message(FATAL_ERROR "profile: w.all and w.error were not applied\n${err}")
endif()
expect_clean(profile_override "${unused_local}" "--model=${OUTPUT}/profile.y" -mprofile=strict -Wno-unused-variable)
execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -Wall --print-options=warning
    RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE error)
if(NOT result EQUAL 0 OR
   NOT out MATCHES "w.unused-parameter  type: boolean  value: off  origin: default[^\n]*enabled_by: -Wunused and -Wextra" OR
   NOT out MATCHES "w.unused-variable  type: boolean  value: on  origin: command-line[^\n]*source: -Wall" OR
   out MATCHES "f\\.tree-ccp")
    message(FATAL_ERROR "--print-options=warning\n${out}${error}")
endif()

# File-scope scalar conversions use the same rules as local initializers.
set(global_conversions [=[
namespace values {
global u8 narrow = 300;
global u32 sign = -1;
global f32 fraction = 1.23456789;
global u8 fits = 200;
}
]=])
expect(global_conversions "${global_conversions}" "conversion from 'i32' to 'u8' changes value from '300' to '44'" -Wconversion)
foreach(expected "\\[-Wconversion\\]" "\\[-Wsign-conversion\\]" "\\[-Wfloat-conversion\\]")
    if(NOT err MATCHES "${expected}")
        message(FATAL_ERROR "global_conversions: missing '${expected}'\n${err}")
    endif()
endforeach()
expect_count(global_conversions 3)
expect_clean(global_conversions_disabled "${global_conversions}" -Wno-conversion)
expect_error(global_conversions_error "${global_conversions}" "\\[-Werror=conversion\\]" -Werror=conversion)

# maybe_unused changes diagnostics, including for translation-only cells.
expect_clean(unused_meta_cell [=[
[[eval_only]] static u32 helper() {
    [[maybe_unused]] $::meta::buffer b = $::meta::alloc(1);
    return 7;
}
global u32 result = helper();
]=] -Wall -Werror)

# A function's own references do not use its static definition.
set(recursive_statics [=[
namespace recursion {
static u32 lonely(in u32 n);
static u32 lonely(in u32 n) { return n ? recursion::lonely(n - 1) : 0; }
static u32 addressed(in u32 n) {
    u32 (*self)(in u32) = addressed;
    return n ? self(n - 1) : 0;
}
static u32 called(in u32 n) { return n ? called(n - 1) : 0; }
global u32 entry(in u32 n) { return called(n); }
}
]=])
expect(recursive_statics "${recursive_statics}" "'recursion::lonely' defined but not used" -Wunused-function)
if(NOT err MATCHES "'recursion::addressed' defined but not used")
    message(FATAL_ERROR "recursive_statics: a self-address does not use the function\n${err}")
endif()
expect_count(recursive_statics 2)
expect_clean(recursive_statics_disabled "${recursive_statics}" -Wno-unused-function)

set(falls_through "[[noreturn]] void halt();\nvoid halt() {\n}")
expect(noreturn_end "${falls_through}"
    "noreturn_end[.]x:3:1: warning: control reaches end of noreturn function .*invalid-noreturn")
expect_error(noreturn_end_error "${falls_through}"
    "error: control reaches end of noreturn function" -Werror=invalid-noreturn)
expect_clean(noreturn_end_off "${falls_through}" -Wno-invalid-noreturn)
expect_clean(noreturn_end_trap "[[noreturn]] void halt() { $::trap(); }")
expect_error(noreturn_return "[[noreturn]] void halt() { if (0) return; }"
    "error: return statement in noreturn function 'halt'" -w)
expect_error(noreturn_generic "[[noreturn]] static T halt<T>(T x) { return x; }"
    "error: return statement in noreturn function 'halt'")
set(noreturn_outputs [=[
[[noreturn]] void stop(in u32 reason, out u32 result, inout u32 state);
[[noreturn]] void spin(in u32 reason) { for (;;) {} }
void ordinary(out u32 result);
]=])
expect(noreturn_outputs "${noreturn_outputs}"
    "noreturn_outputs[.]x:1:47: warning: output of parameter 'result' is unobservable in a noreturn function")
if(NOT err MATCHES "noreturn_outputs[.]x:1:65: warning: output of parameter 'state' is unobservable")
    message(FATAL_ERROR "missing inout warning at the parameter: ${err}")
endif()
expect_count(noreturn_outputs 2)
expect_clean(noreturn_quiet "${noreturn_outputs}" -w)
expect_error(noreturn_promoted "${noreturn_outputs}"
    "noreturn_promoted[.]x:1:47: error: output of parameter 'result' is unobservable" -Werror)

set(stores [=[
struct pair { u8 x; i16 y; };
global struct pair small[] = { [1] = { .x = 300, .y = 4 } };
global u8 update(in u8 x, in u32 y) {
    u8 a = { 256 };
    struct pair p = (struct pair){ 1, 32768 };
    x += 300;
    x += 1;
    x &= 15;
    x >>= y;
    return x;
}
]=])
expect(stores "${stores}" "stores[.]x:2:45: warning: conversion from 'i32' to 'u8'" -Wconversion)
foreach(at "4:14" "5:39" "6:7")
    if(NOT err MATCHES "stores[.]x:${at}: warning: conversion from")
        message(FATAL_ERROR "missing conversion at ${at}: ${err}")
    endif()
endforeach()
expect_count(stores 4)
expect_clean(stores_quiet "${stores}" -Wconversion -Wno-conversion -Wno-sign-conversion -Wno-float-conversion)

# Distinguish an initializer, a discarded store, and a consumed value.
set(but_set [=[
struct cell { u32 value; };
void output(out u32 v);
global u32 updates(in u32 key, in u32 *p) {
    u32 assigned;
    (assigned) = key;
    u32 incremented = 0;
    ++incremented;
    incremented += key;
    u32 element[2];
    element[key & 1] = 3;
    struct cell record;
    record.value = 1;
    u32 result;
    output(result);
    [[maybe_unused]] u32 marked;
    marked = key;
    u32 consumed;
    *p = consumed = key;
    u32 addressed;
    u32 *ptr = &addressed;
    *ptr = 4;
    { u32 assigned = 3; *p += assigned; }
    return *ptr;
}
]=])
expect(but_set "${but_set}" "but_set.x:4:9: warning: variable 'assigned' set but not used \\[-Wunused-but-set-variable\\]" -Wunused-but-set-variable)
foreach(at "6:9" "9:9" "11:17" "13:9")
    if(NOT err MATCHES "but_set.x:${at}: warning: variable")
        message(FATAL_ERROR "but_set: missing warning at ${at}\n${err}")
    endif()
endforeach()
expect_count(but_set 5)
foreach(group -Wall -Wunused)
    expect(but_set_group "${but_set}" "set but not used" ${group})
    expect_count(but_set_group 5)
endforeach()
expect_clean(but_set_extra "${but_set}" -Wextra)
expect_clean(but_set_off "${but_set}" -Wno-unused-but-set-variable -Wall)
expect_error(but_set_promote "${but_set}"
    "but_set_promote.x:4:9: error: variable 'assigned' set but not used \\[-Werror=unused-but-set-variable\\]" -Werror=unused-but-set-variable)

# Register views with the same storage name overwrite each other.
expect(raw_register [=[
[[naked, clobber("rax")]]
global void send_word() {
    { register u64 discarded "rax"; discarded = 4u64; }
    { register u32 delivered "eax"; delivered = 7u32; }
    $::_ret();
}
]=] "'discarded' set but not used" -Wunused-but-set-variable)
expect_count(raw_register 1)

set(fields [=[
struct pair { u32 x; u32 : 3; u32 y; u32 z; };
struct box { struct pair p; u32 tag; };
union choice { u32 a; u32 b; };
global struct pair partial = {3};
global struct box nested = {{1, 2}};
global struct pair mixed = {3, .y = 5};
global struct pair zero = {0};
global struct pair empty = {};
global struct pair folded = {2 - 2};
global struct pair two_zeroes = {0, 0};
global union choice one = {7};
global struct pair local(in struct pair original) {
    struct pair base = {original};
    struct pair p = {1, 2, 3};
    return (struct pair){p.x};
}
]=])
expect(fields "${fields}"
    "fields.x:4:30: warning: missing initializer for field 'y' of 'struct pair' \\[-Wmissing-field-initializers\\]"
    -Wmissing-field-initializers)
foreach(at "5:29" "5:28" "10:33" "15:25")
    if(NOT err MATCHES "fields.x:${at}: warning: missing initializer")
        message(FATAL_ERROR "fields: missing warning at ${at}\n${err}")
    endif()
endforeach()
if(NOT err MATCHES "fields.x:1:35: note: field 'y' declared here")
    message(FATAL_ERROR "fields: missing member declaration location\n${err}")
endif()
expect_count(fields 5)
expect(fields_extra "${fields}" "missing initializer" -Wextra)
expect_count(fields_extra 5)
expect_clean(fields_all "${fields}" -Wall -Wno-unused-variable)
expect_clean(fields_disabled "${fields}" -Wno-missing-field-initializers -Wextra)
expect_error(fields_promoted "${fields}"
    "fields_promoted.x:15:25: error: missing initializer.*\\[-Werror=missing-field-initializers\\]"
    -Werror=missing-field-initializers)

set(returns [=[
enum state { idle, busy };
[[noreturn]] void halt();
global u32 missing(in u32 v) {
    if (v) return 9;
}
global u32 names(in enum state s) {
    switch (s) { case idle: return 1; case busy: return 2; }
}
global u32 exits(in u32 v) {
    for (;;) { if (v) break; }
}
global u32 complete(in enum state s) {
    switch (s) {
    case idle: return 2;
    default: halt();
    }
}
global u32 loops() { while (1) { continue; break; } }
global u32 dead() { halt(); u32 dead_code = 0; (void)dead_code; }
global u32 skips() { goto done; unused: ; done: return 1; }
global u32 jumps() { goto tail; return 1; tail: ; }
global void procedure() {}
]=])
# loops, dead, and jumps also hold unreachable statements.
expect(returns "${returns}"
    "returns.x:5:1: warning: control reaches end of non-void function \\[-Wreturn-type\\]" -Wreturn-type
    -Wno-unreachable-code)
foreach(at "8:1" "11:1" "21:51")
    if(NOT err MATCHES "returns.x:${at}: warning: control reaches end")
        message(FATAL_ERROR "returns: missing warning at ${at}\n${err}")
    endif()
endforeach()
expect_count(returns 4)
expect(returns_all "${returns}" "control reaches end" -Wall -Wno-unreachable-code)
expect_count(returns_all 4)
expect_clean(returns_extra "${returns}" -Wextra -Wno-unreachable-code)
expect_clean(returns_off "${returns}" -Wno-return-type -Wall -Wno-unreachable-code)
expect_error(returns_promoted "${returns}"
    "returns_promoted.x:5:1: error: control reaches end of non-void function \\[-Werror=return-type\\]" -Werror=return-type)

set(indirect_return [=[
[[noreturn]] u32 terminate();
global u32 nested_stop() { u32 n = 1 + terminate(); }
global u32 condition_stop() { if (terminate()) return 1; }
global u32 indirect(in label where) {
    goto (where);
finished:
    return 2;
unused_label:
    ;
}
global label dest = indirect::finished;
]=])
file(WRITE "${OUTPUT}/indirect_return.x" "${indirect_return}")
execute_process(COMMAND "${CC}" -Wreturn-type "${OUTPUT}/indirect_return.x"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 0 OR NOT "${out}${err}" STREQUAL "")
    message(FATAL_ERROR "indirect_return: unexpected frontend diagnostics\n${out}${err}")
endif()

expect_clean(known_paths [=[
global u32 arithmetic() { if (2 + 2 == 4) return 7; }
global u32 picks() { switch (1) { case 1: return 3; default: break; } }
global u32 negative() { switch (-1i8) { case -1: return 2; } }
global u32 spins() { while (!0) {} }
global u32 boolean(in bool b) { switch (b) { case 0: return 1; case 1: return 2; } }
]=] -Wreturn-type)

# Promotions leave valid source for later checks. A failed command publishes no output.
set(stages [=[
#warning boundary
global u8 narrow(in u32 n) {
    u32 spare;
    return n;
}
$::eval($::io::write("-", "ran-item"));
$::eval($::io::write("marker", "ran-item"));
]=])
set(marker "${OUTPUT}/stage-marker")
expect_error(stages "${stages}" "stages.x:1:1: error: #warning boundary \\[-Werror=cpp\\]"
    -Wall -Wconversion -Werror -o "marker=${marker}")
foreach(diagnostic
        "stages.x:3:9: error: unused variable 'spare' \\[-Werror=unused-variable\\]"
        "stages.x:4:12: error: conversion from 'u32' to 'u8' may change value \\[-Werror=conversion\\]")
    if(NOT err MATCHES "${diagnostic}")
        message(FATAL_ERROR "stages: missing '${diagnostic}'\n${err}")
    endif()
endforeach()
string(REGEX MATCHALL ": error:" reports "${err}")
list(LENGTH reports total)
if(NOT total EQUAL 3 OR err MATCHES "ran-item" OR EXISTS "${marker}" OR EXISTS "${OUTPUT}/stages.s")
    message(FATAL_ERROR "stages: expected three promotions and no output\n${err}")
endif()
expect_error(stages_one "${stages}" "stages_one.x:3:9: error: unused variable" -Werror=unused-variable
    -Wconversion -o "marker=${marker}")
if(NOT err MATCHES "stages_one.x:4:12: warning: conversion" OR err MATCHES "ran-item" OR EXISTS "${marker}")
    message(FATAL_ERROR "stages_one: continue past a selective promotion\n${err}")
endif()
expect_error(stages_invalid "#error invalid\n${stages}" "stages_invalid.x:1:1: error: #error invalid"
    -Wall -Wconversion -Werror -o "marker=${marker}")
if(err MATCHES "unused variable|conversion from|ran-item" OR EXISTS "${marker}")
    message(FATAL_ERROR "stages_invalid: a preprocessing error reached analysis\n${err}")
endif()
set(invalid_body [=[
global u8 narrow(in u32 n) {
    u32 spare;
    [[fallthrough]];
    return n;
}
]=])
expect_error(stages_invalid_body "${invalid_body}"
    "stages_invalid_body.x:3:7: error: a fallthrough statement must precede" -Wall -Wconversion -Werror)
if(err MATCHES "conversion from" OR NOT err MATCHES "stages_invalid_body.x:2:9: error: unused variable")
    message(FATAL_ERROR "stages_invalid_body: expected the source checks only\n${err}")
endif()

# File-scope effects and lowering are checked in normal order after a promotion.
# Reuse one filename to compare the entire diagnostic stream, including notes.
set(flow [=[
global u32 choose(in bool take) {
    u32 spare;
    u32 value;
    if (take) value = 2;
    return value;
}
$::eval($::io::write("-", "evaluated"));
$::eval($::io::write("marker", "evaluated"));
]=])
compile(flow "${flow}" -Wall -o "marker=${marker}")
if(NOT status EQUAL 0 OR NOT err MATCHES "evaluated" OR NOT EXISTS "${marker}")
    message(FATAL_ERROR "flow: valid input failed\n${err}")
endif()
string(REPLACE "evaluated" "" ordinary "${err}")
file(REMOVE "${marker}" "${OUTPUT}/flow.s")
foreach(flags "-Werror" "-Werror=unused-variable" "-Werror=maybe-uninitialized"
              "-Werror;-Wno-error=maybe-uninitialized" "-Werror;-Wfatal-errors;-Wno-fatal-errors")
    compile(flow "${flow}" -Wall ${flags} -j4 -MMD -MF "${OUTPUT}/flow.d" -o "marker=${marker}")
    if(NOT status EQUAL 1 OR EXISTS "${marker}" OR EXISTS "${OUTPUT}/flow.s" OR EXISTS "${OUTPUT}/flow.d")
        message(FATAL_ERROR "flow ${flags}: expected failure without output\n${err}")
    endif()
    string(REPLACE ": error:" ": warning:" normalized "${err}")
    string(REPLACE "[-Werror=" "[-W" normalized "${normalized}")
    string(REPLACE "cc: note: all warnings being treated as errors\n" "" normalized "${normalized}")
    if(NOT normalized STREQUAL ordinary OR NOT err MATCHES "may be used uninitialized")
        message(FATAL_ERROR "flow ${flags}: diagnostic order or output differs\n${err}\nexpected\n${ordinary}")
    endif()
endforeach()

expect_error(flow_fatal "${flow}" "error: unused variable" -Wall -Werror -Wfatal-errors)
if(err MATCHES "may be used uninitialized|evaluated|not declared")
    message(FATAL_ERROR "flow_fatal: continued beyond first error\n${err}")
endif()
expect_error(flow_fatal_late "${flow}" "may be used uninitialized" -Wall
    -Werror=maybe-uninitialized -Wfatal-errors -o "marker=${marker}")
if(NOT err MATCHES "warning: unused variable" OR err MATCHES "evaluated" OR EXISTS "${marker}")
    message(FATAL_ERROR "flow_fatal_late: warnings before the first error\n${err}")
endif()
string(REPLACE "\"marker\"" "\"undeclared\"" bad_item "${flow}")
expect_error(flow_bad_item "${bad_item}" "output 'undeclared' is not declared" -Wall -Werror)
if(NOT err MATCHES "error: unused variable" OR err MATCHES "may be used uninitialized|^evaluated")
    message(FATAL_ERROR "flow_bad_item: a real evaluation error must stop lowering\n${err}")
endif()

# --- Explicit casts ---

set(pointer_casts [=[
typedef void (*callback)();
global u64 store(in u8 *object, in callback fn) {
    return (u64)object ^ (u64)fn;
}
global u8 *address(in u32 bits) { return (u8 *)bits; }
global callback recover(in u64 bits) { return (callback)bits; }
global u8 *device = (u8 *)4096;
]=])
expect_clean(pointer_casts_default "${pointer_casts}")
expect_clean(pointer_casts_groups "${pointer_casts}" -Wall -Wextra)
expect(pointer_to_int "${pointer_casts}"
    "pointer_to_int.x:3:12: warning: cast from pointer to integer 'u64'.*uptr.*iptr.*\\[-Wpointer-to-int-cast\\]"
    -Wpointer-to-int-cast)
expect_count(pointer_to_int 2)
expect(int_to_pointer "${pointer_casts}"
    "int_to_pointer.x:5:[0-9]+: warning: cast from integer 'u32'.*uptr.*iptr.*\\[-Wint-to-pointer-cast\\]"
    -Wint-to-pointer-cast)
expect_count(int_to_pointer 3)
set(warning_target -mprofile=vr4300-o32)
expect(equal_width_casts [=[
typedef void (*callback)();
global u32 store(in callback fn) { return (u32)fn; }
global callback recover(in u32 bits) { return (callback)bits; }
]=] "equal_width_casts.x:2:[0-9]+: warning: cast from pointer to integer 'u32'"
    -Wpointer-to-int-cast -Wint-to-pointer-cast)
if(NOT err MATCHES "equal_width_casts.x:3:[0-9]+: warning: cast from integer 'u32'")
    message(FATAL_ERROR "equal_width_casts: missing integer-to-pointer warning\n${err}")
endif()
expect_count(equal_width_casts 2)
unset(warning_target)
foreach(warning pointer-to-int-cast int-to-pointer-cast)
    expect_error(${warning}_error "${pointer_casts}" "error: .*\\[-Werror=${warning}\\]"
        -Werror=${warning})
    expect(${warning}_no_error "${pointer_casts}" "warning: .*\\[-W${warning}\\]"
        -W${warning} -Werror -Wno-error=${warning})
    expect_clean(${warning}_disabled "${pointer_casts}" -W${warning} -Wno-${warning})
endforeach()

expect_clean(portable_casts [=[
typedef void (*callback)();
typedef uptr address_bits;
static i32 zero() { return 0; }
global u8 *empty = (u8 *)(7 - 7);
global callback empty_callback = (callback)zero();
global u8 *device = (u8 *)4096uptr;
global address_bits store(in u8 *object) { return (address_bits)object; }
global iptr store_fn(in callback fn) { return (iptr)fn; }
global callback load(in address_bits bits) { return (callback)bits; }
global u8 *load_signed(in iptr bits) { return (u8 *)bits; }
global callback clear() { return (callback)(5 - 5); }
global u8 *clear_helper() { return (u8 *)zero(); }
global u8 *implicit_null() { return 0; }
global bool pointer_test(in u8 *p) { return p; }
]=] -Werror=pointer-to-int-cast -Werror=int-to-pointer-cast)
expect(runtime_zero [=[
global u8 *f() { u32 zero = 0; return (u8 *)zero; }
]=] "warning: .*\\[-Wint-to-pointer-cast\\]" -Wint-to-pointer-cast)

set(function_casts [=[
typedef void (*carrier)();
typedef i32 (*callback)(in i32);
typedef void (*different_result)(in i32);
typedef i32 (*different_parameter)(in u32);
typedef i32 (*different_mode)(out i32);
typedef i32 (*variadic)(in i32, ...);
typedef i32 (*sysv)(in i32) [[abi("sysv_abi")]];
typedef i32 (*win64)(in i32) [[abi("ms_abi")]];
typedef i32 (*win64_alias)(in i32) [[abi("ms")]];
typedef i32 (*manual_parameter)(in i32 "r10");
typedef i32 (*manual_result)(in i32) -> "r10";
typedef i32 (*extra_clobber)(in i32) [[clobber("r10")]];
global different_result result(in callback p) { return (different_result)p; }
global different_parameter parameter(in callback p) { return (different_parameter)p; }
global different_mode mode(in callback p) { return (different_mode)p; }
global variadic varargs(in callback p) { return (variadic)p; }
global win64 abi(in sysv p) { return (win64)p; }
global manual_parameter endpoint(in callback p) { return (manual_parameter)p; }
global manual_result result_location(in callback p) { return (manual_result)p; }
global extra_clobber clobber(in callback p) { return (extra_clobber)p; }
global callback from_carrier(in carrier p) { return (callback)p; }
global carrier erase_variadic(in variadic p) { return (carrier)p; }
global carrier erase_manual(in manual_parameter p) { return (carrier)p; }
global carrier erase_abi(in sysv p) { return (carrier)p; }
global carrier erase(in callback p) { return (carrier)p; }
global win64_alias same_abi(in win64 p) { return (win64_alias)p; }
global callback same(in callback p) { return (callback)p; }
global u8 *object(in void *p) { return (u8 *)p; }
static void no_result() {}
typedef i32 (*reader)();
global i32 read_result() { return ((reader)no_result)(); }
]=])
expect_clean(function_casts_default "${function_casts}" -Wall)
expect_clean(function_casts_disabled "${function_casts}" -Wno-cast-function-type -Wextra)
expect(function_casts "${function_casts}"
    "function_casts.x:13:[0-9]+: warning: cast between incompatible function pointer types .*\\[-Wcast-function-type\\]"
    -Wextra)
expect_count(function_casts 13)
expect_error(function_casts_error "${function_casts}" "error: .*\\[-Werror=cast-function-type\\]"
    -Werror=cast-function-type)

expect(expanded_casts [=[
#define STORE(value) ((u64)(value))
#define LOAD(value) ((u8 *)(value))
#define RECAST(value) ((other)(value))
typedef i32 (*callback)(in i32);
typedef i32 (*other)(in u32);
static To recast<To, From>(in From value) { return (To)value; }
global u64 store(in u8 *p) { return STORE(p) ^ recast<u64>(p); }
global u8 *load(in u64 bits) { return LOAD(bits) == 0 ? 0 : recast<u8 *>(bits); }
global other convert(in callback p) { return RECAST(p) == 0 ? 0 : recast<other>(p); }
]=] "expanded_casts.x:6:[0-9]+: warning: cast"
    -Wpointer-to-int-cast -Wint-to-pointer-cast -Wcast-function-type)
expect_count(expanded_casts 6)
set(line 7)
foreach(warning pointer-to-int-cast int-to-pointer-cast cast-function-type)
    set(report "[0-9]+: warning: [^\n]*\\[-W${warning}\\]")
    if(NOT err MATCHES "expanded_casts.x:6:${report}" OR NOT err MATCHES "expanded_casts.x:${line}:${report}")
        message(FATAL_ERROR "expanded_casts: missing -W${warning} at the generic cast or macro invocation\n${err}")
    endif()
    math(EXPR line "${line} + 1")
endforeach()

expect(required_casts [=[
typedef i32 (*first)(in i32);
typedef void (*second)(in i32);
enum shape {
    from_address = sizeof((u8 *)4096),
    from_null = sizeof((first)0),
    recast = sizeof((second)(first)0),
};
$::eval((void)sizeof((u64)(u8 *)0));
global i32 count() { return from_address + from_null + recast; }
]=] "required_casts.x:4:[0-9]+: warning: cast from integer 'i32'"
    -Wpointer-to-int-cast -Wint-to-pointer-cast -Wcast-function-type)
expect_count(required_casts 3)
if(NOT err MATCHES "required_casts.x:6:[0-9]+: warning: cast between incompatible function pointer types" OR
   NOT err MATCHES "required_casts.x:8:[0-9]+: warning: cast from pointer to integer 'u64'")
    message(FATAL_ERROR "required_casts: missing a warning in a required expression\n${err}")
endif()

expect(type_bound_casts [=[
typedef u8 bytes[sizeof((u8 *)4096)];
typedef u8 null_bytes[sizeof((u8 *)(3 - 3))];
global bytes values;
global null_bytes zeros;
]=] "type_bound_casts.x:1:[0-9]+: warning: cast from integer 'i32'" -Wint-to-pointer-cast)
expect_count(type_bound_casts 1)
