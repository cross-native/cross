// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Some arms of this switch have loops that run about as often as the switch
// itself, and one arm calls. It is no interpreter: the inner loops need the
// registers more than the state of the rows does.

struct layout { u32 width, height, stride, skip, bias, scale, first, second, third; };

global u32 failures;
[[noinline]] static void fail(u32 kind) { failures = failures + kind; }

static u8 grey(u32 r, u32 g, u32 b) { return (u8)((r * 77 + g * 150 + 29 * b) >> 8); }

#define EACH(from_step, to_step) for (u32 i = width; i > 0; --i, from += from_step, to += to_step)

[[noinline]] global u32 convert(const u8 *source, u8 *target, const struct layout *l, u32 kind) {
    const u32 width = l->width, stride = l->stride, skip = l->skip, bias = l->bias, scale = l->scale;
    u32 a = l->first, b = l->second, c = l->third;
    for (u32 row = 0; row < l->height; ++row) {
        const u8 *from = source + row * stride + skip;
        u8 *to = target + row * width * 4;
        switch (kind) {
        case 1: EACH(1, 2) { to[0] = from[0]; to[1] = 255; } break;
        case 2: EACH(1, 3) { to[0] = from[0]; to[1] = from[0]; to[2] = from[0]; } break;
        case 3: EACH(1, 4) { to[0] = from[0]; to[1] = from[0]; to[2] = from[0]; to[3] = 255; } break;
        case 4: EACH(2, 1) to[0] = from[0]; break;
        case 5: EACH(2, 3) { to[0] = from[0]; to[1] = from[0]; to[2] = from[0]; } break;
        case 6: EACH(2, 4) { to[0] = from[0]; to[1] = from[0]; to[2] = from[0]; to[3] = from[1]; } break;
        case 7: EACH(3, 4) { to[0] = from[0]; to[1] = from[1]; to[2] = from[2]; to[3] = 255; } break;
        case 8: EACH(3, 1) to[0] = grey(from[0], from[1], from[2]); break;
        case 9: EACH(3, 2) { to[0] = grey(from[0], from[1], from[2]); to[1] = 255; } break;
        case 10: EACH(4, 1) to[0] = grey(from[0], from[1], from[2]); break;
        case 11: EACH(4, 2) { to[0] = grey(from[0], from[1], from[2]); to[1] = from[3]; } break;
        case 12: EACH(4, 3) { to[0] = from[0]; to[1] = from[1]; to[2] = from[2]; } break;
        default: fail(kind);
        }
        a = a * scale + bias;
        b = (b ^ a) + row * stride;
        c = c - b * skip;
    }
    return a ^ b ^ c;
}

// What each arm writes: a channel, the grey value (8) or 255 (9).
struct shape { u8 from, to, channel[4]; };
static const struct shape shapes[13] = {
    {1, 1, {9, 9, 9, 9}}, {1, 2, {0, 9, 9, 9}}, {1, 3, {0, 0, 0, 9}}, {1, 4, {0, 0, 0, 9}}, {2, 1, {0, 9, 9, 9}},
    {2, 3, {0, 0, 0, 9}}, {2, 4, {0, 0, 0, 1}}, {3, 4, {0, 1, 2, 9}}, {3, 1, {8, 9, 9, 9}}, {3, 2, {8, 9, 9, 9}},
    {4, 1, {8, 9, 9, 9}}, {4, 2, {8, 3, 9, 9}}, {4, 3, {0, 1, 2, 9}}
};
static u8 image[96], result[96];

global i32 test_main() {
    const struct layout l = {5, 3, 21, 1, 77, 3, 1, 2, 3};
    for (u32 i = 0; i < 96; ++i) image[i] = (u8)(i * 37 + (i >> 3));
    for (volatile u32 kind = 0; kind < 13; kind = kind + 1) {
        const struct shape *s = &shapes[kind];
        for (u32 i = 0; i < 96; ++i) result[i] = 7;
        u32 a = 1, b = 2, c = 3;
        for (u32 row = 0; row < 3; ++row) { a = a * 3 + 77; b = (b ^ a) + row * 21; c = c - b; }
        if (convert(image, result, &l, kind) != (a ^ b ^ c)) return 1;
        for (u32 row = 0; kind && row < 3; ++row) {
            for (u32 x = 0; x < 5; ++x) {
                const u8 *from = image + 1 + row * 21 + x * s->from;
                for (u32 n = 0; n < s->to; ++n) {
                    const u32 at = s->channel[n];
                    const u32 want = at < 8 ? from[at] : at == 9 ? 255 : (from[0] * 77 + from[1] * 150 + 29 * from[2]) >> 8;
                    if (result[row * 20 + x * s->to + n] != want) return (i32)kind + 1;
                }
            }
        }
    }
    return failures != 0;
}
