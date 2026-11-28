// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global const u32 pool_named = 0x12abcdefu32;

[[noinline, runtime_only]] global f32 pool_single(in f32 x) {
    return x + 6.25f32;
}

[[noinline, runtime_only]] global f64 pool_double(in f64 x) {
    return x + 3.141592653589793f64;
}

#if VECTOR_BYTES >= 16
typedef u32 v4 [[vector_size(16)]];
[[noinline, runtime_only]] global v4 pool_vector() {
    v4 value = (v4)0u32;
    value[1] = 0x92345678u32;
    value[3] = 0x87654321u32;
    return value;
}
#endif

#if VECTOR_BYTES >= 32
typedef u32 v8 [[vector_size(32)]];
[[noinline, runtime_only]] global v8 pool_wide() {
    v8 value = (v8)0u32;
    value[1] = 0xa2345678u32;
    value[7] = 0x97654321u32;
    return value;
}
#endif

#if VECTOR_BYTES >= 64
typedef u32 v16 [[vector_size(64)]];
[[noinline, runtime_only]] global v16 pool_extra() {
    v16 value = (v16)0u32;
    value[15] = 0x76543210u32;
    return value;
}
#endif

global i32 pool_check() {
    if (pool_single(1.5f32) != 7.75f32) return 1;
    if (pool_double(0.0f64) != 3.141592653589793f64) return 2;
#if VECTOR_BYTES >= 16
    v4 short_value = pool_vector();
    if (short_value[0] != 0 || short_value[1] != 0x92345678u32 ||
        short_value[2] != 0 || short_value[3] != 0x87654321u32) return 3;
#endif
#if VECTOR_BYTES >= 32
    v8 long_value = pool_wide();
    if (long_value[0] != 0 || long_value[1] != 0xa2345678u32 ||
        long_value[6] != 0 || long_value[7] != 0x97654321u32) return 4;
#endif
    return 0;
}

#if CALL_OTHER
i32 pool_check_other();
global i32 test_main() {
    return pool_check() | pool_check_other();
}
#endif
