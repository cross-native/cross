// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

namespace cross {

// Gives the memory of freed objects back to the system, except what threads
// that still run keep for themselves. For the end of a phase that freed much.
void release_unused_memory();

} // namespace cross
