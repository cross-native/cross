// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <string_view>

namespace cross::native {

// One entry per issued word. Times are zero based, store reservations
// are relative to before. Charge a pair's waits to its first word.
struct IssueLine {
    std::size_t record{};
    unsigned before{}, start{}, scalar{}, coprocessor{}, blocked{}, hold{};
    bool store{}, second{};

    std::string_view cause(unsigned at, bool busy, std::string_view bank) const {
        if (at < scalar) return "scalar";
        if (at < coprocessor) return bank;
        if (store && busy) return "memory";
        return {};
    }

    std::string comment(unsigned base, bool entry, std::string_view bank, const IssueLine* partner) const {
        std::string result = "\t# clock " + std::to_string(start - base + 1);
        if (partner) result += " pair 1";
        if (second) result += " pair 2";
        const auto wait = [&](unsigned count, std::string_view why) {
            if (count) result += " wait " + std::to_string(count) + " " + std::string(why);
        };
        if (entry) wait(before - base, "branch");
        // An older word takes precedence when both are stalled. A
        // memory conflict can interrupt a longer wait in its partner.
        if (!second && start > before) {
            std::string_view previous;
            unsigned since = before;
            for (auto at = before; at < start; ++at) {
                const bool busy = at - before < 32 && (blocked & (1U << (at - before)));
                auto why = cause(at, busy, bank);
                if (why.empty() && partner) why = partner->cause(at, busy, bank);
                if (why.empty()) why = "pipe";
                if (previous == why) continue;
                wait(at - since, previous);
                previous = why;
                since = at;
            }
            wait(start - since, previous);
        }
        if (hold) result += " hold " + std::to_string(hold) + " pipe";
        return result;
    }
};

} // namespace cross::native
