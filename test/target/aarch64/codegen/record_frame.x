// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../../../backend/native/record_boundaries.x"

global i32 test_main() { return record_boundaries_entry() == 1 ? 0 : 1; }
