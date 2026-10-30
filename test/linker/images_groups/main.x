// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 overlay_entry(in u32 x);
global u32 main_helper(in u32 x) { return x * 3u32; }
global u32 boot(in u32 x) { return overlay_entry(x) + 1u32; }
