// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_analysis.hpp"
#include "common/integer_semantics.hpp"

#include <algorithm>
#include <bit>
#include <limits>
#include <utility>
#include <unordered_set>
#include <unordered_map>

namespace cross::mir {

std::optional<LocalAddress> LocalPointerTargets::definite() const {
    if (!unknown && addresses.size() == 1 && addresses.front().bytes)
        return addresses.front();
    return std::nullopt;
}

namespace {

void join_targets(LocalPointerTargets& into, const LocalPointerTargets& from) {
    into.unknown |= from.unknown;
    for (const auto& address : from.addresses) {
        if (std::find(into.addresses.begin(), into.addresses.end(), address) == into.addresses.end())
            into.addresses.push_back(address);
    }
    std::sort(into.addresses.begin(), into.addresses.end(), [](const auto& a, const auto& b) {
        return a.slot.value != b.slot.value ? a.slot.value < b.slot.value : a.bytes < b.bytes;
    });
    // A loop may keep advancing a pointer. Bound exact displacements per cell
    // while preserving the cell as a possible source of uninitialized reads.
    std::vector<LocalAddress> widened;
    for (std::size_t begin = 0; begin < into.addresses.size();) {
        auto end = begin + 1;
        while (end < into.addresses.size() && into.addresses[end].slot == into.addresses[begin].slot) ++end;
        if (!into.addresses[begin].bytes || end - begin > 8)
            widened.push_back({into.addresses[begin].slot, std::nullopt});
        else for (auto index = begin; index < end; ++index) widened.push_back(into.addresses[index]);
        begin = end;
    }
    into.addresses = std::move(widened);
}

std::optional<IntegerType> local_integer_type(const hir::Module& module,
                                             const TargetInfo& target, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind != hir::Type::Kind::Builtin || type.builtin < BuiltinType::Bool ||
        type.builtin > BuiltinType::Uptr) return std::nullopt;
    const auto size = hir::layout_size(module, id, target);
    if (!size || *size > 16) return std::nullopt;
    const bool signed_type = type.builtin == BuiltinType::I8 || type.builtin == BuiltinType::I16 ||
        type.builtin == BuiltinType::I32 || type.builtin == BuiltinType::I64 ||
        type.builtin == BuiltinType::I128 || type.builtin == BuiltinType::Iptr;
    return IntegerType{static_cast<unsigned>(*size * 8), signed_type, type.builtin == BuiltinType::Bool};
}

std::optional<UInt128> local_integer_constant(const ManagedFunction& function,
    const hir::Module& module, const TargetInfo& target, ValueId id, unsigned depth = 0) {
    if (depth >= 32 || id.value >= function.values.size()) return std::nullopt;
    const auto& value = function.values[id.value];
    const auto type = local_integer_type(module, target, value.type);
    if (!type) return std::nullopt;
    if (value.kind == ValueKind::ConstantInteger)
        return mask_to(UInt128{value.integer, value.integer_high}, type->bits);
    if (value.operands.empty()) return std::nullopt;
    const auto left = local_integer_constant(function, module, target, value.operands[0], depth + 1);
    if (!left) return std::nullopt;
    if (value.kind == ValueKind::Cast) {
        const auto from = local_integer_type(module, target, function.values[value.operands[0].value].type);
        if (from) return convert_integer(*left, *from, *type);
    }
    IntegerOperation operation;
    UInt128 a = *left;
    UInt128 b;
    if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::Negate) {
        operation = IntegerOperation::Subtract;
        a = {};
        b = *left;
    } else if (value.kind == ValueKind::Binary && value.operands.size() == 2 &&
               (value.binary == BinaryOperation::Add || value.binary == BinaryOperation::Subtract ||
                value.binary == BinaryOperation::Multiply)) {
        const auto right = local_integer_constant(function, module, target, value.operands[1], depth + 1);
        if (!right) return std::nullopt;
        b = *right;
        operation = value.binary == BinaryOperation::Add ? IntegerOperation::Add
            : value.binary == BinaryOperation::Subtract ? IntegerOperation::Subtract : IntegerOperation::Multiply;
    } else return std::nullopt;
    const auto result = checked_integer_operation(operation, a, b, *type);
    return result.error == IntegerError::None ? std::optional<UInt128>(result.value) : std::nullopt;
}

} // namespace

LocalPointerTargets LocalPointerAnalysis::indexed(ValueId base, ValueId index) const {
    auto result = targets(base);
    const auto& pointer = module_.type(function_.values[base.value].type);
    const auto scale = pointer.pointee ? hir::layout_size(module_, *pointer.pointee, target_) : std::nullopt;
    const auto integer = local_integer_constant(function_, module_, target_, index);
    const auto type = local_integer_type(module_, target_, function_.values[index.value].type);
    const bool negative = integer && type && integer_negative(*integer, *type);
    const auto magnitude = integer && type ? (negative ? mask_to(negate(*integer), type->bits) : *integer) : UInt128{};
    for (auto& address : result.addresses) {
        if (!address.bytes || !integer || !type || !scale || *scale == 0 || magnitude.high ||
            magnitude.low > std::numeric_limits<std::uint64_t>::max() / *scale) {
            address.bytes.reset();
            continue;
        }
        const auto delta = magnitude.low * *scale;
        if (negative ? delta > *address.bytes : delta > std::numeric_limits<std::uint64_t>::max() - *address.bytes)
            address.bytes.reset();
        else if (negative) *address.bytes -= delta;
        else *address.bytes += delta;
    }
    LocalPointerTargets normalized;
    join_targets(normalized, result);
    return normalized;
}

