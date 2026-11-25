// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Sample { i32 count; f32 low; f32 high; };
global void take_sample(i32 scale, struct Sample *sample) {
    sample->count = scale + 1;
    sample->low = (f32)scale;
    sample->high = (f32)(scale + 5);
}

global void advance(i32 *number) {
    *number += 7;
}
