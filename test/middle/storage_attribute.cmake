# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.20)

file(MAKE_DIRECTORY "${OUTPUT}")

function(check label source)
    set(path "${OUTPUT}/${label}.x")
    file(WRITE "${path}" "${source}")
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu
                    -S "${path}" -o "${OUTPUT}/${label}.s"
                    RESULT_VARIABLE status ERROR_VARIABLE stderr)
    if(ARGN)
        if(status EQUAL 0 OR NOT stderr MATCHES "${label}[.]x:[0-9]+:[0-9]+: error: ${ARGN}")
            message(FATAL_ERROR "${label} did not report '${ARGN}'\n${stderr}")
        endif()
    elseif(NOT status EQUAL 0)
        message(FATAL_ERROR "${label} failed\n${stderr}")
    endif()
endfunction()

check(declaration "[[storage]] u8 forward[8];"
    "attribute 'storage' requires an object definition")
check(declaration_before_definition "u8 later[8] [[storage]]; global u8 later[8];"
    "attribute 'storage' requires an object definition")
check(address "[[storage, address(4096)]] u8 placed[8];"
    "attribute 'storage' requires an object definition")
check(alias "[[storage, alias(\"target\")]] global u8 renamed[8]; global u8 target[8];"
    "attribute 'storage' requires an object definition")
check(function "global void f() [[storage]] {}"
    "attribute 'storage' is not valid on a function")
check(parameter "global void f(in i32 value [[storage]]) {}"
    "attribute 'storage' is not valid on a parameter")
check(typedef "typedef i32 word [[storage]];"
    "attribute 'storage' is not valid on a typedef")
check(qualifier "global i32 *[[storage]] ptr;"
    "attribute 'storage' is not valid as a type qualifier")
check(namespace "[[storage]] namespace space {}"
    "attribute 'storage' is not valid on a namespace")
check(record "struct record [[storage]] { i32 word; };"
    "attribute 'storage' is valid only on an object definition")
check(member "struct record { i32 word [[storage]]; };"
    "attribute 'storage' is valid only on an object definition")
check(statement "global void f() { [[storage]]; }"
    "attribute 'storage' is not valid on an empty statement")
check(arguments "[[storage(1)]] global u8 arena[8];"
    "storage does not take arguments")
check(local_arguments "global void f() { u8 arena[8] [[storage(1)]]; }"
    "storage does not take arguments")
check(empty_region "[[storage]] { void f(); u8 forward[8]; }"
    "attribute 'storage' of this region is valid for none of its declarations")

check(definitions [=[
struct item { i32 first; i32 second; };

[[storage]] {
    void forward();
    u8 bytes[8];
    u32 words[2] = {};
    [[alias("place")]] global u32 renamed[2];
}
global u32 place[2];

global i32 placed() {
    [[storage]] static u32 local_words[2];
    struct item *p = (struct item *)&local_words[0];
    *p = (struct item){ .first = 1, .second = 2 };
    return p->second;
}

[[eval_only]] static i32 evaluated() {
    [[storage]] u64 word;
    [[storage, aligned(4)]] u8 bytes[8] = {};
    struct item *p = (struct item *)&word;
    struct item *q = (struct item *)&bytes[0];
    *p = (struct item){ .first = 3, .second = 5 };
    *q = *p;
    return q->second;
}

$::static_assert(evaluated() == 5, "a record in translation-time storage");
]=])