LocalPointerAnalysis::LocalPointerAnalysis(const ManagedFunction& function,
    const hir::Module& module, const TargetInfo& target)
    : function_(function), module_(module), target_(target), values_(function.values.size()) {
    const LocalPointerTargets unknown{true, {}};
    const auto pointer_type = [&](hir::TypeId type) {
        return module.type(type).kind == hir::Type::Kind::Pointer;
    };
    // The state holds the targets of each pointer cell; no other cell holds
    // an address that the analysis follows.
    std::vector<std::optional<std::size_t>> pointer_cell(function.slots.size());
    std::vector<SlotId> pointer_cells;
    for (const auto& slot : function.slots) {
        if (!pointer_type(slot.type)) continue;
        pointer_cell[slot.id.value] = pointer_cells.size();
        pointer_cells.push_back(slot.id);
    }
    using State = std::vector<LocalPointerTargets>;
    std::vector<State> outgoing(function.blocks.size(), State(pointer_cells.size()));
    std::vector<bool> reached(function.blocks.size());
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& block : function.blocks) {
            State state;
            bool live = block.id == function.entry;
            if (live) state.assign(pointer_cells.size(), unknown);
            for (const auto predecessor : block.predecessors) {
                if (!reached[predecessor.value]) continue;
                if (!live) state = outgoing[predecessor.value];
                else for (std::size_t i = 0; i < state.size(); ++i)
                    join_targets(state[i], outgoing[predecessor.value][i]);
                live = true;
            }
            if (!live) continue;
            const auto memory_load = [&](const LocalPointerTargets& address) {
                LocalPointerTargets result;
                result.unknown = address.unknown;
                for (const auto& cell : address.addresses) {
                    if (const auto index = pointer_cell[cell.slot.value]; index && cell.bytes == 0)
                        join_targets(result, state[*index]);
                    else result.unknown = true;
                }
                return result;
            };
            for (const auto id : block.values) {
                const auto& value = function.values[id.value];
                LocalPointerTargets call_targets;
                if (value.kind == ValueKind::Call) {
                    for (const auto& argument : value.call_arguments) {
                        if (argument.value) join_targets(call_targets, targets(*argument.value));
                        if (argument.cell && pointer_cell[argument.cell->value])
                            join_targets(call_targets, state[*pointer_cell[argument.cell->value]]);
                    }
                    // Unknown callees can copy any reachable address into a
                    // pointer cell or their pointer result. Retain those may
                    // targets even though no definite result can be proved.
                    bool expanded = true;
                    while (expanded) {
                        auto next = call_targets;
                        for (const auto& address : call_targets.addresses)
                            if (const auto index = pointer_cell[address.slot.value])
                                join_targets(next, state[*index]);
                        expanded = next != call_targets;
                        call_targets = std::move(next);
                    }
                    call_targets.unknown = true;
                }
                if (pointer_type(value.type)) {
                    LocalPointerTargets result = unknown;
                    if (value.kind == ValueKind::SlotAddress && value.slot)
                        result = {false, {{*value.slot, 0}}};
                    else if (value.kind == ValueKind::Load && value.slot && pointer_cell[value.slot->value])
                        result = state[*pointer_cell[value.slot->value]];
                    else if (value.kind == ValueKind::PointerLoad && !value.operands.empty())
                        result = memory_load(targets(value.operands[0]));
                    else if (value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
                             value.operands.size() == 1 && pointer_type(function.values[value.operands[0].value].type))
                        result = targets(value.operands[0]);
                    else if (value.kind == ValueKind::IndexedAddress && value.operands.size() == 2)
                        result = indexed(value.operands[0], value.operands[1]);
                    else if (value.kind == ValueKind::Select && value.operands.size() == 3) {
                        result = targets(value.operands[1]);
                        join_targets(result, targets(value.operands[2]));
                    } else if (value.kind == ValueKind::Call) result = call_targets;
                    else if (value.kind == ValueKind::Phi) {
                        result = {};
                        for (const auto& incoming : value.incoming)
                            if (reached[incoming.predecessor.value]) join_targets(result, targets(incoming.value));
                    }
                    if ((value.kind == ValueKind::Load || value.kind == ValueKind::PointerLoad) &&
                        (value.is_volatile_access || module.type(value.type).is_volatile ||
                         module.type(value.type).is_atomic)) result.unknown = true;
                    auto merged = targets(id);
                    join_targets(merged, result);
                    if (merged != values_[id.value]) {
                        values_[id.value] = std::move(merged);
                        changed = true;
                    }
                }
                const auto own = value.slot ? pointer_cell[value.slot->value] : std::nullopt;
                if (value.kind == ValueKind::LifetimeStart || value.kind == ValueKind::LifetimeEnd) {
                    if (own) state[*own] = unknown;
                } else if (value.kind == ValueKind::Store && !value.operands.empty()) {
                    if (own) state[*own] = targets(value.operands[0]);
                }
                else if ((value.kind == ValueKind::PointerStore ||
                          (value.kind == ValueKind::Atomic && value.atomic != AtomicOperation::Load &&
                           value.atomic != AtomicOperation::ThreadFence && value.atomic != AtomicOperation::SignalFence)) &&
                         !value.operands.empty()) {
                    const auto& address = targets(value.operands[0]);
                    const auto exact = address.definite();
                    for (std::size_t index = 0; index < pointer_cells.size(); ++index) {
                        const auto& slot = function.slots[pointer_cells[index].value];
                        const bool possible = std::any_of(address.addresses.begin(), address.addresses.end(),
                            [&](const auto& part) { return part.slot == slot.id; });
                        if (!possible && !(address.unknown && slot.address_taken)) continue;
                        const bool full_pointer = value.kind == ValueKind::PointerStore && !value.bit_field_region &&
                            value.operands.size() == 2 && pointer_type(function.values[value.operands[1].value].type);
                        if (full_pointer && exact && exact->slot == slot.id && exact->bytes == 0)
                            state[index] = targets(value.operands[1]);
                        else {
                            // A partial or ambiguous overwrite may destroy the old
                            // value; never retain it as a must-alias fact.
                            state[index].unknown = true;
                            if (full_pointer) join_targets(state[index], targets(value.operands[1]));
                        }
                    }
                } else if (value.kind == ValueKind::Call) {
                    for (std::size_t index = 0; index < pointer_cells.size(); ++index)
                        if (function.slots[pointer_cells[index].value].address_taken)
                            join_targets(state[index], call_targets);
                    for (const auto& argument : value.call_arguments)
                        if (argument.cell && pointer_cell[argument.cell->value])
                            join_targets(state[*pointer_cell[argument.cell->value]], call_targets);
                }
            }
            if (!reached[block.id.value] || outgoing[block.id.value] != state) {
                reached[block.id.value] = true;
                outgoing[block.id.value] = std::move(state);
                changed = true;
            }
        }
    }
}

