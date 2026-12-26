// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Only one accumulator changes on any trip. An unchanged spilled
// accumulator needs no move to or from the latch.
[[noinline, runtime_only]]
global u32 update(const u8 *p, const u32 *v) {
    u32 a = v[0], b = v[1], c = v[2], d = v[3];
    u32 e = v[4], f = v[5], g = v[6], h = v[7];
    u32 i = v[8], j = v[9], k = v[10], l = v[11];
    u32 m = v[12], n = v[13], o = v[14], q = v[15];
    u64 steps = v[0];
    for (;; ++p) {
        steps += 7;
        switch (*p) {
        case 0: a += 2; break;
        case 1: b += 3; break;
        case 2: c += 4; break;
        case 3: d += 5; break;
        case 4: e += 6; break;
        case 5: f += 7; break;
        case 6: g += 8; break;
        case 7: h += 9; break;
        case 8: i += 10; break;
        case 9: j += 11; break;
        case 10: k += 12; break;
        case 11: l += 13; break;
        case 12: m += 14; break;
        case 13: n += 15; break;
        case 14: o += 16; break;
        case 15: q += 17; break;
        default:
            return a + b*2 + c*3 + d*4 + e*5 + f*6 + g*7 + h*8
                 + i*9 + j*10 + k*11 + l*12 + m*13 + n*14 + o*15 + q*16 + (u32)steps;
        }
    }
}

// The fast arm needs a single bit of the narrow intersection.
// The calls in the other arm need the widened values.
[[noinline, runtime_only]]
static u32 chain(u32 x, u32 y, u32 z) {
    return x*5u32+y*3u32+z;
}
[[noinline, runtime_only]]
global u32 flag_paths(const u16 *p, const volatile u32 *v) {
    u32 a = v[0], b = v[1], c = v[2], d = v[3];
    u32 e = v[4], f = v[5], g = v[6], h = v[7];
    u32 i = v[8], j = v[9], k = v[10], l = v[11];
    u32 m = v[12], n = v[13], o = v[14], q = v[15];
    u16 x = p[0], y = p[1], both = x & y;
    u32 t = x, u = y, w = both;
    u32 r;
    if ((w & 4) != 0) {
        r = v[16] ^ v[17];
    } else {
        if ((x|y)&1) r = chain(t, u, w);
        else r = chain(w, t, u);
    }
    return r + a + b*2 + c*3 + d*4 + e*5 + f*6 + g*7 + h*8
         + i*9 + j*10 + k*11 + l*12 + m*13 + n*14 + o*15 + q*16;
}

static i32 check_flags() {
    u32 v[18];
    u32 sum = 0;
    for (u32 i = 0; i < 18; ++i) {
        v[i] = i*7;
        if (i < 16) sum += v[i]*(i+1);
    }
    for (u32 i = 0; i < 64; ++i) {
        u16 p[2] = {(u16)(0xfff8+(i&7)), (u16)(0x8000+(i>>3))};
        u32 x = p[0], y = p[1], z = x & y;
        u32 want = (z & 4) ? (v[16] ^ v[17]) :
            ((x|y) & 1) ? x*5+y*3+z : z*5+x*3+y;
        if (flag_paths(p, v) != sum+want) return 1;
    }
    return 0;
}

[[noinline, runtime_only]] global u64 reload(const volatile u64 *v) {
    return v[10];
}

// The call leaves the store address in a frame slot. Its reload
// must neither destroy the qword nor force a dword copy.
[[noinline, runtime_only]] global u64 store_low(u32 *buf, const volatile u64 *v) {
    u64 a = v[0], b = v[1], c = v[2], d = v[3], e = v[4];
    u64 f = v[5], g = v[6], h = v[7], i = v[8], j = v[9];
    u32 *p = buf + v[0];
    u64 w = reload(v) + v[11];
    *p = (u32)w;
    return w + a + b*2 + c*3 + d*4 + e*5 + f*6 + g*7 + h*8 + i*9 + j*10;
}

static i32 check_store() {
    u64 v[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0x10ffffffffu64, 43};
    u32 buf[3] = {1, 0, 2};
    if (store_low(buf, v) != 0x110000002au64 + 385) return 2;
    return buf[0] != 1 || buf[1] != 42 || buf[2] != 2;
}

[[abi("sysv_abi")]] global i32 test_entry() {
    u32 v[16];
    u8 ops[65];
    u32 expected = 0;
    for (u32 i = 0; i < 16; ++i) {
        v[i] = i*7;
        expected += v[i]*(i+1);
    }
    for (u32 i = 0; i < 64; ++i) {
        u32 j = (i*13) & 15;
        ops[i] = (u8)j;
        expected += (j+2)*(j+1);
        ops[i+1] = 255;
        if (update(ops, v) != expected + 7*(i+2)) return 1;
    }
    return check_flags() || check_store();
}
