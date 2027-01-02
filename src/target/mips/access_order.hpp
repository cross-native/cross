// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/native_backend.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/function_plan.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

// Byte ranges accessed by selected scalar stack transfers. Incoming and
// outgoing offsets have different origins, and a sibling call can rebase an
// outgoing store onto the incoming area when its frame becomes known.
struct StackAccess {
    enum class Area { Slot, Incoming, Outgoing };
    Area area;
    machine::StackSlotId slot;
    std::int64_t offset;
    unsigned bytes;
};

// The order that the memory accesses and the operations that may trap of a
// scheduling region keep. Operations that may fault run in their original
// order: one that may trap follows the previous one and every load since
// that may fault, and such a load follows the previous operation that may
// trap; earlier ones precede those transitively. A load that cannot fault
// (`faultless`) keeps no order with traps. A store follows the previous
// store, every earlier load whose bytes it may overlap, and the previous
// operation that may trap; a load follows the last store whose bytes it may
// read, and an operation that may trap follows the last store. Accesses
// overlap unless their MIR access facts keep them apart, and a load reads
// a store's bytes unless those facts or their type classes do
// (mir::may_read_written); other operations move past stores. Where no
// access can fault, stores that do not overlap have no order (`free_stores`).
class AccessOrder {
public:
    using Faultless = std::function<bool(const machine::Instruction&)>;
    explicit AccessOrder(std::span<const machine::Instruction> region,
                         Faultless faultless = {},
                         const machine::Function* allocated = nullptr,
                         std::span<const std::optional<StackAccess>> stack = {}, bool free_stores = false)
        : region_(region), faultless_(std::move(faultless)), allocated_(allocated), stack_(stack),
          free_stores_(free_stores) {}

    // Passes each earlier instruction of the region that the one at `index`
    // follows to `follows`; call it for each index in turn.
    template <typename Follows>
    void add(std::size_t index, Follows follows) {
        const auto& current = region_[index];
        const bool trapping = trap_only(current);
        const bool store = current.may_store;
        const bool faults = current.may_load &&
            (store || !faultless_ || !faultless_(current));
        if ((trapping || faults || store) && last_trapping_) {
            follows(*last_trapping_);
        }
        if (free_stores_ && (store || current.may_load)) {
            for (const auto earlier : stores_)
                if (store ? overlap(earlier, index) : reads(earlier, index)) follows(earlier);
            if (store) for (const auto load : loads_) if (overlap(load, index)) follows(load);
            (store ? stores_ : loads_).push_back(index);
        } else if (store) {
            if (!stores_.empty()) follows(stores_.back());
            // Stores form a chain. The first overlapping store orders
            // this load before every subsequent store as well.
            std::erase_if(loads_, [&](auto load) {
                if (!overlap(load, index)) return false;
                follows(load);
                return true;
            });
            stores_.push_back(index);
        } else if (current.may_load) {
            const auto last = std::find_if(
                stores_.rbegin(), stores_.rend(),
                [&](std::size_t earlier) { return reads(earlier, index); });
            if (last != stores_.rend()) follows(*last);
            loads_.push_back(index);
        } else if (trapping && !stores_.empty()) {
            follows(stores_.back());
        }
        if (trapping) {
            for (const auto load : loads_since_) follows(load);
            loads_since_.clear();
            last_trapping_ = index;
        } else if (faults) {
            loads_since_.push_back(index);
        }
    }

private:
    std::optional<bool> stack_overlap(std::size_t left, std::size_t right) const {
        if (!allocated_) return std::nullopt;
        const auto& a = stack_[left];
        const auto& b = stack_[right];
        if (!a || !b) return std::nullopt;
        if (a->area != b->area) {
            // A sibling store can address the incoming area at emission.
            return a->area != StackAccess::Area::Slot && b->area != StackAccess::Area::Slot;
        }
        if (a->area == StackAccess::Area::Slot && a->slot != b->slot) {
            const auto& x = allocated_->stack_slots[a->slot.value];
            const auto& y = allocated_->stack_slots[b->slot.value];
            if (x.address_home || y.address_home) return std::nullopt;
            if (!x.frame_color || x.frame_color != y.frame_color) return false;
        }
        return a->offset < b->offset + b->bytes && b->offset < a->offset + a->bytes;
    }

    bool overlap(std::size_t left, std::size_t right) const {
        if (region_[left].opcode == Opcode::RspSplat) return false;
        if (const auto known = stack_overlap(left, right)) return *known;
        const auto& first = region_[left].memory;
        const auto& second = region_[right].memory;
        return !first || !second || mir::may_alias(*first, *second);
    }

    // Whether the load at `load` may read what the store at `store` wrote.
    bool reads(std::size_t store, std::size_t load) const {
        if (region_[load].opcode == Opcode::RspSplat) return false; // a literal
        if (const auto known = stack_overlap(store, load)) return *known;
        const auto& first = region_[store].memory;
        const auto& second = region_[load].memory;
        return !first || !second || mir::may_read_written(*first, *second);
    }

    std::span<const machine::Instruction> region_;
    Faultless faultless_;
    const machine::Function* allocated_;
    std::span<const std::optional<StackAccess>> stack_;
    bool free_stores_{};
    std::optional<std::size_t> last_trapping_;
    std::vector<std::size_t> loads_since_;
    std::vector<std::size_t> stores_;
    std::vector<std::size_t> loads_;
};

} // namespace detail

} // namespace cross::mips