const LocalPointerTargets& LocalPointerAnalysis::targets(ValueId value) const {
    static const LocalPointerTargets unknown{true, {}};
    return value.value < values_.size() ? values_[value.value] : unknown;
}

namespace {

class SlotSet {
public:
    explicit SlotSet(std::size_t count = 0) : words_((count + 63) / 64) {}
    void insert(std::size_t index) { words_[index / 64] |= std::uint64_t{1} << (index % 64); }
    void erase(std::size_t index) { words_[index / 64] &= ~(std::uint64_t{1} << (index % 64)); }
    bool empty() const { return std::ranges::all_of(words_, [](auto word) { return word == 0; }); }
    void join(const SlotSet& other) {
        for (std::size_t word = 0; word < words_.size(); ++word) words_[word] |= other.words_[word];
    }
    // The members that `other` lacks.
    [[nodiscard]] SlotSet without(const SlotSet& other) const {
        auto result = *this;
        for (std::size_t word = 0; word < words_.size(); ++word) result.words_[word] &= ~other.words_[word];
        return result;
    }
    template <typename Visit>
    void each(Visit visit) const {
        for (std::size_t word = 0; word < words_.size(); ++word) {
            for (auto bits = words_[word]; bits != 0; bits &= bits - 1)
                visit(word * 64 + static_cast<std::size_t>(std::countr_zero(bits)));
        }
    }
    friend bool operator==(const SlotSet&, const SlotSet&) = default;

private:
    std::vector<std::uint64_t> words_;
};

} // namespace

std::vector<bool> calls_with_live_frame_addresses(const ManagedFunction& function,
                                                  const hir::Module& module) {
    using enum ValueKind;
    std::vector<bool> result(function.values.size());
    std::vector<bool> addressed(function.slots.size());
    std::vector<bool> starts(function.slots.size());
    bool reentry = std::ranges::any_of(function.labels, &ManagedLabel::external);
    for (const auto& value : function.values) {
        // A sibling call reuses the area holding incoming arguments.
        if (value.kind == StackAddress || value.parameter_stack_address)
            return std::vector<bool>(result.size(), true);
        if (value.kind == LifetimeStart) starts[value.slot->value] = true;
        if (value.kind == SlotAddress) addressed[value.slot->value] = true;
        if (value.kind != Call) continue;
        if (value.callee && module.function(*value.callee).returns_twice()) reentry = true;
        for (const auto& argument : value.call_arguments)
            if (argument.cell) addressed[argument.cell->value] = true;
    }
    if (std::ranges::none_of(addressed, std::identity{})) return result;
    // A jump can bypass a distinct object's declaration. Without a reliable
    // start, or with nonlocal reentry, assume the object is always live.
    for (const auto& slot : function.slots)
        if (addressed[slot.id.value] && (reentry || slot.distinct || !starts[slot.id.value]))
            return std::vector<bool>(result.size(), true);

    // An address can reach the callee through memory, even without pointer
    // arguments. Track the object's lifetime, since the address computation
    // itself can be hoisted out of the scope or loop that creates it.
    std::vector<SlotSet> outgoing(function.blocks.size(), SlotSet(addressed.size()));
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& block : function.blocks) {
            SlotSet live(addressed.size());
            for (const auto pred : block.predecessors) live.join(outgoing[pred.value]);
            for (const auto id : block.values) {
                const auto& value = function.values[id.value];
                if (value.kind == LifetimeStart && addressed[value.slot->value])
                    live.insert(value.slot->value);
                if (value.kind == LifetimeEnd) live.erase(value.slot->value);
                if (value.kind == Call) result[id.value] = !live.empty();
            }
            if (live != outgoing[block.id.value]) {
                outgoing[block.id.value] = std::move(live);
                changed = true;
            }
        }
    }
    return result;
}

