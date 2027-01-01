// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
global i32 item = 9;
[[thread_local, tls_model("local-dynamic")]] global i32 value = 12;
global i32 sum() { return item + value; }
[[thread_local, tls_model("global-dynamic")]] global i32 extra = 3;
global i32 total() { return sum() + extra; }
