# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")
function(compile case source expected)
    file(WRITE "${OUTPUT}/${case}.x" "${source}")
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -O2 -S
        "${OUTPUT}/${case}.x" -o "${OUTPUT}/${case}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(expected STREQUAL "")
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "${case} failed\n${out}${err}")
        endif()
    elseif(status EQUAL 0 OR NOT err MATCHES "${expected}")
        message(FATAL_ERROR "${case} expected '${expected}'\n${out}${err}")
    endif()
endfunction()

compile(conflict "[[effects(none)]] i32 f(); [[effects(reads)]] i32 f();" "disagree on effects")
compile(missing "i32 f(); [[effects(none)]] i32 f();" "disagree on effects")
compile(empty "[[effects()]] void f();" "effects requires")
compile(split "[[effects(n o n e)]] i32 f();" "effects requires")
compile(tail "[[effects(none,)]] i32 f();" "effects requires")
compile(write "[[effects(writes)]] void f();" "effects requires")
foreach(form "none, writes(arguments)" "reads, reads(arguments)" "writes(arguments), reads"
             "writes(arguments), writes(inaccessible)" "reads()" "reads(arguments,)"
             "reads(arguments, arguments)" "writes(inaccessible, arguments)" "writes(other)")
    compile(invalid "[[effects(${form})]] void f();" "effects requires")
endforeach()
compile(disagree "[[effects(reads, writes(arguments))]] void f(); [[effects(writes(arguments))]] void f();" "disagree on effects")
compile(hidden "[[effects(reads(inaccessible))]] void f(); [[effects(reads)]] void f();" "disagree on effects")
compile(no_read "[[effects(writes(arguments))]] global i32 f(i32 *p) { return *p; }" "memory read")
compile(not_private "[[effects(writes(inaccessible))]] global void f(i32 *p) { *p = 1; }" "memory write")
compile(named "i32 a; [[effects(reads(inaccessible))]] global i32 f() { return a; }" "memory read")
compile(global_write "i32 a; [[effects(reads, writes(arguments, inaccessible))]] global void f() { a = 1; }" "memory write")
compile(bad "[[effects(reads, writes)]] void f();" "effects requires")
compile(duplicate "[[effects(none), effects(none)]] void f();" "duplicate function attribute")
compile(object "[[effects(none)]] i32 value;" "valid only on a function")
compile(twice "[[returns_twice, effects(none)]] void f();" "normal return")
compile(read "i32 a; [[effects(none)]] global i32 f() { return a; }" "memory read")
compile(store "i32 a; [[effects(reads)]] global void f() { a = 1; }" "memory write")
compile(pointer "[[effects(reads(arguments))]] global void f(i32 *p) { *p = 1; }" "memory write")
compile(vol "volatile i32 a; [[effects(reads)]] global i32 f() { return a; }" "volatile or atomic")
compile(no_expander "[[expand(missing)]] i32 f();" "call expander")
compile(signature "static i32 g() { return 1; } [[expand(g)]] i32 f();" "call expander")
compile(type [=[
static $::meta::tokens change($::meta::call site) { return $::quote { 7u64 }; }
[[expand(change)]] i32 f();
global i32 test() { return f(); }
]=] "different result type")
compile(trailing [=[
static $::meta::tokens change($::meta::call site) { return $::quote { 7 4 }; }
[[expand(change)]] i32 f();
global i32 test() { return f(); }
]=] "one expression")
compile(constant [=[
static $::meta::tokens change($::meta::call site) {
    if ($::meta::argument_integer(site, 0) == 3 && $::meta::argument_float(site, 1) == 2.5)
        return $::quote { 19 };
    return $::quote {};
}
[[expand(change)]] i32 f(u8 x, f64 y);
$::static_assert(f(1+2, 2.5) == 19, "constant expansion");
]=] "")
compile(code [=[
[[effects(none)]] i32 compute(i32 x);
[[effects(reads)]] i32 observe(i32 x);
[[effects(reads(arguments))]] i32 inspect(i32 *p);
[[effects(reads(arguments), writes(arguments))]] void change(i32 *p);
global i32 a;
global i32 b;
global i32 share(i32 x, i32 *p) {
    return compute(x) + compute(x) + observe(x) + observe(x) + inspect(p) + inspect(p);
}
global void discard(i32 *p) {
    compute(3);
    observe(4);
    inspect(p);
    change(p);
}
global i32 preserve() {
    a = 1111;
    b = 1234;
    change(&b);
    return a;
}
global i32 move() {
    a = 2222;
    i32 x = inspect(&b);
    a = 3333;
    return x;
}
global i32 order(u32 a, u32 b) { return (a == b ? 0 : (a < b ? -1 : 1)) == 0; }
]=] "")
file(READ "${OUTPUT}/code.s" asm)
foreach(item compute observe inspect change)
    string(REGEX MATCHALL "(call|jmp)[ \t]+${item}" refs "${asm}")
    list(LENGTH refs n)
    if(item MATCHES "inspect|change")
        set(want 2)
    else()
        set(want 1)
    endif()
    if(NOT n EQUAL want)
        message(FATAL_ERROR "${item} has ${n} calls, expected ${want}\n${asm}")
    endif()
