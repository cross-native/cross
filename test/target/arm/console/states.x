// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
[[target("thumb"), noinline]]
global u32 step(u32 x) { return 3*x + 1; }
global u32 (*volatile next)(u32) = step;

[[target("no-thumb"), section(".iwram"), noinline]]
global u32 fast(u32 x) { return step(x) + next(x + 1); }
global u32 (*volatile dispatch)(u32) = fast;

global u32 compute() { return fast(4) + dispatch(6); }
