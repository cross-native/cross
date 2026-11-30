// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Cell [[aligned(64)]] { u64 value; u64 checksum; };

[[noinline]] global u64 residue(in void *p) { return (uptr)p & 63uptr; }

[[abi("aapcs64"), noinline]] global struct Cell make(in struct Cell source, in u64 bias) {
    source.value += bias;
    source.checksum = source.value + residue(&source);
    return source;
}

[[noinline]] global void step(inout struct Cell cell, out struct Cell copy) {
    cell.value += 3u64 + residue(&cell);
    copy = cell;
    copy.checksum += residue(&copy);
}

[[abi("aapcs64"), noinline]] global u32 run(in u64 a, in u64 b, in u64 c, in u64 d,
    in u64 e, in u64 f, in u64 g, in u64 h, in u64 last) {
    struct Cell cell = {last, a};
    struct Cell result = make(cell, h);
    stack volatile u8 bytes[last];
    bytes[last-1] = 19u8;
    step(result, cell);
    if (residue(&cell) + residue(&result) != 0u64) return 1;
    if (cell.value != 20u64 || result.value != 20u64 || cell.checksum != 17u64) return 2;
    return bytes[last-1] == 19u8 ? 0u32 : 3u32;
}

// An AAPCS64 caller may supply only 16-byte alignment for either copy.
typedef void (*RawMake)(in void *argument "x0", in u64 bias "x1", in void *result "x8")
    [[abi("aapcs64")]];

global u32 test_main() {
    struct Cell buffers[3];
    u64 *argument = (u64 *)((u8 *)&buffers[0] + 16);
    u64 *result = (u64 *)((u8 *)&buffers[1] + 16);
    argument[0] = 2;
    argument[1] = 0;
    RawMake raw = (RawMake)(uptr)make;
    raw(argument, 3u64, result);
    if (result[0] != 5u64 || result[1] != 5u64) return 4;
    return run(1,2,3,4,5,6,7,8,9);
}
