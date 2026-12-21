// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace cross {
class Subtarget;
namespace machine { struct Function; }

namespace aarch64 {

enum class RangeSelect { Separate, Chained, Mask };
RangeSelect range_select(const Subtarget& subtarget);
void schedule_words(machine::Function& function, const Subtarget& subtarget, bool rename);

} // namespace aarch64
} // namespace cross
