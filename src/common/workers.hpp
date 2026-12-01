// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <functional>

namespace cross {

// The number of indices that can run at once, including the caller.
std::size_t worker_count(std::size_t count, unsigned jobs);

// Includes the calling thread. Each index runs once, and all work has
// finished when this returns. Callers publish results in index order.
void run_jobs(std::size_t count, unsigned jobs,
              const std::function<void(std::size_t)>& run);

void run_on_compiler_stack(void (*run)(void*), void* data);

} // namespace cross
