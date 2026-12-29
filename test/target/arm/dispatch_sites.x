// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u32 run_stream(const u8 *p, u32 n) {
    static const label actions[4] = {
        run_stream::stop, run_stream::add, run_stream::mul, run_stream::flip
    };
    goto actions[*p++];
add:
    n += 3;
    goto actions[*p++];
mul:
    n *= 5;
    goto actions[*p++];
flip:
    n ^= 7;
    goto actions[*p++];
stop:
    return n;
}

global i32 test_main() {
    u8 code[6] = {2, 1, 3, 1, 2, 0};
    return run_stream(code, 2) != 65;
}
