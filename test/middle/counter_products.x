// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]] global u32 row(u32 i, u32 n, u32 stride, u32 bias) {
    u32 result = 0;
    for (u32 j = 0; j < n; ++j) {
        result = (result << 3) ^ (i * stride + bias);
        i += 3;
    }
    return result;
}

[[noinline, runtime_only]] global u32 reverse(u32 i, u32 n, u32 stride) {
    u32 result = 0;
    for (u32 j = 0; j < n; ++j) {
        result = (result << 3) ^ ((0u32 - i) * stride);
        i -= 5;
    }
    return result;
}

// The extensions make wrap observable. A product at the wider width
// cannot advance uniformly through the wrap of the narrow counter.
[[noinline, runtime_only]] global u64 wide(u32 i, u32 n, u64 stride) {
    u64 result = 0;
    for (u32 j = 0; j < n; ++j) {
        result ^= (u64)i * stride;
        ++i;
    }
    return result;
}

[[noinline, runtime_only]] global u32 narrow(u8 i, u16 k, u32 n, u32 stride) {
    u32 result = 0;
    for (u32 j = 0; j < n; ++j) {
        result ^= (u32)i * stride + (u32)k * stride;
        ++i;
        --k;
    }
    return result;
}

[[noinline, runtime_only]] global u64 bounded(u32 n, u64 pitch) {
    u64 sum = 0;
    for (u32 i = 0; i < n; ++i) sum ^= (u64)i * pitch + 1;
    return sum;
}

[[noinline, runtime_only]] global u32 shifted(u32 n, u32 bias) {
    u32 sum = 0;
    for (u32 i = 0; i < n; ++i) sum ^= (i << 5) + bias;
    return sum;
}

[[noinline, runtime_only]] global u32 column(const u32 *p, u32 n, u32 pitch, u32 j) {
    u32 sum = 0;
    for (u32 k = 0; k < n; ++k) sum += p[k * pitch + j];
    return sum;
}

// A changing base permits a recurrence for the offset alone.
struct Entry { i32 a; i32 b; i32 pad[4]; };
struct Rows { struct Entry *p; struct Entry *other; };

[[noinline, runtime_only]] global i32 change(struct Rows *rows, const struct Entry *p) {
    struct Entry *old = rows->p;
    rows->p = rows->other;
    rows->other = old;
    return p->a;
}

[[noinline, runtime_only]] global i32 walk(struct Rows *rows, i32 count) {
    i32 total = 0;
    for (i32 i = 0; i < count; ++i) total += change(rows, rows->p + i);
    return total;
}

[[noinline, runtime_only]] global u32 odd(u32 n) {
    u32 sum = 0;
    for (u32 i = 0; i < n; ++i) sum ^= i * 0x80000003u32;
    return sum;
}

[[noinline, runtime_only]] global u32 even(u32 n) {
    u32 sum = 0;
    for (u32 i = 0; i < n; ++i) sum ^= i * 0x80000000u32;
    return sum;
}

// These two terms are not consecutive lanes of a descending index.
[[noinline, runtime_only]] global u32 paired(u32 n, u32 stride) {
    u32 sum = 0;
    for (u32 i = 0; i < n; i += 2) {
        sum += (-i) * stride;
        sum ^= (1u32 - i) * stride;
    }
    return sum;
}

// Wrap at the width of the products and the sum, before widening.
[[noinline, runtime_only]] global u64 grid(u32 n, u32 rows, u32 step, u32 size, u32 pitch) {
    u64 sum = 0;
    for (u32 j = 0; j < rows; ++j)
        for (u32 i = 0; i < n; ++i)
            sum = (sum << 3) ^ (u64)(i * step * size + j * pitch);
    return sum;
}

// Both the step and the initial coordinate have to change units.
[[noinline, runtime_only]] global u64 biased(u32 n, u32 step, u32 size, u32 origin) {
    u64 sum = 0;
    for (u32 i = 0; i < n; ++i)
        sum = (sum << 3) ^ (u64)((i * step + origin) * size);
    return sum;
}

