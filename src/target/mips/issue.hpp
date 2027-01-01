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
#define RULE(id, name, max) id,
#include "target/mips/schedule.def"
#undef RULE
#undef PAIR
#undef PIPE
};

inline bool pair_schedule(const Subtarget& cpu) {
    return cpu.issue_width() == 2 && !cpu.schedule().empty();
}

struct IssueTime {
    unsigned at{};
    bool paired{};
};

// A second word either fits the open cycle or starts a new one. In
// lockstep mode a legal pair waits together for both sets of inputs.
class PairIssue {
public:
    explicit PairIssue(const Subtarget& cpu) : costs_(cpu.schedule()) {}

    unsigned cost(IssueClass key) const { return costs_[index(key)]; }

    IssueTime start(IssueClass kind, unsigned ready, bool conflict, bool store) const {
        ready = std::max(ready, available_[index(kind)]);
        const auto join = open_ && !conflict && pair(first_, kind);
        const auto probe = [&](bool paired) {
            const auto start = std::max(paired ? last_ : next_, ready);
            auto at = start;
            if (store || (paired && store_)) {
                const auto blocked = paired ? blocked_ : blocked_ | load_;
                while (at - last_ < 32 && (blocked & (1U << (at - last_)))) ++at;
            }
            return IssueTime{at, paired};
        };
        if (join) {
            const auto together = probe(true);
            if (together.at == last_ || cost(IssueClass::Lockstep)) return together;
        }
        return probe(false);
    }

    void issue(IssueClass kind, IssueTime time, unsigned interval, bool load, bool store) {
        const auto [at, paired] = time;
        if (paired && interval_ > 1) available_[index(first_)] = at + interval_;
        if (interval > 1) available_[index(kind)] = at + interval;
        if (const auto distance = cost(IssueClass::LoadDistance)) {
            // Bit i blocks a store i cycles after last_. Keep the open
            // load separate until the pair's actual issue time is known.
            if (!paired) blocked_ |= load_;
            blocked_ = at - last_ >= 32 ? 0 : blocked_ >> (at - last_);
            load_ = load || (paired && load_) ? 1U << distance : 0;
            store_ = store;
        }
        next_ = at + (paired ? pair(first_, kind) : 1U);
        last_ = at;
        interval_ = interval;
        const auto branch = kind == IssueClass::Branch && cost(IssueClass::BranchLast);
        open_ = !paired && !branch && !slot_ && !single_;
        slot_ = branch;
        single_ = false;
        first_ = kind;
    }

    void taken(unsigned pc) {
        next_ += cost(IssueClass::TakenDelay);
        open_ = false;
        single_ = pc & ((1U << cost(IssueClass::TargetAlign)) - 1);
    }

    unsigned cycle() const { return next_; }

    unsigned store_blocks() const {
        return next_ - last_ < 32 ? (blocked_ | load_) >> (next_ - last_) : 0;
    }

    unsigned pair(IssueClass a, IssueClass b) const {
        if ((cost(a) | cost(b)) != 3) return 0;
        using enum IssueClass;
#define PIPE(id, name)
#define PAIR(first, second, name)                                                       \
        if ((a == first && b == second) || (a == second && b == first))                \
            return cost(first##second);
#define RULE(id, name, max)
#include "target/mips/schedule.def"
#undef RULE
#undef PAIR
#undef PIPE
        return 1;
    }

private:
    static constexpr unsigned index(IssueClass kind) { return static_cast<unsigned>(kind); }

    std::span<const unsigned> costs_;
    std::array<unsigned, static_cast<unsigned>(IssueClass::Wide) + 1> available_{};
    unsigned next_{}, last_{}, interval_{}, blocked_{}, load_{};
    bool open_{}, store_{}, slot_{}, single_{};
    IssueClass first_{};
};

} // namespace cross::mips::detail
