// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

u32 bump();
global u32 app_bump() { return bump(); }
global u32 shared_value() { return 7; }
