// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static volatile u32 total;

[[noinline]]
static u32 sample(in u32 value) {
    return value + 7u32;
}

[[noinline]]
static void consume(in u32 value) {
    total += value;
}

static inline u32 record(in u32 value) {
    consume(value + 1u32);
    consume(value + 2u32);
    consume(value + 3u32);
    consume(value + 4u32);
    consume(value + 5u32);
    consume(value + 6u32);
    consume(value + 7u32);
    consume(value + 8u32);
    consume(value + 9u32);
    consume(value + 10u32);
    consume(value + 11u32);
    consume(value + 12u32);
    u32 result = sample(value);
    consume(result);
    return result;
}

[[noinline]]
global u32 collect(in u32 value) {
    record(value);
    return record(value + 1u32) + record(value + 2u32) + record(value + 3u32);
}

global u32 test_entry() {
    total = 0u32;
    u32 sum = collect(10u32);
    return sum != 57u32 || total != 938u32;
}

global u32 test_main() { return test_entry(); }
