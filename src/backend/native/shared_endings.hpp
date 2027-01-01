// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"
#include "middle/assembly.hpp"
#include "common/options.hpp"
#include "target/subtarget.hpp"

namespace cross::native {
class DebugInfo;

inline bool merge_frames(const CompilerOptions& o) {
    return !o.function_sections && !o.section_group && !o.unwind_records &&
        (o.optimize_for == OptimizationGoal::Size || o.optimize_for == OptimizationGoal::MinimumSize) &&
        resolved_bool(o, "f.merge-frames") && resolved_bool(o, "f.merge-function-tails");
}

// Target printers delimit independent words and identify returns and
// legal delay-slot fillers while serializing their final layout.
class EndingRecorder {
public:
    void begin(const machine::Function&, const hir::Function&, const CompilerOptions&,
               unsigned alignment, unsigned reach, unsigned cost, const char* jump,
               const char* delay = nullptr, unsigned unit = 4);
    void block(const machine::Block&);
    void barrier() { pending_.clear(); }
    void word(std::streamoff start, std::streamoff end, unsigned bytes, bool slot = false);
    void finish();
    mir::Endings take() { return std::move(result_); }
    bool active() const { return result_.jump; }
private:
    mir::Endings result_;
    std::vector<mir::EndWord> pending_;
    std::vector<std::uint64_t> estimated_;
    bool cold_{}, cold_function_{}, whole_{};
};

void share_endings(std::vector<mir::FunctionAssembly>&, const hir::Module&,
                   const CompilerOptions&, ObjectFormat, DebugInfo&);

} // namespace cross::native
