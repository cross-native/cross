// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static u32 scale<u32 K>(u32 value) { return value * K; }

global u32 bad() { return scale<2>(missing(1) + 1); }
