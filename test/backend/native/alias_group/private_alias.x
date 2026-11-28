// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

i32 alternate(i32 n);
i32 alternate(i32 n) [[weak, alias("step")]];
global i32 step(i32 n) { return n + 1; }