// The two factors have a product outside i32. With only one
// iteration the source never evaluates it.
[[noinline, runtime_only]] global i32 signed_grid(i32 n, i32 step, i32 size) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i) sum ^= size * (step * i);
    return sum;
}

[[noinline, runtime_only]] global u32 scatter(u32 *p, u32 *scale, i32 k, i32 n, i32 m) {
    u32 steps[] = { 1, 3, 2, 0 };
    u32 origins[] = { 2, 0, 1, 3 };
    u32 sum = 0;
    for (i32 j = 0; j < m; ++j) {
        for (i32 i = 0; i < n; ++i) {
            u32 offset = (u32)i * steps[k] + origins[k];
            p[offset] += *scale;
            sum += p[offset];
        }
    }
    return sum;
}

// A write to the output can change the width before the next pixel.
[[noinline, runtime_only]] global u32 plane(u32 *a, u32 *width, u32 bytes, u32 k, u32 rows, u32 cols) {
    u32 stride[4] = {3, 4, 0, 7};
    u32 origin[4] = {0, 2, 1, 3};
    u32 sum = stride[k] + origin[k];
    for (u32 j = 0; j < rows; ++j) {
        for (u32 i = 0; i < cols; ++i) {
            u32 row = j * stride[k] + origin[k];
            sum += row * *width * bytes;
            a[i] += 1;
        }
    }
    return sum;
}

global i32 test_main() {
    u32 a[24];
    for (u32 i = 0; i < 24; ++i) a[i] = i;
    if (column(a, 7, 3, 2) != 77 || column(a, 7, 0, 2) != 14) return 1;
    if (row(0xfffffffeu32, 9, 0x80000007u32, 11) != 4291282661u32) return 2;
    if (reverse(1, 8, 0xfffffffdu32) != 4290740946u32) return 3;
    if (wide(0xfffffffdu32, 7, 24) != 103079215072u64) return 4;
    if (narrow(253, 1, 7, 317) != 20855430u32) return 5;
    if (bounded(13, 24) != 129 || bounded(8, 0) != 0) return 6;
    if (shifted(13, 100) != 100) return 7;
    if (odd(11) != 2147483669u32 || even(6) != 0x80000000u32) return 8;
    struct Entry x[9], y[9];
    for (i32 i = 0; i < 9; ++i) {
        x[i].a = i;
        y[i].a = i + 10;
    }
    struct Rows rows;
    rows.p = x;
    rows.other = y;
    if (walk(&rows, -1) || walk(&rows, 9) != 76) return 9;
    if (paired(2, 7) != 7) return 10;
    if (grid(5, 4, 0x80000001u32, 0x80000005u32, 0x80000003u32) != 0x211d81d57959881du64) return 11;
    if (grid(7, 4, 0, 3, 7) != 0x7ffffbffff9ffffdu64) return 12;
    if (grid(8, 4, 0xfffffff0u32, 7, 131) != 0x8876709073135d71u64) return 13;
    if (signed_grid(1, 2147483647, 2) || signed_grid(0, -7, 999)) return 14;
    if (signed_grid(3, -7, 9) != 67) return 15;
    u32 values[8] = {1, 0, 0, 0, 0, 0, 0, 0};
    if (scatter(values, values, 1, 3, 2) != 22 || values[6] != 6) return 16;
    if (scatter(values, values, 99, 0, 2) != 0) return 17;
    u32 cells[3] = {2, 4, 8};
    if (plane(cells, cells, 0x80000003u32, 1, 3, 3) != 672) return 18;
    if (cells[0] != 5 || cells[1] != 7 || cells[2] != 11) return 19;
    if (plane(cells, cells, 9, 3, 4, 0) != 10) return 20;
    if (biased(8, 0x80000003u32, 0x8000000bu32, 0xfffffff5u32) != 0xe39248e5a3f06u64) return 21;
    if (biased(0, 7, 4, 0) || biased(11, 0, 3, 2) != 0x1b6db6db6u64) return 22;
    return 0;
}

global i32 test_entry() { return test_main(); }
