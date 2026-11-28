// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global const u8 *saved = "alphabet";
global const u8 named[] = "alphabet";
global const u8 *same() { return "alpha" "bet"; }
global const u8 *different() { return "alphabetic"; }
global const u8 *interior() { return "a\0b"; }
global const u8 *empty_string() { return ""; }
