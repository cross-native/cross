// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Range { u32 lower; u32 upper; };
global struct Range *current_range = (struct Range *)0;
global u16 *last_word = (u16 *)-1;
