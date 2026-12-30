// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static i32 scaled(i32 x) {
    i32 y = x >> 3;
    if ((u32)y > 127) {
        if (y < 0) return 0;
        return 127;
    }
    return y;
}

static u8 narrow(i32 x) {
    if ((u32)x > 255) {
        if (x < 0) return 0;
        return 255;
    }
    return (u8)x;
}

static i32 different(i32 x) {
    if ((u32)x > 127) {
        if (x < 0) return 1;
        return 127;
    }
    return x;
}

static i32 signed_test(i32 x) {
    if (x > 127) return 127;
    return x;
}

[[noinline]] global void reduce(i32 x, i32 y, i32 z, i32 *out_) {
    out_[0] = scaled(x);
    out_[1] = narrow(y);
    out_[2] = different(z);
    out_[3] = signed_test(x);
}

global i32 test_main() {
    i32 out_[4];
    reduce(-1, -1, -1, out_);
    if (out_[0] || out_[1] || out_[2] != 1 || out_[3] != -1) return 1;
    reduce(1016, 1016, 1016, out_);
    if (out_[0] != 127 || out_[1] != 255 || out_[2] != 127 || out_[3] != 127) return 2;
    reduce(1600, 1600, 1600, out_);
    if (out_[0] != 127) return 3;
    reduce(144, 144, 144, out_);
    if (out_[0] != 18 || out_[1] != 144 || out_[2] != 127 || out_[3] != 127) return 4;
    reduce(0, 0, 0, out_);
    return out_[0] || out_[1] || out_[2] || out_[3];
}