SlotConflicts slot_conflicts(const ManagedFunction& function, const hir::Module& module,
                             StackReuse reuse) {
    SlotConflicts result;
    result.shared.assign(function.slots.size(), false);
    result.conflicts.resize(function.slots.size());
    if (reuse == StackReuse::None) return result;
    for (const auto& value : function.values) {
        if (value.kind == ValueKind::Call && value.callee &&
            module.function(*value.callee).returns_twice())
            return result;
    }
    // The slots that may share, and each one's position among them.
    std::vector<std::uint32_t> slots;
    std::vector<std::optional<std::size_t>> position(function.slots.size());
    for (const auto& slot : function.slots) {
        if (slot.distinct || slot.is_volatile || slot.physical_location || slot.live_on_return ||
            slot.source_parameter || slot.result || slot.rounded_alignment ||
            (reuse == StackReuse::NamedVariables && !slot.declared))
            continue;
        result.shared[slot.id.value] = true;
        position[slot.id.value] = slots.size();
        slots.push_back(slot.id.value);
    }
    const auto count = slots.size();
    if (count < 2) return result;
    // The slot each pointer points into through address arithmetic.
    std::vector<std::optional<std::size_t>> pointee(function.values.size());
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& value : function.values) {
            if (pointee[value.id.value]) continue;
            std::optional<std::size_t> slot;
            if (value.kind == ValueKind::SlotAddress && value.slot) {
                slot = position[value.slot->value];
            } else if ((value.kind == ValueKind::IndexedAddress ||
                        (value.kind == ValueKind::Cast &&
                         value.cast == CastOperation::Reinterpret)) &&
                       !value.operands.empty()) {
                slot = pointee[value.operands[0].value];
            }
            if (slot) {
                pointee[value.id.value] = slot;
                changed = true;
            }
        }
    }
    const auto names = [&](const ManagedValue& value, SlotSet& live) {
        if (value.slot && value.kind != ValueKind::LifetimeEnd) {
            if (const auto slot = position[value.slot->value]) live.insert(*slot);
        }
        const auto use = [&](ValueId id) {
            if (const auto slot = pointee[id.value]) live.insert(*slot);
        };
        for (const auto operand : value.operands) use(operand);
        for (const auto& incoming : value.incoming) use(incoming.value);
        for (const auto& argument : value.call_arguments) {
            if (argument.value) use(*argument.value);
            if (argument.cell) {
                if (const auto slot = position[argument.cell->value]) live.insert(*slot);
            }
        }
    };
    const auto terminator_names = [&](const ManagedBlock& block, SlotSet& live) {
        if (block.terminator.value) {
            if (const auto slot = pointee[block.terminator.value->value]) live.insert(*slot);
        }
    };
    // Forward: named until the lifetime ends.
    const auto forward = [&](const ManagedValue& value, SlotSet& live) {
        if (value.kind == ValueKind::LifetimeEnd && value.slot) {
            if (const auto slot = position[value.slot->value]) live.erase(*slot);
            return;
        }
        names(value, live);
    };
    // Backward: named later, after the lifetime starts. Each start cuts the
    // propagation on its path, including starts duplicated by threading.
    const auto backward = [&](const ManagedValue& value, SlotSet& live) {
        if (value.kind == ValueKind::LifetimeStart && value.slot) {
            if (const auto slot = position[value.slot->value]) live.erase(*slot);
            return;
        }
        if (value.kind != ValueKind::LifetimeEnd) names(value, live);
    };
    const auto blocks = function.blocks.size();
    std::vector<SlotSet> forward_in(blocks, SlotSet(count)), forward_out(blocks, SlotSet(count));
    std::vector<SlotSet> backward_in(blocks, SlotSet(count)), backward_out(blocks, SlotSet(count));
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& block : function.blocks) {
            SlotSet live(count);
            for (const auto predecessor : block.predecessors) live.join(forward_out[predecessor.value]);
            forward_in[block.id.value] = live;
            for (const auto id : block.values) forward(function.values[id.value], live);
            terminator_names(block, live);
            if (live != forward_out[block.id.value]) {
                forward_out[block.id.value] = std::move(live);
                changed = true;
            }
        }
        for (auto index = blocks; index-- > 0;) {
            const auto& block = function.blocks[index];
            SlotSet live(count);
            for (const auto successor : block.terminator.successors) live.join(backward_in[successor.value]);
            backward_out[index] = live;
            terminator_names(block, live);
            for (auto value = block.values.rbegin(); value != block.values.rend(); ++value)
                backward(function.values[value->value], live);
            if (live != backward_in[index]) {
                backward_in[index] = std::move(live);
                changed = true;
            }
        }
    }
    // Slots live at one point conflict: those live at a block's entry, and
    // each slot that becomes live with those live there.
    std::vector<SlotSet> conflicts(count, SlotSet(count));
    const auto meet = [&](const SlotSet& live, const SlotSet& fresh) {
        fresh.each([&](std::size_t slot) {
            conflicts[slot].join(live);
            live.each([&](std::size_t other) { conflicts[other].insert(slot); });
        });
    };
    for (const auto& block : function.blocks) {
        const auto& values = block.values;
        std::vector<SlotSet> later(values.size() + 1, SlotSet(count));
        SlotSet back = backward_out[block.id.value];
        terminator_names(block, back);
        later[values.size()] = back;
        for (auto index = values.size(); index-- > 0;) {
            backward(function.values[values[index].value], back);
            later[index] = back;
        }
        SlotSet ahead = forward_in[block.id.value];
        SlotSet live = ahead;
        live.join(later.front());
        meet(live, live);
        for (std::size_t index = 0; index <= values.size(); ++index) {
            if (index < values.size()) forward(function.values[values[index].value], ahead);
            else terminator_names(block, ahead);
            SlotSet now = ahead;
            now.join(later[index]);
            meet(now, now.without(live));
            live = std::move(now);
        }
    }
    for (std::size_t index = 0; index < count; ++index) {
        conflicts[index].each([&](std::size_t other) {
            if (other != index) result.conflicts[slots[index]].push_back(slots[other]);
        });
    }
    return result;
}

