// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A static function that only an item calls is used.
static u32 three() { return 3; }

$::eval(three());
