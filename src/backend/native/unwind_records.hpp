// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/frame_cfi.hpp"
#include "model/unwind.hpp"
#include "target/subtarget.hpp"

namespace cross::native {

[[nodiscard]] std::string unwind_label_prefix(ObjectFormat format, const hir::Function& entity);

// Resolve model spellings to the numbering used by a target's frame layout
// or by its CFI. Unlisted saves follow the listed group in stable order.
using UnwindRegister = std::function<std::optional<unsigned>(std::string_view)>;

class SaveOrder {
public:
    SaveOrder(const UnwindEntry& entry, const UnwindRegister& number, bool downward = false);
    [[nodiscard]] std::size_t rank(unsigned reg) const;
    [[nodiscard]] bool listed(unsigned reg) const { return rank(reg) < order_.size(); }
private:
    std::vector<unsigned> order_;
};

// Start a row only at the next instruction. Several simultaneous changes
// (a pair transfer, or the transition to the next block) form one boundary.
class UnwindRecords {
public:
    UnwindRecords(const UnwindEntry& entry, ObjectFormat format, Diagnostics& diagnostics,
                  SourceLocation location, unsigned sp, unsigned ra, const UnwindRegister& number,
                  std::optional<std::int64_t> incoming_ra = {});
    void begin(std::ostream& out, std::string stem, const CfiState& body, bool asynchronous);
    void instruction(std::ostream& out, const CfiState& state);
    void end(std::ostream& out, std::string_view symbol, bool auto_align = false);

private:
    void error(const std::string& message);
    void row(std::ostream& out, const CfiState& state, std::size_t index);
    std::string label(std::size_t index) const;

    const UnwindEntry& entry_;
    ObjectFormat format_;
    Diagnostics& diagnostics_;
    SourceLocation location_;
    unsigned ra_;
    std::optional<std::int64_t> incoming_ra_;
    std::vector<unsigned> cfa_, frame_, registers_;
    std::vector<std::optional<unsigned>> field_registers_;
    std::string stem_;
    std::vector<CfiState> states_;
    bool failed_{};
};

} // namespace cross::native
