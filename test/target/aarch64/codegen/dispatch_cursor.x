// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 consume(u32 n);

[[noinline, runtime_only]]
global u32 walk(const u32 *p, const u32 *data, const u32 *extra, u32 sum, u32 limit) {
    for (;;) {
        if (sum > limit) sum = consume(*p);
        u32 w = *p++;
        switch (w & 15u32) {
        case 0: return sum;
        case 1: ++p; break;
        case 10: sum = consume(*data); break;
        case 2: sum += data[w >> 4u32] + data[sum]; break;
        case 3: sum ^= extra[w >> 4u32]; break;
        case 4: sum ^= consume(sum); break;
        case 5: sum -= data[1]; break;
        case 6: sum += data[0]; break;
        case 7: sum += consume(9u32) ^ w; break;
        case 8: {
            if ($::expect(w != 8u32, 1)) break;
            const u32 *q = p;
            // Keep the outer cursor live in the nested loop. A PHI
            // input alone only uses it on the incoming edge.
            while (q - p < 2 && consume(*q)) ++q;
            sum += q[1] + w;
            break;
        }
        }
    }
}

global u32 test_main() {
    u32 a[3] = {5, 0, 3};
    u32 b[2] = {13, 22};
    u32 first[9] = {1, 0, 2, 19, 4, 8, 7, 0, 11};
    u32 second[6] = {10, 5, 6, 24, 15, 0};
    u32 bounded[5] = {8, 7, 7, 7, 0};
    if (walk(first, a, b, 1, 100) != 46u32) return 1u32;
    if (walk(second, a, b, 101, 10) != 7u32) return 2u32;
    return walk(bounded, a, b, 0, 100) == 17u32 ? 0u32 : 3u32;
}
