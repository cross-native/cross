// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <vector>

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

// The same pipe clock as the final pass, with SSA producers in place
// of physical registers. A tied partial write orders with the preserved
// input, but only its explicit sources have to be ready.
struct ValueIssue {
    IssueClass kind{IssueClass::Alu};
    unsigned latency{}, interval{}, reads{}, writes{}, clears{}, repeats{1};
    // Units that the operation writes unless the code needs them.
    unsigned spoils{};
    bool load{}, store{}, copy{};
    std::vector<std::size_t> inputs;
    // In a loop of one block, inputs from the pass before.
    std::vector<std::size_t> carried;
};

class ValueClock {
public:
    ValueClock(const Subtarget& cpu, std::span<const ValueIssue> ops)
        : pipes_(cpu), ops_(ops), ready_(ops.size()), last_(ops.size()) {}

    IssueTime start(std::size_t i) const {
        const auto& op = ops_[i];
        if (op.copy) return {pipes_.cycle()};
        unsigned ready = 0;
        for (auto input : op.inputs) ready = std::max(ready, ready_[input]);
        if (!earlier_.empty()) for (auto input : op.carried) ready = std::max(ready, earlier_[input]);
        const bool conflict = last_ < ops_.size() &&
            ((ops_[last_].writes & (op.reads | op.writes)) || std::ranges::find(op.inputs, last_) != op.inputs.end());
        return pipes_.start(op.kind, ready, conflict, op.store);
    }

    void issue(std::size_t i) {
        const auto& op = ops_[i];
        if (op.copy) {
            for (auto input : op.inputs) ready_[i] = std::max(ready_[i], ready_[input]);
            return;
        }
        auto time = start(i);
        if (time.paired) ready_[last_] += time.at + 1 - pipes_.cycle();
        pipes_.issue(op.kind, time, op.interval, op.load, op.store);
        for (unsigned n = 1; n < op.repeats; ++n) {
            time = pipes_.start(op.kind, 0, true, op.store);
            pipes_.issue(op.kind, time, op.interval, op.load, op.store);
        }
        ready_[i] = time.at + op.latency;
        last_ = i;
    }

    unsigned cycle() const { return pipes_.cycle(); }
    unsigned ready(std::size_t i) const { return ready_[i]; }

    // The next pass of a loop, behind a branch and its slot.
    void repeat() {
        for (const auto kind : {IssueClass::Branch, IssueClass::Alu})
            pipes_.issue(kind, pipes_.start(kind, 0, true, false), 1, false, false);
        pipes_.taken(0);
        earlier_ = ready_;
        last_ = ops_.size();
    }

private:
    PairIssue pipes_;
    std::span<const ValueIssue> ops_;
    std::vector<unsigned> ready_, earlier_;
    std::size_t last_;
};

} // namespace cross::mips::detail
