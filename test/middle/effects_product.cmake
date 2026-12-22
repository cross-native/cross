# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")

function(compile name source)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -O2 -S ${ARGN}
        "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${name} failed\n${out}${err}")
    endif()
    file(READ "${OUTPUT}/${name}.s" result)
    set(asm "${result}" PARENT_SCOPE)
endfunction()

function(check_count pattern expected)
    string(REGEX MATCHALL "${pattern}" matches "${asm}")
    list(LENGTH matches n)
    if(NOT n EQUAL expected)
        message(FATAL_ERROR "${pattern} matched ${n} times, expected ${expected}\n${asm}")
    endif()
endfunction()

# Exercise each read/write combination. Only a read can keep a store
# that is overwritten after the call. Only a write can require a reload.
set(index 0)
foreach(read "" "reads" "reads(arguments)" "reads(inaccessible)" "reads(arguments, inaccessible)")
    foreach(write "" "writes(arguments)" "writes(inaccessible)" "writes(arguments, inaccessible)")
        math(EXPR index "${index}+1")
        if(read AND write)
            set(form "${read}, ${write}")
        elseif(read OR write)
            set(form "${read}${write}")
        else()
            set(form none)
        endif()
        compile(product${index} "
            [[effects(${form})]] i32 action(i32 *p);
            global i32 x, y, z;
            global i32 reuse(i32 flag) {
                i32 a = action(&y);
                if (flag) x = 1;
                i32 b = action(&y);
                action(&y);
                return a + b;
            }
            global i32 stores() {
                x = 2222;
                y = 3333;
                i32 k = action(&y);
                x = 4444;
                y = 5555;
                return k;
            }
            global i32 loads() {
                z = 7777;
                i32 k = action(&z);
                return k + z;
            }")
        if(write)
            check_count("(call|jmp)[ \t]+action" 5)
        elseif(read STREQUAL "reads")
            check_count("(call|jmp)[ \t]+action" 4)
        else()
            check_count("(call|jmp)[ \t]+action" 3)
        endif()
        if(read STREQUAL "reads")
            check_count("2222" 1)
        else()
            check_count("2222" 0)
        endif()
        if(read STREQUAL "reads" OR read MATCHES "arguments")
            check_count("3333" 1)
        else()
            check_count("3333" 0)
        endif()
        check_count("[$]z," 1)
        if(write MATCHES "arguments")
            check_count("z\\(%rip\\)" 2)
        else()
            check_count("z\\(%rip\\)" 1)
        endif()
    endforeach()
endforeach()

set(paths [=[
global i32 x, y;
[[effects(reads(arguments))]] i32 inspect(i32 *p);
[[effects(writes(arguments))]] void put(i32 *p);
[[effects(reads, writes(arguments))]] void format(i32 tag, ...);
[[effects(reads(inaccessible))]] i32 state(i32 k);
[[effects(writes(inaccessible))]] void step();
[[effects(reads)]] i32 any();
[[effects(none)]] i32 pure(i32 x);
void opaque();
global i32 disjoint(i32 flag) {
    i32 a = inspect(&x);
    if (flag) put(&y);
    else step();
    return a + inspect(&x);
}
global i32 aliases(i32 flag) {
    i32 a = inspect(&x);
    if (flag) format(7, &x);
    return a + inspect(&x);
}
global i32 saved(i32 flag) {
    i32 a = state(11);
    if (flag) put(&x);
    return a + state(11);
}
global i32 invalidated(i32 flag) {
    i32 a = state(11);
    i32 b = any();
    if (flag) step();
    return a + state(11) + b + any();
}
global i32 unknown(i32 flag) {
    i32 a = pure(42);
    i32 b = state(8);
    if (flag) opaque();
    return a + pure(42) + b + state(8);
}
]=])
compile(paths "${paths}")
check_count("(call|jmp)[ \t]+inspect" 3)
check_count("(call|jmp)[ \t]+state" 5)
check_count("(call|jmp)[ \t]+any" 2)
check_count("(call|jmp)[ \t]+pure" 1)
foreach(flag tree-fre ipa-pure-const)
    compile("no-${flag}" "${paths}" "-fno-${flag}")
    check_count("(call|jmp)[ \t]+inspect" 4)
    check_count("(call|jmp)[ \t]+state" 6)
    check_count("(call|jmp)[ \t]+pure" 2)
endforeach()

compile(nested [=[
[[effects(none)]] i32 inner(i32 x);
[[effects(reads)]] i32 outer(i32 x);
global i32 nested(i32 x) {
    i32 a = outer(inner(x));
    if (x) return a + outer(inner(x));
    return a;
}
]=])
check_count("(call|jmp)[ \t]+inner" 1)
check_count("(call|jmp)[ \t]+outer" 1)

compile(motion [=[
global i32 x, y;
i32 consume(i32 *p);
[[effects(writes(arguments))]] i32 fill(i32 *p);
[[effects(reads, writes(arguments))]] i32 update(i32 *p);
[[effects(reads(inaccessible), writes(inaccessible))]] i32 next();
global i32 sink(i32 n) {
    i32 pending = 1234;
    i32 v = fill(&y) + next();
    if (v) return consume(&pending);
    return n;
}
global i32 disjoint_load() {
    x = 2345;
    update(&y);
    return x;
}
]=])
if(NOT asm MATCHES "call[ \t]+fill.*call[ \t]+next.*1234.*call[ \t]+consume")
    message(FATAL_ERROR "expected store on the consuming arm\n${asm}")
endif()
check_count("x\\(%rip\\)" 1)

# Recursion can expose a local static both through an argument and as
# inaccessible state. Neither direction lets two reads share a result.
compile(local_static [=[
[[effects(reads(arguments))]] i32 inspect(i32 *p);
[[effects(writes(arguments))]] void put(i32 *p);
[[effects(reads(inaccessible))]] i32 peek();
[[effects(writes(inaccessible))]] void step();
global i32 read_argument() {
    static i32 x;
    i32 a = inspect(&x);
    step();
    return a + inspect(&x);
}
global i32 read_state() {
    static i32 x;
    i32 a = peek();
    put(&x);
    return a + peek();
}
global i32 overwrite() {
    static i32 x;
    x = 1234;
    i32 a = peek();
    x = 5678;
    return a + inspect(&x);
}
]=])
check_count("(call|jmp)[ \t]+inspect" 3)
check_count("(call|jmp)[ \t]+peek" 3)
check_count("1234" 1)
