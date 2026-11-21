// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "middle/machine_ir.hpp"

#include <iostream>

using namespace cross::machine;

int main() {
    Function function;
    const auto add = [&](unsigned size, unsigned alignment) {
        StackSlot slot;
        slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
        slot.size = size;
        slot.alignment = alignment;
        function.stack_slots.push_back(slot);
    };
    add(4, 4);
    add(8, 32);
    add(8, 8);
    add(4, 16);
    add(4, 4);
    add(1, 1);
    add(8, 8);
    add(16, 16);
    add(1, 1);
    // One color must reserve the largest size and alignment even when its
    // smaller member comes first. Elided and fixed homes stay untouched.
    function.stack_slots[6].frame_color = 0;
    function.stack_slots[7].frame_color = 0;
    function.stack_slots[8].elided = true;
    function.stack_slots[5].frame_offset = -8;
    std::vector<StackSlotId> order = {{0}, {1}, {2}, {3}, {4}, {6}, {7}, {8}};
    const auto end = place_frame_slots(function, order, 4);
    const int expected[] = {4, 32, 8, 16, 20, -8, 48, 48};
    bool ok = end == 64 && !function.stack_slots[8].frame_offset;
    for (unsigned id = 0; id < 8; ++id) {
        if (function.stack_slots[id].frame_offset != expected[id]) {
            std::cerr << "unexpected offset for slot " << id << '\n';
            ok = false;
        }
    }
    // A second run must reproduce every offset, regardless of old offsets.
    ok = place_frame_slots(function, order, 4) == end && ok;
    for (unsigned id = 0; id < 8; ++id) {
        ok = function.stack_slots[id].frame_offset == expected[id] && ok;
    }
    return ok ? 0 : 1;
}
