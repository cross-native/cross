// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Several equal advances meet other advances at the loop PHI. Sharing
// subsets there must not move address arithmetic into the switch ladder.
[[noinline]] global u32 scan_tokens(const u8 *cursor, u32 count, u32 state) {
    while (count) {
        switch (*cursor) {
        case 0: state += cursor[1]; cursor += 3; break;
        case 1: state ^= cursor[1]; cursor += 3; break;
        case 2: state *= cursor[1]; cursor += 3; break;
        case 3: state -= cursor[1]; cursor += 4; break;
        case 4: state |= cursor[1]; cursor += 4; break;
        case 5: state &= cursor[1]; cursor += 4; break;
        case 6: state += cursor[2]; cursor += 5; break;
        case 7: state ^= cursor[2]; cursor += 5; break;
        case 8: state *= cursor[2]; cursor += 5; break;
        default: return state;
        }
        --count;
    }
    return state;
}
