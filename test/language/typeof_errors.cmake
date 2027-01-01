# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

function(reject name expected source)
    file(WRITE "${OUTPUT}-${name}.x" "${source}\n")
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -S
        "${OUTPUT}-${name}.x" -o "${OUTPUT}-${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE err)
    if(NOT status EQUAL 1 OR NOT err MATCHES "${expected}")
        message(FATAL_ERROR "${name} expected ${expected}, got ${status}\n${err}")
    endif()
endfunction()

reject(field "typeof cannot be applied to a bit-field.*typeof.*or a cast" [=[
struct S { u32 f : 3; };
struct S s;
typedef typeof((s.f)) F;
]=])
reject(self "depends on its own declaration" "typeof(x) x;")
reject(local "unresolved name 'x'" "void f() { typeof(x) x; }")
reject(name "unresolved name 'missing'" "typedef typeof(1 + missing) T;")
reject(no_deduction "could not deduce generic type parameter" [=[
static T id<T>(typeof(T) x) { return x; }
global i32 f() { return id(1); }
]=])
reject(qualifier "const" "void f(const i32 x) { typeof(x) y = x; y = 1; }")
reject(restrict "restrict qualifier requires a pointer" "restrict typeof(1) x;")
reject(declarator "cannot declare an object" "typeof(i32 x) y;")
reject(gnu "expected" "__typeof__(i32) x;")
reject(unqual "expected" "typeof_unqual(i32) x;")
reject(runtime "runtime array bound" "void f(uptr n) { u8 a[n]; static typeof(a) b; }")
reject(runtimetype "runtime bound" "void f(uptr n) { typeof(u8[n++]) b; }")
reject(keyword "reserved keyword 'typeof'" "u32 typeof;")
reject(callcycle "depends on its own declaration" "typeof(f()) f();")
reject(assignment "unassigned" [=[
void g(out i32 x);
global void f(out i32 x) { typeof(g(x)) *p; }
]=])
reject(conflict "conflicts with" "typeof(1) x; i32 x();")
reject(signature_cycle "depends on its own declaration" "i32 f(typeof(f) p);")
