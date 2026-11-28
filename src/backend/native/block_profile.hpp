// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/block_profile.hpp"
#include "middle/machine_ir.hpp"

#include <sstream>

namespace cross::native {

// Records final assembly labels, after block scheduling and partitioning.
// The assembler resolves the lengths after any instruction relaxation.
class BlockProfile {
public:
    BlockProfile(bool enabled, bool wide) : enabled_(enabled), width_(wide ? 8 : 4) {}

    void begin(std::ostream& code, std::string label) {
        if (!enabled_) return;
        base_ = std::move(label);
        code << base_ << ":\n";
    }

    void block(std::string label, const machine::Block& block) {
        if (!enabled_) return;
        // Include the prologue in the entry range and any pad before a
        // subsequent block in the preceding range.
        if (blocks_.empty()) label = base_;
        const auto count = block.sampled_executions();
        const auto value = count == sample::block_profile_unknown ? *count - 1
                            : count.value_or(sample::block_profile_unknown);
        blocks_.emplace_back(std::move(label), value);
    }

    void end(std::ostream& code) {
        if (blocks_.empty()) return;
        const auto end = base_ + ".end";
        code << end << ":\n";
        data_ << ".4byte " << sample::block_profile_version << ',' << blocks_.size()
              << "\n." << width_ << "byte " << base_ << '\n';
        for (std::size_t index = 0; index < blocks_.size(); ++index) {
            const auto& [label, count] = blocks_[index];
            const auto& next = index + 1 < blocks_.size() ? blocks_[index + 1].first : end;
            data_ << ".4byte " << label << '-' << base_ << ',' << next << '-' << label
                  << "\n.8byte " << count << '\n';
        }
        blocks_.clear();
    }

    void emit(std::ostream& out) const {
        if (data_.view().empty()) return;
        out << ".pushsection " << sample::block_profile_section << ",\"e\",@progbits\n"
            << ".balign " << width_ << '\n' << data_.view() << ".popsection\n";
    }

private:
    bool enabled_;
    unsigned width_;
    std::string base_;
    std::vector<std::pair<std::string, std::uint64_t>> blocks_;
    std::ostringstream data_;
};

} // namespace cross::native
