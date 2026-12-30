// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The last mask leaves nothing of what the cast would clear.
[[noinline, runtime_only]] global u32 other_sign(u32 a, i32 b) { return (a ^ (u32)(u8)b) & 255; }
[[noinline, runtime_only]] global u32 half(u32 a, i32 b) { return (a + (u32)(u16)b) & 65535; }
[[noinline, runtime_only]] global u32 negative(u32 a, i32 b) { return (u32)((i32)a - (i32)(i8)(b * 3)) & 127; }
[[noinline, runtime_only]] global u64 widened(u64 a, i32 b) { return (a ^ (u64)(u8)(b * 3)) & 255; }
[[noinline, runtime_only]] global u32 cut(u32 a, u64 b) { return (a + (u32)(u8)(b * 3)) & 255; }
// Here a bit above the cast is read.
[[noinline, runtime_only]] global u32 above(u32 a, i32 b) { return (a ^ (u32)(u8)b) & 511; }
[[noinline, runtime_only]] global u64 above_wide(u64 a, i32 b) { return (a + (u64)(u8)(b * 3)) & 0x1ff; }

global i32 test_main() {
    const u32 values[] = { 0, 1, 127, 128, 255, 256, 0x7fff, 0x8000, 0xffff, 0x10000, 0x7fffffff, 0x80000000, 0xffffff80, 0xffffffff };
    const u32 count = sizeof(values) / sizeof(values[0]);
    for (u32 i = 0; i < count; i++)
        for (u32 j = 0; j < count; j++) {
            const u32 a = values[i], b = values[j], c = b % 256;
            const i32 s = (i32)(b % 0x20000000);
            const u32 t = (u32)s * 3;
            const u64 x = (u64)a << 32 | a, y = (u64)b << 32 | b;
            const u32 byte = t % 256;
            if (other_sign(a, (i32)b) != (a % 256 ^ c)) return 1;
            if (half(a, (i32)b) != (a + b) % 65536) return 2;
            if (negative(a, s) != (a - byte) % 128) return 3;
            if (widened(x, s) != (a % 256 ^ byte)) return 4;
            if (cut(a, y) != (a + b * 3) % 256) return 5;
            if (above(a, (i32)b) != (a % 512 ^ c)) return 6;
            if (above_wide(x, s) != (a + byte) % 512) return 7;
        }
    return 0;
}

global i32 test_entry() { return test_main(); }
