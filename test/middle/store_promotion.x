// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 top_cell;
global u32 conditional_cell;
global u32 exit_cell;
global u32 pair_cell;
global u32 write_cell;
global u32 read_cell;
global u32 clear_cell;
global u32 recurrence_cell;
global u32 mixed_cell;
global u32 type_cell;
global u32 values[8];
global f32 floats[8];
global volatile u32 volatile_cell;
global u32 [[atomic]] atomic_cell;

[[noinline]] global void top_tested(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) top_cell = i * 7u32 + 2u32;
}

[[noinline]] global void conditional(in u32 n, in u32 mask) {
    u32 i = 0u32;
    do {
        u32 old = conditional_cell;
        if ((i & mask) != 0u32) conditional_cell = old * 5u32 + i;
        ++i;
    } while (i < n);
}

[[noinline]] static u32 read_index(in u32 *p) { return *p; }

[[noinline]] global u32 minimum_index(in u32 *p, in u32 n) {
    u32 index[1];
    index[0] = 0u32;
    u32 minimum = p[0];
    for (u32 i = 1u32; i < n; ++i) {
        u32 value = p[i];
        if (value < minimum) {
            minimum = value;
            index[0] = i;
        }
    }
    return read_index(index);
}

[[noinline]] global u32 exit_pair(in u32 n, in u32 mask) {
    u32 i = 0u32;
    u32 sum = 0u32;
    do {
        u32 value = exit_cell;
        sum = sum + value;
        if ((i & mask) != 0u32) exit_cell = value * 3u32 + i;
        ++i;
    } while (i < n);
    return sum + exit_cell;
}

[[noinline]] global void pair(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) pair_cell = pair_cell * 3u32 + i;
}

[[noinline]] static u32 write_in_call(in u32 i) {
    write_cell = write_cell + 9u32;
    return i ^ 3u32;
}

[[noinline]] static u32 read_in_call(in u32 i) {
    return read_cell ^ i;
}

[[noinline]] static u32 clear_call(in u32 i) {
    return (i * 33u32) ^ values[i & 7u32];
}

[[noinline]] global void calls_write(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) {
        u32 k = write_in_call(i);
        write_cell = write_cell + k;
    }
}

[[noinline]] global void calls_read(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) read_cell = read_cell + read_in_call(i);
}

[[noinline]] global void calls_clear(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) {
        u32 k = clear_cell;
        clear_cell = k + clear_call(i);
    }
}

[[noinline]] global void effectful(in u32 n) {
    for (u32 i = 0u32; i < n; ++i) {
        volatile_cell = volatile_cell + i;
        atomic_cell = atomic_cell + i;
    }
}

[[noinline]] global void recurrence(in u32 n) {
    u32 *p = values;
    for (u32 i = 0u32; i < n; ++i) {
        recurrence_cell = recurrence_cell + *p;
        p = p + 1;
    }
}

[[noinline]] global void mixed_recurrence(in u32 n, in bool mix) {
    u32 *p = values;
    for (u32 i = 0u32; i < n; ++i) {
        mixed_cell = mixed_cell + *p;
        if (mix && i == 0u32) p = &mixed_cell;
        else p = p + 1;
    }
}

[[noinline]] global f32 typed_load(in u32 n, in f32 *p) {
    f32 result = 0.0f32;
    for (u32 i = 0u32; i < n; ++i) {
        type_cell = type_cell + i;
        result = result + p[i];
    }
    return result;
}

global u32 test_entry() {
    top_cell = 9u32;
    conditional_cell = 4u32;
    $::runtime(top_tested(0u32));
    $::runtime(conditional(6u32, 0u32));
    if (top_cell != 9u32 || conditional_cell != 4u32) return 1u32;
    $::runtime(top_tested(4u32));
    $::runtime(conditional(6u32, 2u32));
    if (top_cell != 23u32 || conditional_cell != 113u32) return 2u32;
    pair_cell = 2u32;
    $::runtime(pair(0u32));
    if (pair_cell != 2u32) return 3u32;
    $::runtime(pair(4u32));
    if (pair_cell != 180u32) return 4u32;
    write_cell = 1u32;
    read_cell = 1u32;
    clear_cell = 1u32;
    values[0] = 1u32;
    values[1] = 2u32;
    values[2] = 3u32;
    $::runtime(calls_write(3u32));
    $::runtime(calls_read(3u32));
    $::runtime(calls_clear(3u32));
    if (write_cell != 34u32 || read_cell != 12u32 || clear_cell != 102u32) return 5u32;
    volatile_cell = 3u32;
    atomic_cell = 4u32;
    $::runtime(effectful(4u32));
    if (volatile_cell != 9u32 || atomic_cell != 10u32) return 6u32;
    recurrence_cell = 2u32;
    mixed_cell = 3u32;
    $::runtime(recurrence(3u32));
    $::runtime(mixed_recurrence(2u32, (bool)1u32));
    if (recurrence_cell != 8u32 || mixed_cell != 8u32) return 7u32;
    type_cell = 2u32;
    floats[0] = 1.0f32;
    floats[1] = 4.0f32;
    if ($::runtime(typed_load(2u32, floats)) != 5.0f32 || type_cell != 3u32) return 8u32;
    values[0] = 9u32;
    values[1] = 4u32;
    values[2] = 6u32;
    values[3] = 2u32;
    if ($::runtime(minimum_index(values, 1u32)) != 0u32 ||
        $::runtime(minimum_index(values, 4u32)) != 3u32) return 9u32;
    exit_cell = 2u32;
    if ($::runtime(exit_pair(4u32, 0u32)) != 10u32 || exit_cell != 2u32) return 10u32;
    if ($::runtime(exit_pair(4u32, 1u32)) != 42u32 || exit_cell != 24u32) return 11u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
