// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 main_helper(in u32 x);
static u32 local_twice(in u32 x) { return x + x; }
global u32 overlay_entry(in u32 x) { return main_helper(local_twice(x)); }
