// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
static u32 cell[64]; static u32 calls;
[[noinline]] static u32 help0(u32 x) { calls += x & 3; return x * 5 + calls; }
[[noinline]] static u32 help1(u32 *p, u32 i) { p[i & 63] += i; return p[(i + 7) & 63]; }
static u8 code_0[64];
[[noinline]] static u32 vm_0(u32 a, u32 b, u32 *mem, const u8 *pc, const u8 *end, u32 steps) {
  u32 v0 = (u32)(a * 26 + b + 0);
  i64 v1 = (i64)(a * 26 + b + 1);
  u16 v2 = (u16)(a * 75 + b + 2);
  u32 v3 = (u32)(a * 89 + b + 3);
  i16 v4 = (i16)(a * 58 + b + 4);
  u64 v5 = (u64)(a * 49 + b + 5);
  u32 v6 = (u32)(a * 29 + b + 6);
  u32 running = (u32)(a * 13 + b + 7);
  i32 v8 = (i32)(a * 85 + b + 8);
  i32 v9 = (i32)(a * 78 + b + 9);
  u32 v10 = (u32)(a * 52 + b + 10);
  u32 acc = 0; const u8 *base = pc;
  while (steps-- != 0) {
    if (pc >= end) pc = base;
    switch (*pc++) {
      case 0: running = (u32)help1(mem, steps);
           break;
      case 30: acc = help0(mem[acc & 63]);
           break;
      case 31: acc = help0((u32)v4);
           if (acc == 10860) return acc ^ (u32)running;
           break;
      case 35:
          v0 = (u32)((u32)v5 - (u32)v3); // Inspect running
           running = (u32)((u32)v4 + steps);
           acc = help0(steps);
           break;
      case 39: v5 = (u64)(mem[acc & 63] ^ (u32)v3);
    }
  }
  return acc * 31 + (u32)v0 * 31 + (u32)v1 * 31 + (u32)v2 * 31 + (u32)v3 * 31 + (u32)v4 * 31 + (u32)v5 * 31 + (u32)v6 * 31 + (u32)running * 31 + (u32)v8 * 31 + (u32)v9 * 31 + (u32)v10 + (u32)(pc - base);
}
[[noinline]] global u32 k_0(u32 a, u32 b, u32 c) { u32 s = c | 1; for (u32 i = 0; i < 64; ++i) { s = s * 1664525 + 1013904223; code_0[i] = (u8)((s >> 16) % 41); cell[i] = s; } return vm_0(a, b, cell, code_0, code_0 + 64, 300) + calls; }