static ReturnPaths paths_to_exit(const ManagedFunction& function, const hir::Module* module) {
    return ReturnPaths(function.blocks, [&](const ManagedBlock& block) {
        const auto kind = block.terminator.kind;
        if (kind == TerminatorKind::None || kind == TerminatorKind::IndirectBranch) return true;
        if (kind != TerminatorKind::Return) return false;
        // A mandatory tail call has a syntactic return even when the
        // callee cannot return. It still needs the frame torn down.
        if (module) for (auto id : block.values) {
            const auto& value = function.values[id.value];
            if (value.must_tail && value.callee && module->function(*value.callee).noreturn()) return false;
        }
        return true;
    }, [](const ManagedBlock& block) -> const auto& { return block.terminator.successors; });
}

ReturnPaths return_paths(const ManagedFunction& function, const hir::Module& module) {
    return paths_to_exit(function, &module);
}

bool has_reachable_return(const ManagedFunction& function) {
    return paths_to_exit(function, nullptr).contains(function.entry);
}

namespace {

// Whether `value` is a floating operation that may raise an exception that
// `environment` traps.
bool may_trap_floating(const ManagedValue& value, const ManagedFunction& function,
                       const hir::Module& hir_module,
                       const floating::Environment& environment) {
    if (environment.traps == 0) return false;
    switch (value.kind) {
    case ValueKind::Unary:
        if (value.unary == UnaryOperation::Negate) return false;
        break;
    case ValueKind::Cast:
        if (value.cast == CastOperation::Reinterpret) return false;
        break;
    case ValueKind::Intrinsic:
        if (value.intrinsic == IntrinsicOperation::Fabs ||
            value.intrinsic == IntrinsicOperation::Copysign) return false;
        break;
    case ValueKind::Binary:
    case ValueKind::MachineInstruction:
        break;
    default:
        return false;
    }
    const auto floating = [&](hir::TypeId id) {
        const auto* type = &hir_module.type(id);
        if (type->kind == hir::Type::Kind::Vector && type->element)
            type = &hir_module.type(*type->element);
        if (type->kind != hir::Type::Kind::Builtin) return false;
        switch (type->builtin) {
        case BuiltinType::F32:
        case BuiltinType::F64:
        case BuiltinType::F80:
        case BuiltinType::F128:
        case BuiltinType::Fptr: return true;
        default: return false;
        }
    };
    return floating(value.type) ||
           std::any_of(value.operands.begin(), value.operands.end(), [&](ValueId operand) {
               return floating(function.values[operand.value].type);
           });
}

} // namespace

floating::ExceptionBehavior exception_behavior(const ManagedFunction& function,
                                               const hir::Module& hir_module,
                                               const floating::Environment& environment) {
    if (function.source.value < hir_module.functions.size()) {
        if (const auto own = hir_module.function(function.source).exception_behavior) {
            return *own;
        }
    }
    return environment.behavior;
}

bool traps_where_speculated(const ManagedValue& value, const ManagedFunction& function,
                            const hir::Module& hir_module,
                            const floating::Environment& environment) {
    return environment.traps != 0 &&
           exception_behavior(function, hir_module, environment) !=
               floating::ExceptionBehavior::Ignore &&
           may_trap_floating(value, function, hir_module, environment);
}

bool traps_in_place(const ManagedValue& value, const ManagedFunction& function,
                    const hir::Module& hir_module,
                    const floating::Environment& environment) {
    return environment.traps != 0 &&
           exception_behavior(function, hir_module, environment) ==
               floating::ExceptionBehavior::Strict &&
           may_trap_floating(value, function, hir_module, environment);
}

std::optional<UInt128> unsigned_upper_bound_at_exit(const ManagedFunction& function,
                                                  ValueId value, BlockId at) {
    const DominatorTree dominance(function);
    std::optional<UInt128> bound;
    for (const auto& block : function.blocks) {
        if (!dominance.dominates(block.id, at)) continue;
        for (const auto id : block.values) {
            const auto& fact = function.values[id.value];
            if (fact.kind != ValueKind::Intrinsic || fact.intrinsic != IntrinsicOperation::Assume ||
                fact.binary != BinaryOperation::UnsignedLess || fact.operands.size() != 1 ||
                fact.operands.front() != value) continue;
            const UInt128 candidate{fact.integer, fact.integer_high};
            if (!bound || candidate < *bound) bound = candidate;
        }
    }
    return bound;
}
namespace {

const std::vector<BlockId> empty_children;

bool strict_subset(const std::unordered_set<std::uint32_t>& left,
                   const std::unordered_set<std::uint32_t>& right) {
    if (left.size() >= right.size()) return false;
    return std::all_of(left.begin(), left.end(), [&](std::uint32_t block) {
        return right.contains(block);
    });
}

} // namespace

