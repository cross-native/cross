// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Row { u32 a, b, c; };

// Work that is ready runs between stores.
global u32 fill_row(struct Row* row, u32 x, u32 y, u32 z) {
    row->a = x;
    row->b = y;
    row->c = z;
    return ((x ^ y) + (y & z)) | (z - x);
}

u32 mix(u32, u32, u32);

// So do the arguments of a call between the saves of registers.
global u32 save_registers(u32 a, u32 b, u32 c) {
    u32 first = mix(a + 1, b ^ 5, c << 3);
    u32 second = mix(first, 1, 2);
    u32 third = mix(second, 3, 4);
    return first + second + third;
}

// Loads and stores keep their order: these may be one place.
global u32 through_memory(u32* to, u32* from, u32 x) {
    *to = x;
    u32 value = *from;
    from[1] = value + x;
    return to[1] ^ value;
}

// A floating multiply separates as other work does, and -mfix4300 keeps it
// from another multiply.
global f32 scale(f32* to, f32 x, f32 y, f32 z) {
    to[0] = x;
    to[1] = y;
    to[2] = z;
    return x * z + y * z;
}