endforeach()
if(asm MATCHES "2222")
    message(FATAL_ERROR "overwritten store remained across disjoint call\n${asm}")
endif()
if(NOT asm MATCHES "3333" OR asm MATCHES "cmov")
    message(FATAL_ERROR "expected one final store and no sign selection\n${asm}")
endif()
string(REGEX MATCHALL "a\\(%rip\\)" accesses "${asm}")
list(LENGTH accesses count)
if(NOT count EQUAL 2)
    message(FATAL_ERROR "expected two writes and no reloads of a\n${asm}")
endif()

compile(invalidation [=[
[[effects(none)]] i32 immutable(i32 n);
[[effects(reads)]] i32 arbitrary(i32 n);
[[effects(reads(arguments))]] i32 through(i32 *p);
[[effects(reads(arguments), writes(arguments))]] void modify(i32 *p);
global i32 x, y;
global i32 separate() {
    i32 a = through(&x);
    y = 1;
    return a + through(&x);
}
global i32 read_any() {
    i32 a = arbitrary(7);
    y = 2;
    return a + arbitrary(7);
}
global i32 independent() {
    i32 a = immutable(7);
    modify(&y);
    return a + immutable(7);
}
global i32 aliasing(i32 *p) {
    i32 a = through(p);
    *p = 2;
    return a + through(p);
}
]=] "")
file(READ "${OUTPUT}/invalidation.s" asm)
foreach(item immutable arbitrary through)
    string(REGEX MATCHALL "(call|jmp)[ \t]+${item}" refs "${asm}")
    list(LENGTH refs n)
    if((item STREQUAL "immutable" AND NOT n EQUAL 1) OR
       (item STREQUAL "arbitrary" AND NOT n EQUAL 2) OR
       (item STREQUAL "through" AND NOT n EQUAL 3))
        message(FATAL_ERROR "wrong invalidation for ${item}\n${asm}")
    endif()
endforeach()

compile(indexed "[[effects(reads)]] global void f(i32 *p) { p[4] = 9; }" "memory write")
compile(forever "[[effects(none)]] global void f() { while (1) {} }" "no normal return")
compile(private [=[
[[effects(none)]] global i32 valid(i32 *p) {
    if (0) *p = 1;
    i32 a = 7;
    p = &a;
    *p += 3;
    return *p;
}
]=] "")
compile(nested [=[
static $::meta::tokens inner($::meta::call site) { return $::quote { 37 }; }
[[expand(inner)]] i32 first();
static $::meta::tokens outer($::meta::call site) { return $::quote { first() + 5 }; }
[[expand(outer)]] i32 second();
$::static_assert(second() == 42, "nested expansion");
]=] "")
compile(sink [=[
global i32 b;
[[effects(reads(arguments))]] i32 inspect(i32 *p);
i32 consume(i32 *p);
global i32 sink(i32 y) {
    i32 a = 3333;
    i32 k = inspect(&b);
    if (k) return consume(&a);
    return y;
}
]=] "")
file(READ "${OUTPUT}/sink.s" asm)
if(NOT asm MATCHES "call[ \t]+inspect.*3333.*call[ \t]+consume")
    message(FATAL_ERROR "expected store to move past inspect to the consuming arm\n${asm}")
endif()

# The caller can see a declaration without the expander in a different unit.
file(WRITE "${OUTPUT}/decl.x" [=[
static i32 hidden = 33;
static $::meta::tokens give($::meta::call s) { return $::quote { hidden }; }
[[expand(give)]] i32 helper();
]=])
file(WRITE "${OUTPUT}/use.x" [=[
static i32 hidden = 77;
i32 helper();
[[used]] global i32 test_hygiene() { return helper(); }
]=])
execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -O2 -fwhole-program -S
    "${OUTPUT}/decl.x" "${OUTPUT}/use.x" -o "${OUTPUT}/scope.s"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "expansion in another unit failed\n${out}${err}")
endif()
file(READ "${OUTPUT}/scope.s" asm)
if(NOT asm MATCHES "\\.long[ \t]+33" OR asm MATCHES "\\.long[ \t]+77")
    message(FATAL_ERROR "quoted name lost its defining unit\n${asm}")
endif()
