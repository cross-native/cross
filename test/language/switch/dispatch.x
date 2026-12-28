// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A dense nine-case switch, as state machines write it.
global u32 state_step(in u32 s, in u32 x) {
    switch (s) {
    case 0: return x + 1u32;
    case 1: return x * 3u32;
    case 2: return x ^ 7u32;
    case 3: return x - 9u32;
    case 4: return x << 2;
    case 5: return x >> 3;
    case 6: return x | 64u32;
    case 7: return x & 255u32;
    case 8: return ~x;
    default: return 0u32;
    }
}

// An opcode dispatcher with sixteen handlers.
global u32 opcode(in u32 op, in u32 a, in u32 b) {
    switch (op) {
    case 0: return a + b;
    case 1: return a - b;
    case 2: return a * b;
    case 3: return a & b;
    case 4: return a | b;
    case 5: return a ^ b;
    case 6: return a << (b & 31u32);
    case 7: return a >> (b & 31u32);
    case 8: return ~a;
    case 9: return a + 1u32;
    case 10: return a - 1u32;
    case 11: return b;
    case 12: return a * 3u32 + b;
    case 13: return a ^ 0x5555u32;
    case 14: return (a + b) * 7u32;
    case 15: return a - b * 2u32;
    default: return 0xffffffffu32;
    }
}

// Interpreters read an instruction's byte again after dispatching on it.
global u32 step_byte(in const u8 *s, in u32 x) {
    switch (*s) {
    case 0: return x + 1u32;
    case 1: return x * 3u32 + *s;
    case 2: return x ^ 7u32;
    case 3: return x - *s;
    case 4: return x << 2;
    case 5: return x >> *s;
    case 6: return x | 64u32;
    case 7: return x & 255u32;
    case 8: return ~x;
    case 9: return x * *s;
    default: return 0u32;
    }
}

// The last two values of a four-bit opcode take the default.
global u32 masked_step(in u32 op, in u32 x) {
    switch (op & 15u32) {
    case 0: return x + 1u32;
    case 1: return x * 3u32;
    case 2: return x ^ 7u32;
    case 3: return x - 9u32;
    case 4: return x << 2;
    case 5: return x >> 3;
    case 6: return x | 64u32;
    case 7: return x & 255u32;
    case 8: return ~x;
    case 9: return x * x;
    case 10: return x ^ 73u32;
    case 11: return x * 11u32;
    case 12: return x | 13u32;
    case 13: return x >> 5;
    default: return 0u32;
    }
}
