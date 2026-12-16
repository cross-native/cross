// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u64 observed;
global const u64 *saved;

// Reuse the top of the stack before reading through the supplied pointer.
[[noinline]] global void read_word(const u64 *p) {
    volatile u64 scratch[7];
    for (u32 i = 0; i < 7; ++i) scratch[i] = i;
    observed = *p;
}

[[noinline]] global void read_saved() { read_word(saved); }

[[noinline]] global void from_parameter(u64 value) { read_word(&value); }

[[noinline]] global void from_local(u64 value) {
    u64 product = value * 3;
    read_word(&product);
}

[[noinline]] global void from_literal(u64 value) { read_word(&(u64){ value + 7 }); }

[[noinline]] global void from_memory(u64 value, const u64 *fallback) {
    if (value > 99) saved = &value;
    else saved = fallback;
    read_saved();
}

struct triple { u64 first; u64 second; u64 third; };

// Win64 and AAPCS64 transport the caller's copy by address.
[[noinline]] global void read_triple(struct triple value) {
    volatile u64 scratch[7];
    for (u32 i = 0; i < 7; ++i) scratch[i] = i;
    observed = value.first + value.second + value.third;
}

[[noinline]] global void from_triple(struct triple value) { read_triple(value); }

// The compiler can hoist the address out of the loop. The object is
// still dead on every path to the final call, including zero trips.
[[noinline]] global void after_scope(u64 n, const u64 *p) {
    if (n > 100) goto done;
    for (u64 i = 0; i < n; ++i) {
        u64 product = i * 3;
        read_word(&product);
    }
done:
    read_word(p);
}

[[noinline]] global void forward_word(const u64 *p) { read_word(p); }

// A mandatory transfer can release the home. The callee never reads it.
[[noinline]] global void ignore_word(const u64 *p) { observed = 47; }
[[noinline]] global void required(u64 value) { [[musttail]] return ignore_word(&value); }

#ifdef HOST_ENTRY
[[abi(HOST_ENTRY)]]
#endif
global i32 test_entry() {
    u64 value = 0x123456789abcdef0u64;
    i32 errors = 0;
    from_parameter(value);
    if (observed != value) errors |= 1;
    from_local(value);
    if (observed != value * 3) errors |= 2;
    from_literal(value);
    if (observed != value + 7) errors |= 4;
    from_memory(value, &value);
    if (observed != value) errors |= 8;
    from_triple((struct triple){ value, value + 1, 10 });
    if (observed != value * 2 + 11) errors |= 16;
    forward_word(&value);
    if (observed != value) errors |= 32;
    required(value);
    if (observed != 47) errors |= 64;
    after_scope(5, &value);
    if (observed != value) errors |= 128;
    return errors;
}

global i32 test_main() { return test_entry(); }
