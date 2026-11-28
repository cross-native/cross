// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

i32 sample_count;
const u8 palette[16];
i32 spare_count;
const u8 spare_palette[16];

global const u8 *first_color = &palette[0];
global i32 count_samples() { return sample_count; }