UseLists::UseLists(const ManagedFunction& function)
    : offsets_(function.values.size() + 1),
      definition_blocks_(function.values.size()) {
    // Count, then record the edges in traversal order in one array.
    // Each write cursor finishes at the start of the next value's uses.
    const auto walk = [&](bool fill) {
        const auto record = [&](ValueId used, BlockId block, std::optional<ValueId> user,
                                UseKind kind, std::size_t index) {
            if (used.value >= value_count()) return;
            auto& next = offsets_[used.value + 1];
            if (fill) uses_[next] = {block, user, kind, static_cast<std::uint32_t>(index)};
            ++next;
        };
        for (const auto& block : function.blocks) {
            for (const auto id : block.values) {
                if (id.value >= function.values.size()) continue;
                if (fill) definition_blocks_[id.value] = block.id;
                const auto& value = function.values[id.value];
                for (std::size_t index = 0; index < value.operands.size(); ++index) {
                    record(value.operands[index], block.id, id,
                           UseKind::Operand, index);
                }
                for (std::size_t index = 0;
                     index < value.call_arguments.size(); ++index) {
                    if (value.call_arguments[index].value) {
                        record(*value.call_arguments[index].value, block.id, id,
                               UseKind::CallArgument, index);
                    }
                }
                for (std::size_t index = 0; index < value.incoming.size(); ++index) {
                    record(value.incoming[index].value,
                           value.incoming[index].predecessor, id,
                           UseKind::PhiIncoming, index);
                }
            }
            if (block.terminator.value) {
                record(*block.terminator.value, block.id, std::nullopt,
                       UseKind::Terminator, 0);
            }
        }
    };
    walk(false);
    std::size_t total = 0;
    for (auto& offset : offsets_) {
        const auto count = offset;
        offset = total;
        total += count;
    }
    uses_.resize(total);
    walk(true);
}

std::span<const ValueUse> UseLists::uses(ValueId value) const {
    if (value.value >= value_count()) return {};
    const auto begin = offsets_[value.value];
    return std::span(uses_).subspan(begin, offsets_[value.value + 1] - begin);
}

std::optional<BlockId> UseLists::definition_block(ValueId value) const {
    return value.value < definition_blocks_.size()
        ? definition_blocks_[value.value]
        : std::nullopt;
}

namespace {

Dominance function_dominance(const ManagedFunction& function) {
    std::vector<BlockId> roots{function.entry};
    for (const auto& label : function.labels) {
        if (label.external && std::ranges::find(roots, label.block) == roots.end())
            roots.push_back(label.block);
    }
    const auto count = static_cast<std::uint32_t>(function.blocks.size());
    const auto successors = [&](std::uint32_t block) -> const std::vector<BlockId>& {
        return block == count ? roots : function.blocks[block].terminator.successors;
    };
    if (roots.size() == 1) {
        return Dominance(count, function.entry.value, successors,
                         [&](std::uint32_t block) -> const std::vector<BlockId>& {
                             return function.blocks[block].predecessors;
                         });
    }
    // A virtual root after the blocks enters each root.
    std::vector<std::vector<BlockId>> entered(count + 1);
    for (const auto root : roots) {
        entered[root.value] = function.blocks[root.value].predecessors;
        entered[root.value].push_back(BlockId{count});
    }
    return Dominance(count + 1, count, successors,
                     [&](std::uint32_t block) -> const std::vector<BlockId>& {
                         return block == count || !entered[block].empty()
                             ? entered[block] : function.blocks[block].predecessors;
                     });
}

} // namespace

DominatorTree::DominatorTree(const ManagedFunction& function)
    : dominance_(function_dominance(function)),
      children_(function.blocks.size()),
      roots_{function.entry} {
    const auto count = static_cast<std::uint32_t>(children_.size());
    for (std::uint32_t block = 0; block < count; ++block)
        for (const auto child : dominance_.children(block))
            children_[block].push_back(BlockId{child});
    // The virtual root that precedes the entry and the external entries.
    if (dominance_.reachable(count)) {
        for (const auto child : dominance_.children(count))
            if (child != function.entry.value) roots_.push_back(BlockId{child});
    }
}

bool DominatorTree::reachable(BlockId block) const {
    return dominance_.reachable(block.value);
}

bool DominatorTree::dominates(BlockId dominator, BlockId block) const {
    return dominance_.dominates(dominator.value, block.value);
}

std::optional<BlockId> DominatorTree::immediate_dominator(
    BlockId block) const {
    const auto dominator = dominance_.immediate_dominator(block.value);
    return dominator && *dominator < children_.size()
        ? std::optional<BlockId>(BlockId{*dominator}) : std::nullopt;
}

bool DominatorTree::root(BlockId block) const {
    return std::ranges::find(roots_, block) != roots_.end();
}

const std::vector<BlockId>& DominatorTree::children(BlockId block) const {
    return block.value < children_.size() ? children_[block.value]
                                          : empty_children;
}

