// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <span>

namespace cross::mips::detail {

enum class IssueClass : unsigned {
#define PIPE(id, name) id,
#define PAIR(first, second, name) first##second,
#include "target/mips/schedule.def"
#undef PAIR
#undef PIPE
};

inline bool pair_schedule(const Subtarget& cpu) {
    return cpu.issue_width() == 2 && !cpu.schedule().empty();
}

// The second word can use either free pipe. If it must wait, it
// becomes the first word of the next cycle.
class PairIssue {
public:
    explicit PairIssue(const Subtarget& cpu) : costs_(cpu.schedule()) {}

    unsigned start(IssueClass kind, unsigned ready) const {
        ready = std::max(ready, available_[index(kind)]);
        if (open_ && ready < next_ && pair(first_, kind)) return next_ - 1;
        return std::max(next_, ready);
    }

    void issue(IssueClass kind, unsigned at, unsigned interval) {
        if (interval > 1) available_[index(kind)] = at + interval;
        open_ = at >= next_;
        next_ = at + (open_ ? 1U : pair(first_, kind));
        first_ = kind;
    }

    unsigned earliest() const { return next_ - open_; }
    unsigned cycle() const { return next_; }

private:
    static constexpr unsigned index(IssueClass kind) { return static_cast<unsigned>(kind); }

    unsigned pair(IssueClass a, IssueClass b) const {
        if ((costs_[index(a)] | costs_[index(b)]) != 3) return 0;
        using enum IssueClass;
#define PIPE(id, name)
#define PAIR(first, second, name)                                                       \
        if ((a == first && b == second) || (a == second && b == first))                \
            return costs_[index(first##second)];
#include "target/mips/schedule.def"
#undef PAIR
#undef PIPE
        return 1;
    }

    std::span<const unsigned> costs_;
    std::array<unsigned, static_cast<unsigned>(IssueClass::Wide) + 1> available_{};
    unsigned next_{};
    bool open_{};
    IssueClass first_{};
};

} // namespace cross::mips::detail
