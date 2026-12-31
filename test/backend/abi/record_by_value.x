// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Vary the split between register and stack words, with a scalar after
// the record to check where the next argument starts.
#define PARAMS_0
#define PARAMS_1 u32 a,
#define PARAMS_2 PARAMS_1 u32 b,
#define PARAMS_3 PARAMS_2 u32 c,
#define PARAMS_4 PARAMS_3 u32 d,
#define PARAMS_5 PARAMS_4 u32 e,
#define SUM_0 0
#define SUM_1 a
#define SUM_2 SUM_1 + b
#define SUM_3 SUM_2 + c
#define SUM_4 SUM_3 + d
#define SUM_5 SUM_4 + e

#define FORWARD(N, K) \
    global [[noinline]] i32 pass##N##_##K(PARAMS_##K struct R##N r, u32 index) { \
        if (SUM_##K != (1 << K) - 1 || index != N - 2) return 1; \
        r.w[0] += 19; \
        if (edit##N(r, index)) return 2; \
        if (r.w[0] != 26 || r.w[index] != index * 3 + 7) return 3; \
        return 0; \
    }

#define RECORD(N) \
    struct R##N { u32 w[N]; }; \
    static struct R##N source##N; \
    global [[noinline]] i32 edit##N(struct R##N r, u32 index) { \
        if (r.w[0] != 26) return 1; \
        for (u32 j = 1; j < N; ++j) \
            if (r.w[j] != j * 3 + 7) return 2; \
        r.w[index] += r.w[0]; \
        return r.w[N - 2] == (N - 2) * 3 + 33 ? 0 : 3; \
    } \
    FORWARD(N, 0) FORWARD(N, 1) FORWARD(N, 2) \
    FORWARD(N, 3) FORWARD(N, 4) FORWARD(N, 5) \
    static i32 check##N() { \
        for (u32 j = 0; j < N; ++j) source##N.w[j] = j * 3 + 7; \
        if (pass##N##_0(source##N, N - 2)) return 1; \
        if (pass##N##_1(1, source##N, N - 2)) return 2; \
        if (pass##N##_2(1, 2, source##N, N - 2)) return 3; \
        if (pass##N##_3(1, 2, 4, source##N, N - 2)) return 4; \
        if (pass##N##_4(1, 2, 4, 8, source##N, N - 2)) return 5; \
        if (pass##N##_5(1, 2, 4, 8, 16, source##N, N - 2)) return 6; \
        for (u32 j = 0; j < N; ++j) \
            if (source##N.w[j] != j * 3 + 7) return 7; \
        return 0; \
    }

RECORD(5)
RECORD(16)
RECORD(17)
RECORD(64)
RECORD(1024)

global i32 test_entry() {
    i32 result = check5();
    if (result) return result;
    result = check16();
    if (result) return 10 + result;
    result = check17();
    if (result) return 20 + result;
    result = check64();
    if (result) return 30 + result;
    result = check1024();
    return result ? 40 + result : 0;
}

global i32 test_main() { return test_entry(); }