bool reducible_control_flow(const ManagedFunction& function,
                            const DominatorTree& dominators) {
    // A depth-first walk enters each cycle at a block it is still visiting,
    // which must dominate the block that closes the cycle.
    std::vector<std::uint8_t> state(function.blocks.size());
    for (const auto root : dominators.roots()) {
        if (state[root.value]) continue;
        std::vector<std::pair<BlockId, std::size_t>> stack{{root, 0}};
        state[root.value] = 1;
        while (!stack.empty()) {
            const auto block = stack.back().first;
            const auto& successors = function.blocks[block.value].terminator.successors;
            if (stack.back().second == successors.size()) {
                state[block.value] = 2;
                stack.pop_back();
                continue;
            }
            const auto successor = successors[stack.back().second++];
            if (state[successor.value] == 1 && !dominators.dominates(successor, block)) return false;
            if (state[successor.value] == 0) {
                state[successor.value] = 1;
                stack.push_back({successor, 0});
            }
        }
    }
    return true;
}

LoopForest::LoopForest(const ManagedFunction& function,
                       const DominatorTree& dominators)
    : innermost_(function.blocks.size()) {
    std::vector<std::optional<std::size_t>> by_header(function.blocks.size());
    for (const auto& tail : function.blocks) {
        for (const auto header : tail.terminator.successors) {
            if (!dominators.dominates(header, tail.id)) continue;
            auto& index = by_header[header.value];
            if (!index) {
                index = loops_.size();
                NaturalLoop loop;
                loop.header = header;
                loops_.push_back(std::move(loop));
            }
            auto& loop = loops_[*index];
            loop.latches.push_back(tail.id);
            std::unordered_set<std::uint32_t> members{
                header.value, tail.id.value};
            std::vector<BlockId> work;
            if (tail.id != header) work.push_back(tail.id);
            while (!work.empty()) {
                const auto item = work.back();
                work.pop_back();
                if (item.value >= function.blocks.size()) continue;
                for (const auto predecessor :
                     function.blocks[item.value].predecessors) {
                    if (predecessor.value < function.blocks.size() &&
                        members.insert(predecessor.value).second &&
                        predecessor != header) {
                        work.push_back(predecessor);
                    }
                }
            }
            loop.blocks.insert(members.begin(), members.end());
        }
    }

    std::sort(loops_.begin(), loops_.end(),
              [](const NaturalLoop& left, const NaturalLoop& right) {
                  if (left.blocks.size() != right.blocks.size()) {
                      return left.blocks.size() < right.blocks.size();
                  }
                  return left.header.value < right.header.value;
              });

    for (auto& loop : loops_) {
        std::vector<BlockId> outside;
        if (loop.header.value < function.blocks.size()) {
            for (const auto predecessor :
                 function.blocks[loop.header.value].predecessors) {
                if (!loop.blocks.contains(predecessor.value)) {
                    outside.push_back(predecessor);
                }
            }
        }
        // Code outside the function also enters an external entry.
        if (outside.size() == 1 && !dominators.root(loop.header) &&
            outside.front().value < function.blocks.size()) {
            const auto candidate = outside.front();
            const auto& terminator =
                function.blocks[candidate.value].terminator;
            if (terminator.kind == TerminatorKind::Branch &&
                terminator.successors.size() == 1 &&
                terminator.successors.front() == loop.header) {
                loop.preheader = candidate;
                canonical_loops_.push_back(
                    {loop.header, candidate, loop.blocks});
            }
        }
    }

    for (std::size_t index = 0; index < loops_.size(); ++index)
        by_header[loops_[index].header.value] = index;
    // Parents are strict supersets, so visit possible parents smallest
    // first and only consider children whose headers they contain.
    for (std::size_t parent = 0; parent < loops_.size(); ++parent) {
        for (const auto block : loops_[parent].blocks) {
            if (!innermost_[block]) innermost_[block] = parent;
            const auto child = by_header[block];
            if (child && !loops_[*child].parent &&
                strict_subset(loops_[*child].blocks, loops_[parent].blocks))
                loops_[*child].parent = parent;
        }
    }
    for (std::size_t child = 0; child < loops_.size(); ++child) {
        if (const auto parent = loops_[child].parent)
            loops_[*parent].children.push_back(child);
    }
}

std::optional<std::size_t> LoopForest::innermost_loop(BlockId block) const {
    return block.value < innermost_.size() ? innermost_[block.value] : std::nullopt;
}

const UseLists& FunctionAnalysisManager::uses() {
    if (!uses_) uses_.emplace(*function_);
    return *uses_;
}

const DominatorTree& FunctionAnalysisManager::dominators() {
    if (!dominators_) dominators_.emplace(*function_);
    return *dominators_;
}

const LoopForest& FunctionAnalysisManager::loops() {
    if (!loops_) loops_.emplace(*function_, dominators());
    return *loops_;
}

bool FunctionAnalysisManager::cached(AnalysisKind kind) const {
    switch (kind) {
    case AnalysisKind::Uses: return uses_.has_value();
    case AnalysisKind::Dominators: return dominators_.has_value();
    case AnalysisKind::Loops: return loops_.has_value();
    }
    return false;
}

