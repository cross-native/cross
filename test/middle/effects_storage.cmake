# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20)
file(MAKE_DIRECTORY "${OUTPUT}")

function(check name source)
    file(WRITE "${OUTPUT}/${name}.x" "${source}")
    execute_process(COMMAND "${CC}" -target x86_64-unknown-linux-gnu -O0 -fno-eval-calls -S
        "${OUTPUT}/${name}.x" -o "${OUTPUT}/${name}.s"
        RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
    string(REGEX MATCHALL "error: [^\r\n]+" errors "${err}")
    set(expected "")
    foreach(message IN LISTS ARGN)
        list(APPEND expected "error: ${message}")
    endforeach()
    if(NOT "${errors}" STREQUAL "${expected}" OR (expected AND status EQUAL 0)
       OR (NOT expected AND NOT status EQUAL 0))
        message(FATAL_ERROR "${name} expected '${expected}'\n${out}${err}")
    endif()
endfunction()

check(write [=[
[[effects(reads(inaccessible))]] global u32 next_number() {
    static u32 state;
    state += 1;
    return state;
}
]=] "memory write to 'state' contradicts declared effects of 'next_number'")
check(read [=[
[[effects(none)]] global u32 inspect() {
    static u32 seed = 1;
    return seed;
}
]=] "memory read from 'seed' contradicts declared effects of 'inspect'")
check(argument [=[
[[effects(none)]] global u32 inspect(const u32 *p) { return *p; }
]=] "memory read contradicts declared effects of 'inspect'")
check(file_scope [=[
static u32 data[4];
[[effects(reads(inaccessible))]] global u32 entry(u32 i) { return data[i]; }
]=] "memory read from 'data' contradicts declared effects of 'entry'")
check(returned [=[
[[effects(reads(inaccessible), writes(inaccessible))]] global u32 *expose() {
    static u32 state;
    state += 1;
    return &state;
}
]=] "escape of address of 'state' contradicts declared effects of 'expose'")
check(stored [=[
[[effects(reads(inaccessible), writes(arguments))]] global u32 save(u32 **p) {
    static u32 data[4];
    *p = &data[1];
    return data[0];
}
]=] "escape of address of 'data' contradicts declared effects of 'save'")
check(copied_out [=[
[[effects(writes(inaccessible))]] global void publish(out u32 *p) {
    static u32 state;
    state = 7;
    p = &state;
}
]=] "escape of address of 'state' contradicts declared effects of 'publish'")
check(unused [=[
[[effects(none)]] global u32 *buffer() {
    static u32 data[4];
    return data;
}
[[effects(none)]] global i32 *error_location() {
    [[thread_local]] static i32 error;
    return &error;
}
[[effects(reads)]] global u32 *counter() {
    static u32 count;
    return count != 0 ? &count : (u32 *)0;
}
]=])
check(transport [=[
[[effects(none)]] global void increment(inout u32 value) { value += 1; }
]=])
check(pointer [=[
static u32 data[4];
[[effects(none)]] global u32 sample(u32 i) {
    const u32 *p = &data[i];
    return *p;
}
]=] "memory read from 'data' contradicts declared effects of 'sample'")
check(external [=[
const u32 external;
[[effects(none)]] global u32 sample() { return external; }
]=] "memory read from 'external' contradicts declared effects of 'sample'")
check(fixed [=[
u32 mapped [[address(0x1000)]];
[[effects(reads(inaccessible))]] global u32 read_word() { return mapped; }
]=] "memory read from 'mapped' contradicts declared effects of 'read_word'")
check(copy [=[
static u8 src[4];
[[effects(none)]] global void copy() {
    static u8 dst[4];
    $::memcpy(dst, src, 4);
}
]=] "memory write to 'dst' contradicts declared effects of 'copy'"
    "memory read from 'src' contradicts declared effects of 'copy'")
check(move [=[
[[effects(writes(arguments))]] global void move(u8 *p) {
    static u8 data[4];
    $::memmove(p, data, 4);
}
]=] "memory read from 'data' contradicts declared effects of 'move'")
check(fill [=[
static const u8 table[4] = {1, 2, 3, 4};
[[effects(writes(inaccessible))]] global void fill() { $::memset((u8 *)table, 0, 4); }
]=] "memory write to 'table' contradicts declared effects of 'fill'")
check(alias [=[
[[link_name("original")]] global const u8 table[4] = {1, 2, 3, 4};
[[alias("original")]] global const u8 alternate[4];
[[effects(writes(arguments))]] global void copy(u8 *dst) { $::memcpy(dst, alternate, 4); }
[[effects(none)]] global u8 element(u32 i) { return alternate[i]; }
]=])
check(local [=[
[[effects(reads(inaccessible), writes(inaccessible))]] global u32 step() {
    [[thread_local, tls_model("local-exec")]] static u32 per_thread;
    [[section(".numbers")]] static u32 state;
    u32 *p = &state;
    *p += 1;
    per_thread += *p;
    return per_thread;
}
]=])
