# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
set(x86_64 -target x86_64-unknown-linux-gnu)
set(aarch64 -target aarch64-none-elf)
set(mips -mprofile=vr4300-o32)
set(powerpc -target powerpc-none-eabi)
function(check name expected text)
    file(WRITE "${name}.x" "${text}\n")
    execute_process(COMMAND "${CC}" ${${TEST_ARCH}} -S -O2 -fbounds-trap
                    "${name}.x" ${ARGN} -o "${name}.s"
                    RESULT_VARIABLE status ERROR_VARIABLE error)
    if(expected)
        if(NOT status EQUAL 1 OR NOT error MATCHES "[.]x:[0-9]+:[0-9]+: error: ${expected}")
            message(FATAL_ERROR "${name}: ${status} ${error}")
        endif()
    elseif(NOT status EQUAL 0)
        message(FATAL_ERROR "${name}: ${error}")
    endif()
endfunction()
check(empty "section requires" [=[ [[section("")]] global i32 v; ]=])
check(wrong "link_name requires" [=[ [[link_name(2)]] global void f() {} ]=])
check(conflict "conflicting section" [=[
[[section(".a")]] i32 v;
[[section(".b")]] global i32 v;
]=])
check(repeated "conflicting link_name" [=[
[[link_name("one")]] global void f();
[[link_name("two")]] global void f() {}
]=])
check(pair "a function cannot be both" [=[
[[noinline]] static void f();
[[always_inline]] static void f() {}
]=])
check(temperature "a function cannot be both" [=[
[[hot]] global void f();
[[cold]] global void f() {}
]=])
file(WRITE prototypes.x [=[
[[section(".values")]] i32 value;
[[section(".code"), link_name("selected")]] global i32 f();
]=])
check(merged "" [=[
global i32 value;
global i32 f() { return value; }
[[retain, link_name("survivor")]] static void kept();
static void kept() {}
[[noinline, link_name("helper")]] static i32 increment(i32 x);
static i32 increment(i32 x) { return x + 1; }
global i32 call(i32 x) { return increment(x); }
]=] prototypes.x)
file(READ merged.s assembly)
foreach(needed ".values" ".code" "selected:" "survivor:" "helper:")
    string(FIND "${assembly}" "${needed}" index)
    if(index EQUAL -1)
        message(FATAL_ERROR "missing ${needed} in ${assembly}")
    endif()
endforeach()
check(storage "noinit object cannot have an initializer" [=[
[[noinit]] u32 v;
global u32 v = 5;
]=])
if(NOT TEST_ARCH STREQUAL "powerpc")
    check(tls "" [=[
[[thread_local]] i32 v;
global i32 v;
global i32 load() { return v; }
]=])
    file(READ tls.s tls)
    if(NOT tls MATCHES "[.]tbss")
        message(FATAL_ERROR "lost thread storage: ${tls}")
    endif()
endif()
set(body "global u32 lookup(u32 i) { u32 a[2] = {1, 2}; return a[i]; }")
check(inherited "" "[[no_sanitize(\"bounds\")]] global u32 lookup(u32 i);\n${body}")
check(explicit "" "[[no_sanitize(\"bounds\")]] ${body}")
check(instrumented "" "${body}")
file(READ inherited.s inherited)
file(READ explicit.s explicit)
file(READ instrumented.s instrumented)
if(NOT inherited STREQUAL explicit OR inherited STREQUAL instrumented)
    message(FATAL_ERROR "unexpected bounds instrumentation\n${inherited}\n${explicit}\n${instrumented}")
endif()

check(local_names "" [=[
[[used, link_name("localData")]] static i32 value = 7;
[[used, noinline, link_name("localFunc")]] static i32 read() { return value; }
global i32 callLocal() { return read(); }
]=])
file(READ local_names.s local_names)
foreach(symbol localData localFunc)
    if(NOT local_names MATCHES "${symbol}:" OR
       local_names MATCHES "[.](globl|global|weak)[ \t]+${symbol}([^a-zA-Z0-9_]|$)")
        message(FATAL_ERROR "expected local symbol ${symbol}\n${local_names}")
    endif()
endforeach()

# Each ordered pair used to reach a different namespace or link-name check.
function(conflict name first second)
    file(WRITE "${name}.x" "${first}\n${second}\n")
    execute_process(COMMAND "${CC}" ${${TEST_ARCH}} -S "${name}.x" -o "${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE error)
    if(NOT status EQUAL 1 OR NOT error MATCHES "[.]x:2:[0-9]+: error: (.*conflicts with|duplicate parameter name|incompatible redeclaration|duplicate definition)" OR
       NOT error MATCHES "[.]x:1:[0-9]+: note: the other declaration is here")
        message(FATAL_ERROR "${name}: missing declaration pair: ${error}")
    endif()
endfunction()
set(object "global i32 name;")
set(function "global i32 name();")
set(alias "typedef i32 name;")
set(enumerator "enum E { name };")
foreach(left object function alias enumerator)
    foreach(right object function alias enumerator)
        if(NOT left STREQUAL right)
            conflict(${left}_${right} "${${left}}" "${${right}}")
        endif()
    endforeach()
endforeach()
conflict(prototype "void f(u32 n," "u32 n);")
conflict(function_types "i32 f();" "u32 f();")
conflict(object_types "i32 value;" "u32 value;")
conflict(definitions "void f() {}" "void f() {}")
conflict(qualified "namespace n { typedef i32 name; }" "global i32 n::name;")
conflict(local_alias "global void f() { typedef i32 name;" "i32 name; }")
conflict(shadowed_alias "global void f() { typedef i32 name;" "{ typedef u32 name; } i32 name; }")
conflict(local_parameter "global void f(i32 name) {" "enum E { name }; }")
conflict(local_enumerator "global void f() { enum E { name };" "typedef i32 name; }")
check(tags "" "struct name { i32 name; }; typedef struct name name; global name value;")
file(WRITE other.x "static i32 name; global i32 read() { return name; }\n")
check(distinct_units "" "static i32 name() { return 3; } global i32 call_name() { return name(); }" other.x)

if(TEST_ARCH STREQUAL "aarch64")
    set(aarch64 -mprofile=switch)
    check(switch_tls "profile 'switch' does not support thread_local"
        "[[thread_local]] u32 unused;")
    check(switch_local_tls "profile 'switch' does not support thread_local"
        "global void f() { [[thread_local]] static u32 unused; }")
    file(WRITE tls.xm [=[
profile "board" { inherits = "switch"; tls_models = ["local-exec"]; }
profile "none" { inherits = "board"; tls_models = []; }
]=])
    set(aarch64 --model=tls.xm -mprofile=board)
    check(board_tls "" [=[
#if !$::has_feature($::feature::thread_local)
#error board has a thread pointer
#endif
[[thread_local]] global u32 counter;
global u32 read() { return counter; }
]=])
    check(board_disallowed "profile 'board' does not support TLS model 'initial-exec'"
        [=[ [[thread_local, tls_model("initial-exec")]] global u32 counter; ]=])
    set(aarch64 --model=tls.xm -mprofile=none)
    check(none_feature "" [=[
#if $::has_feature($::feature::thread_local)
#error no thread pointer
#endif
global u32 counter;
]=])
    check(none_tls "profile 'none' does not support thread_local" "[[thread_local]] global u32 counter;")
endif()
