// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct mixed { u64 integer; f64 floating; };

[[abi("sysv_abi"), link_name("host_mixed")]]
global struct mixed host_mixed(in struct mixed item, in struct mixed other);

[[abi("sysv_abi"), link_name("cross_mixed")]]
global struct mixed cross_mixed(in struct mixed item, in struct mixed other) {
    item.integer += 2u64;
    other.floating += 1.0f64;
    return host_mixed(other, item);
}

#define SMALL_RECORD(BITS)                                                 \
struct small_##BITS { u##BITS value; };                                    \
[[abi("ms_abi")]] global struct small_##BITS                               \
    host_small_##BITS(in struct small_##BITS item);                        \
[[abi("ms_abi")]] global struct small_##BITS                               \
    cross_small_##BITS(in struct small_##BITS item) {                      \
    item.value ^= (u##BITS)5;                                              \
    return host_small_##BITS(item);                                        \
}

SMALL_RECORD(8)
SMALL_RECORD(16)
SMALL_RECORD(32)
SMALL_RECORD(64)

struct large { u64 first; f64 second; u64 third; };

#define MEMORY_RECORD(ABI, NAME)                                           \
[[abi(ABI)]] global struct large                                           \
    host_memory_##NAME(in struct large input, in struct large other);       \
[[abi(ABI)]] global struct large                                           \
    cross_memory_##NAME(in struct large input, in struct large other) {     \
    input.first += 3u64;                                                    \
    other.second *= 2.0f64;                                                 \
    return host_memory_##NAME(other, input);                               \
}

MEMORY_RECORD("sysv_abi", sysv)
MEMORY_RECORD("ms_abi", ms)

[[abi("sysv_abi")]] global f64 host_variadic_sysv(in f64 tag, ...);
[[abi("ms_abi")]] global f64 host_variadic_ms(in f64 tag, ...);

[[abi("sysv_abi"), variadic(f64* floating "fp_arg_area", u64* integer "gp_arg_area")]]
global f64 cross_variadic_sysv(in f64 tag, ...) {
    return tag + floating[0] + 2.0f64 * floating[2] +
           3.0f64 * floating[4] + 5.0f64 * (f64)integer[0];
}

[[abi("ms_abi"), variadic(f64* floating "floating_argument_area",
                         u64* integer "argument_area")]]
global f64 cross_variadic_ms(in f64 tag, ...) {
    return tag + floating[0] + 2.0f64 * floating[1] +
           3.0f64 * floating[2] + 5.0f64 * (f64)integer[3];
}

[[abi("sysv_abi")]] global f64 cross_variadic_caller(in f64 seed) {
    return host_variadic_sysv(seed, 1.25f32, 2.5f64, 3.75f64, 7u64) +
           host_variadic_ms(seed, 4.25f32, 5.5f64, 6.75f64, 11u64);
}

[[abi("ms_abi")]] global u64 host_caller_copies(in struct large a, in struct large b);

[[abi("sysv_abi")]] global u64 cross_caller_copies(in u64 seed) {
    struct large original = {seed, 2.0f64, 7u64};
    u64 observed = host_caller_copies(original, original);
    return observed + original.first * 3u64;
}
