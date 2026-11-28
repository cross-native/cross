// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ports.xh"
[[link_name("adjust_left")]] global i32 left_impl(i32 n) { return n + 3; }
[[link_name("adjusted_left"), weak, alias("adjust_left")]] global i32 sample_left(i32 n);
[[link_name("reading_value")]] global i32 stored_reading = 17;
[[link_name("shared_reading"), weak, alias("reading_value")]] global i32 reading;
