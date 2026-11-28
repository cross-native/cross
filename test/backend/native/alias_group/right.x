// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ports.xh"
[[link_name("adjust_right")]] global i32 right_impl(i32 n) { return n * 5; }
[[link_name("adjusted_right"), weak, alias("adjust_right")]] global i32 sample_right(i32 n);
