// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// shared_value is the app group's global.
u32 bump();
u32 shared_value();
global u32 lib_bump() { return bump() + shared_value() * 100; }
