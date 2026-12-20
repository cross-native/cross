# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

file(MAKE_DIRECTORY "${OUTPUT}")
set(directory "${OUTPUT}")
set(SOURCE "${directory}/absolute.x")
file(WRITE "${SOURCE}" [=[
#define ROOT_RATE 4
#define cluster::ROOT_RATE 8
#define cluster::ONLY_LOCAL 1
#define parts::INPUT 3
#define cluster::parts::INPUT 9
typedef u32 Count;
struct Packet { u32 value; };
struct Box<T> { T value; };
union Storage { u32 value; };
enum Kind { Plain = 2 };
i32 global_read(i32 n) { return n + 1; }
global const i32 amount = 6;
namespace parts {
    i32 read(i32 n) { return n + 2; }
    typedef u32 Count;
    [[macro]] static $::meta::tokens assemble(in $::meta::tokens input) { return input; }
}
[[macro]] static $::meta::tokens copy_tokens(in $::meta::tokens input) { return input; }
namespace cluster::parts {
    i32 read(i32 n) { return n + 3; }
    typedef u64 Count;
}
namespace imported {
    i32 global_read(i32 n) { return n + 12; }
    i32 amount = 0;
}
namespace cluster {
    using imported;
    typedef u64 Count;
    struct Packet { u64 value; };
    struct Box<T> { T other; };
    global struct ::Box<T> pack<T>(T value) {
        struct ::Box<T> result = { value };
        return result;
    }
    union Storage { u64 value; };
    enum Kind { Plain = 4 };
    i32 global_read(i32 n) { return n + 4; }
    [[macro]] static $::meta::tokens copy_tokens(in $::meta::tokens input) {
        return $::quote { 99 };
    }
    #if !defined(::ROOT_RATE) || ROOT_RATE != 8 || ::ROOT_RATE != 4
    #error incorrect rooted macro lookup
    #endif
    #require ONLY_LOCAL == 1 && ::ONLY_LOCAL == 0 && :: missing :: feature == 0
    #ifdef ::parts :: INPUT
    #else
    #error rooted qualified macro not found
    #endif
    global i32 rooted(i32 amount) {
        typedef u8 Count;
        struct Packet { u8 value; };
        ::Count n = (::Count)amount;
        struct ::Packet packet = { 1 };
        union ::Storage storage = { 1 };
        enum ::Kind k = ::Plain;
        ::parts::Count x = n;
        return ::copy_tokens!(n) + ::global_read(x) + global_read(x) +
            parts ::read(x) + ::parts::read(x) + ::amount +
            (packet.value ? k : ::Plain) + storage.value +
            ::ROOT_RATE + ROOT_RATE + ::parts::INPUT + parts :: INPUT +
            (i32)sizeof(::Count) + (i32)sizeof(parts::Count) +
            (i32)sizeof(struct ::Packet) + (i32)sizeof(struct Packet);
    }
    global i32 ternary(i32 condition) { return condition ? ROOT_RATE : ::ROOT_RATE; }
    global i32 rooted_macro(void) { return::ROOT_RATE; }
    global i32 wrapped_macro(void) {
        return parts

            ::INPUT + ::parts::
            INPUT;
    }
    global i32 macro_source_line(void) {
        return parts
            ::INPUT + ($::source::line -
            $::source::line);
    }
}
#undef ::ROOT_RATE
#require !defined(::ROOT_RATE) && defined(cluster::ROOT_RATE)
global i32 composed(void) { return parts copy_tokens!(:: assemble!(17)); }
$::static_assert(composed() == 17, "separator supplied by a procedural macro");
$::static_assert(cluster::rooted(2) == 70, "rooted binding");
$::static_assert(cluster::pack<i32>(20).value == 20, "rooted generic result tag");
$::static_assert(cluster::ternary(0) == 4, "colon followed by root");
$::static_assert(cluster::rooted_macro() == 4, "keyword followed by root");
$::static_assert(cluster::wrapped_macro() == 12, "line breaks in qualified macro uses");
$::static_assert(cluster::macro_source_line() == 8, "source line after a wrapped name");
$::static_assert($::language::version > 0, "builtin root");
global i32 entry(void) { return cluster::rooted(2); }
]=])
if(TEST_ARCH STREQUAL "x86_64")
    foreach(tool CC CPP)
        execute_process(COMMAND "${${tool}}" -E "${SOURCE}" -o "${directory}/${tool}.x"
            RESULT_VARIABLE status ERROR_VARIABLE err)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "${tool}: ${err}")
        endif()
    endforeach()
    file(READ "${directory}/CC.x" cc)
    file(READ "${directory}/CPP.x" cpp)
    if(NOT cc STREQUAL cpp)
        message(FATAL_ERROR "standalone and integrated preprocessing disagree")
    endif()
endif()
set(targets_x86_64 -target=x86_64-unknown-linux-gnu)
set(targets_aarch64 -target=aarch64-unknown-linux-gnu)
set(targets_mips -mprofile=vr4300-o32)
foreach(target IN LISTS targets_${TEST_ARCH})
    string(MAKE_C_IDENTIFIER "${target}" name)
    execute_process(COMMAND "${CC}" "${target}" -S "${SOURCE}" -o "${directory}/${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${target}: ${err}")
    endif()
endforeach()
if(NOT TEST_ARCH STREQUAL "x86_64")
    return()
endif()

function(reject name message source)
    file(WRITE "${directory}/${name}.x" "${source}")
    execute_process(COMMAND "${CC}" -S "${directory}/${name}.x" -o "${directory}/${name}.s"
        RESULT_VARIABLE status ERROR_VARIABLE err)
    if(NOT status EQUAL 1 OR NOT err MATCHES "${name}\\.x:[0-9]+:[0-9]+: error: [^\n]*${message}")
        message(FATAL_ERROR "${name}: expected '${message}'\n${err}")
    endif()
endfunction()
reject(imports "unresolved name '::value'" [=[
namespace helpers { i32 value; }
using helpers;
i32 read(void) { return ::value; }
]=])
reject(partial "unresolved name '::sub::value'" [=[
namespace parent::sub { i32 value; }
namespace parent { i32 read(void) { return ::sub::value; } }
]=])
reject(alias_not_global "expected Cross type" [=[
namespace only { typedef i32 Size; }
using only;
i32 read(::Size value) { return value; }
]=])
reject(tag_not_global "unknown record type '::Packet'" [=[
namespace only { struct Packet { i32 value; }; }
using only;
i32 read(struct ::Packet *packet) { return packet->value; }
]=])
reject(no_space "expected" [=[i32 a, b; i32 read(i32 c) { return c ? a:::b; }]=])
reject(rooted_declarator "declarator name cannot begin with '::'" "i32 ::name;")
reject(rooted_tag "tag declaration name cannot begin with '::'" "struct ::Tag { i32 x; };")
reject(rooted_macro "define requires a non-builtin macro name" "#define ::ROOT 1\n")
set(ENTRY entry)
set(EXPECTED 70)
set(OUTPUT "${directory}/execute")
set(CC_FLAGS -O2 -fno-eval-calls)
include("${CMAKE_CURRENT_LIST_DIR}/../support/run_native.cmake")
