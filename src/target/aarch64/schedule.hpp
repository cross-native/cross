// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace cross {
struct CompilerOptions;
class Subtarget;
namespace machine { struct Function; }
namespace native { struct RegisterFile; struct CallPreservation; }

namespace aarch64 {

enum class RangeSelect { Separate, Chained, Mask };
unsigned reload_latency(const Subtarget& subtarget, unsigned fallback);
bool prefer_address_step(const Subtarget& subtarget);
RangeSelect range_select(const Subtarget& subtarget);
bool schedule_values(machine::Function& function, const Subtarget& subtarget,
                     const native::RegisterFile& file, const native::CallPreservation& own);
void schedule_words(machine::Function& function, const Subtarget& subtarget, const CompilerOptions& options);

} // namespace aarch64
} // namespace cross
