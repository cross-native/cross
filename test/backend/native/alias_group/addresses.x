// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global i32 anchor;
global uptr location = (uptr)$::eval(&anchor != (i32 *)0);
global i32 *empty = (i32 *)0;
global u8 *limit = (u8 *)-1;
