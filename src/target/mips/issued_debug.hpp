// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "backend/native/debug_info.hpp"
#include "target/mips/hazards.hpp"

#include <functional>
#include <memory>
#include <sstream>

namespace cross::mips::detail {

// Ordinary directive offsets remain the scheduling coordinate. Marks
// distinguish instruction and label boundaries at the same byte offset.
class IssuedDebug {
public:
    explicit IssuedDebug(native::DebugInfo* info) : info_(info) {}
    using State = native::DebugInfo::LocationState;

    void locations(State state, std::optional<State> writing) {
        writing_ = writing && *writing != state ? std::make_shared<State>(std::move(*writing)) : nullptr;
        if (!locations_ || *locations_ != state) locations_ = std::make_shared<State>(std::move(state));
    }

    void split() { locations_.reset(); writing_.reset(); }

    std::size_t mark(std::streamoff offset) {
        entries_.emplace_back().offset = offset;
        return entries_.size() - 1;
    }

    std::size_t word(std::streamoff offset, SourceLocation location,
                     std::optional<mir::InlineSiteId> site, bool padding) {
        const auto index = mark(offset);
        if (info_) entries_[index].row.emplace(Row{location, site, locations_});
        if (!padding && writing_) locations_ = std::move(writing_);
        last_word_ = index;
        return index;
    }

    void fixed(std::streamoff offset, std::function<void(std::ostream&)> write) {
        entries_[mark(offset)].fixed = std::move(write);
    }

    // Save serialized frame text at its writer. A frame effect takes
    // effect immediately after its word, including when that word moves.
    template<class Writer>
    void frame(std::streamoff offset, bool after_word, Writer write) {
        const auto first = frames_.view().size();
        write(frames_);
        const auto last = frames_.view().size();
        if (first == last) return;
        if (after_word && last_word_ && entries_[*last_word_].offset == offset)
            entries_[*last_word_].frame.emplace_back(first, last);
        else
            fixed(offset, [this, first, last](std::ostream& out) {
                out << frames_.view().substr(first, last - first);
            });
    }

    void finish(std::ostringstream& directives, std::span<PlannedCode> code);

private:
    struct Row {
        SourceLocation location;
        std::optional<mir::InlineSiteId> site;
        std::shared_ptr<const State> locations;
    };
    struct Entry {
        std::streamoff offset;
        std::optional<Row> row;
        std::function<void(std::ostream&)> fixed;
        std::vector<std::pair<std::size_t, std::size_t>> frame;
        std::streamoff materialized{};
        bool present{};
    };
    native::DebugInfo* info_;
    std::shared_ptr<const State> locations_, writing_;
    std::vector<Entry> entries_;
    std::ostringstream frames_;
    std::optional<std::size_t> last_word_;
};

} // namespace cross::mips::detail