void FunctionAnalysisManager::invalidate(PreservedAnalyses preserved) {
    if (!preserved.preserves(AnalysisKind::Uses)) uses_.reset();
    if (!preserved.preserves(AnalysisKind::Loops)) loops_.reset();
    if (!preserved.preserves(AnalysisKind::Dominators)) {
        // LoopForest stores a dependency on the dominator result used to
        // construct it, so it cannot survive independently.
        loops_.reset();
        dominators_.reset();
    }
}

// Whether a body touches the channel of its `out` or `inout` parameter
// `index` only to copy the cell in, before any copy-out in the same block,
// and out once at most in each block that returns, so that its returns may
// deliver the final cell in a register instead.
bool copies_cell_only(const mir::ManagedFunction& function, std::uint32_t index,
                      bool inout, hir::TypeId type) {
    std::optional<mir::ValueId> channel;
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            if (value.kind != mir::ValueKind::Parameter || value.parameter_index != index) {
                continue;
            }
            if (channel || value.parameter_byte_offset || value.parameter_address ||
                value.parameter_memory || value.slot || value.parameter_fields ||
                value.parameter_unused) {
                return false;
            }
            channel = id;
        }
    }
    // Without a channel the body leaves an `out` cell unassigned, which
    // any word may carry back; an `inout` one would need its initial word.
    if (!channel) return !inout;
    const auto is_channel = [&](mir::ValueId operand) { return operand == *channel; };
    for (const auto& block : function.blocks) {
        const bool returns = block.terminator.kind == mir::TerminatorKind::Return;
        bool stored = false;
        if (block.terminator.value && is_channel(*block.terminator.value)) return false;
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            if (id == *channel) continue;
            const auto copy = (value.kind == mir::ValueKind::PointerStore ||
                               value.kind == mir::ValueKind::PointerLoad) &&
                !value.operands.empty() && is_channel(value.operands.front()) &&
                !value.is_volatile_access;
            if (copy && value.kind == mir::ValueKind::PointerStore) {
                if (!returns || stored || value.operands.size() != 2 ||
                    is_channel(value.operands[1]) ||
                    function.values[value.operands[1].value].type != type) {
                    return false;
                }
                stored = true;
                continue;
            }
            if (copy) {
                if (!inout || stored || value.operands.size() != 1 || value.type != type) {
                    return false;
                }
                continue;
            }
            if (std::any_of(value.operands.begin(), value.operands.end(), is_channel) ||
                std::any_of(value.incoming.begin(), value.incoming.end(),
                            [&](const mir::PhiIncoming& incoming) {
                                return is_channel(incoming.value);
                            }) ||
                std::any_of(value.call_arguments.begin(), value.call_arguments.end(),
                            [&](const mir::CallArgument& argument) {
                                return argument.value && is_channel(*argument.value);
                            })) {
                return false;
            }
        }
    }
    return true;
}

// Whether the calls of `callee` in `function` pass, as their argument
// `index`, channels that only such calls use and that the caller only
// copies in just before a call, in its block, for an `inout` parameter,
// and copies out after it in that block, before any other access. Copies of
// one call may sit between two others that share its channel.
bool copies_channels_only(const mir::ManagedFunction& function, hir::FunctionId callee,
                          std::size_t index, bool inout, hir::TypeId type) {
    std::unordered_set<std::uint32_t> channels;
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            const auto& call = function.values[id.value];
            if (call.kind != mir::ValueKind::Call || call.callee != callee) continue;
            if (index >= call.call_arguments.size() || !call.call_arguments[index].cell ||
                call.call_arguments[index].cell->value >= function.slots.size()) {
                return false;
            }
            const auto& slot = function.slots[call.call_arguments[index].cell->value];
            if (slot.type != type || slot.is_volatile || slot.physical_location ||
                slot.live_on_return || slot.result) {
                return false;
            }
            channels.insert(call.call_arguments[index].cell->value);
        }
    }
    enum class Last { None, CopyIn, Call };
    for (const auto& block : function.blocks) {
        std::unordered_map<std::uint32_t, Last> last;
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            for (std::size_t argument = 0; argument < value.call_arguments.size(); ++argument) {
                const auto& cell = value.call_arguments[argument].cell;
                if (!cell || !channels.contains(cell->value)) continue;
                auto& state = last[cell->value];
                if (value.kind != mir::ValueKind::Call || value.callee != callee ||
                    argument != index || (state == Last::CopyIn) != inout) {
                    return false;
                }
                state = Last::Call;
            }
            if (!value.slot || !channels.contains(value.slot->value)) continue;
            auto& state = last[value.slot->value];
            switch (value.kind) {
            case mir::ValueKind::LifetimeStart:
            case mir::ValueKind::LifetimeEnd:
                break;
            case mir::ValueKind::Store:
                if (!inout || state == Last::CopyIn || value.is_volatile_access ||
                    value.bit_field_region || value.operands.size() != 1 ||
                    function.values[value.operands.front().value].type != type) {
                    return false;
                }
                state = Last::CopyIn;
                break;
            case mir::ValueKind::Load:
                if (state != Last::Call || value.is_volatile_access || value.bit_field_region ||
                    value.partial_update_read || value.type != type) {
                    return false;
                }
                break;
            default:
                return false;
            }
        }
        if (std::any_of(last.begin(), last.end(),
                        [](const auto& entry) { return entry.second == Last::CopyIn; })) {
            return false;
        }
    }
    return true;
}

} // namespace cross::mir
