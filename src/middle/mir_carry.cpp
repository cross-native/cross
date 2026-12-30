// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_carry.hpp"

#include "middle/mir_analysis.hpp"
#include "middle/mir_share.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>

namespace cross::mir {
namespace {

using Bin = BinaryOperation;

bool binary(const ManagedValue& value, Bin operation) {
    return value.kind == ValueKind::Binary && value.binary == operation;
}

bool zero_extend(const ManagedValue& value) {
    return value.kind == ValueKind::Cast && value.cast == CastOperation::ZeroExtend;
}

unsigned word_width(const hir::Module& hir, hir::TypeId id) {
    const auto& type = hir.type(id);
    if (type.kind != hir::Type::Kind::Builtin) return 0;
    switch (type.builtin) {
    case BuiltinType::U8: case BuiltinType::I8: return 8;
    case BuiltinType::U16: case BuiltinType::I16: return 16;
    case BuiltinType::U32: case BuiltinType::I32: return 32;
    case BuiltinType::U64: case BuiltinType::I64: return 64;
    case BuiltinType::Uptr: case BuiltinType::Iptr: return hir.address_bits;
    default: return 0;
    }
}

bool one_bit(const ManagedFunction& function, ValueId id) {
    // Each admitted operation preserves the range [0,1]. A loop PHI's
    // incoming edges can revisit a value, and every path into the cycle
    // must still start in that range.
    std::unordered_set<std::uint32_t> seen;
    std::vector<ValueId> pending{id};
    while (!pending.empty()) {
        id = pending.back();
        pending.pop_back();
        if (!seen.insert(id.value).second) continue;
        const auto& v = function.values[id.value];
        if (v.kind == ValueKind::ConstantInteger && v.integer_high == 0 && v.integer <= 1) continue;
        if (v.kind == ValueKind::Phi) {
            for (const auto& edge : v.incoming) pending.push_back(edge.value);
        } else if (v.kind == ValueKind::Cast &&
                   (v.cast == CastOperation::ZeroExtend || v.cast == CastOperation::Truncate ||
                    v.cast == CastOperation::Reinterpret)) {
            pending.push_back(v.operands.front());
        } else if (v.kind == ValueKind::Unary && v.unary == UnaryOperation::IsZero) {
            continue;
        } else if (v.kind == ValueKind::Binary) {
            switch (v.binary) {
            case Bin::Equal: case Bin::NotEqual:
            case Bin::SignedLess: case Bin::SignedLessEqual:
            case Bin::SignedGreater: case Bin::SignedGreaterEqual:
            case Bin::UnsignedLess: case Bin::UnsignedLessEqual:
            case Bin::UnsignedGreater: case Bin::UnsignedGreaterEqual:
                continue;
            case Bin::BitAnd:
                if (std::ranges::any_of(v.operands, [&](ValueId operand) {
                        const auto& mask = function.values[operand.value];
                        return mask.kind == ValueKind::ConstantInteger &&
                               mask.integer_high == 0 && mask.integer <= 1;
                    }))
                    continue;
                return false;
            case Bin::BitOr: case Bin::BitXor:
                pending.insert(pending.end(), v.operands.begin(), v.operands.end());
                break;
            default: return false;
            }
        } else {
            return false;
        }
    }
    return true;
}

struct Pair {
    ValueId result;
    CarryStep step;
    std::vector<ValueId> replaced;
};

std::optional<Pair> match(const ManagedFunction& function, const hir::Module& hir,
                          const UseLists& uses, const std::vector<unsigned>& order,
                          const ManagedValue& carry, const Subtarget& subtarget,
                          bool (*profitable)(const Subtarget&, unsigned, bool)) {
    const auto& values = function.values;
    const auto cast_is = [&](ValueId id, CastOperation cast) {
        return values[id.value].kind == ValueKind::Cast && values[id.value].cast == cast;
    };
    const auto strip = [&](ValueId id, std::vector<ValueId>& removed) {
        while (zero_extend(values[id.value]) || cast_is(id, CastOperation::Reinterpret)) {
            removed.push_back(id);
            id = values[id.value].operands[0];
        }
        return id;
    };

    std::vector<ValueId> flag_values{carry.id};
    const auto flag0 = strip(carry.operands[0], flag_values);
    const auto flag1 = strip(carry.operands[1], flag_values);
    flag_values.push_back(flag0);
    flag_values.push_back(flag1);
    const auto unsigned_order = [&](ValueId id, std::vector<ValueId>& removed)
        -> std::optional<std::array<ValueId, 2>> {
        const auto& v = values[id.value];
        if (v.kind != ValueKind::Binary) return std::nullopt;
        const bool less = v.binary == Bin::UnsignedLess || v.binary == Bin::SignedLess;
        const bool greater = v.binary == Bin::UnsignedGreater || v.binary == Bin::SignedGreater;
        if (!less && !greater) return std::nullopt;
        const auto left = v.operands[less ? 0 : 1];
        const auto right = v.operands[less ? 1 : 0];
        if (v.binary == Bin::UnsignedLess || v.binary == Bin::UnsignedGreater)
            return std::array{left, right};
        if (!zero_extend(values[left.value]) || !zero_extend(values[right.value]))
            return std::nullopt;
        const auto narrow_left = strip(left, removed);
        const auto narrow_right = strip(right, removed);
        return std::array{narrow_left, narrow_right};
    };

    const auto compare0 = unsigned_order(flag0, flag_values);
    const auto compare1 = unsigned_order(flag1, flag_values);
    if (!compare0 || !compare1) return std::nullopt;
    const auto arithmetic = [&](ValueId id, Bin op, std::vector<ValueId>& removed)
        -> std::optional<std::array<ValueId, 2>> {
        auto computation = id;
        if (cast_is(id, CastOperation::Truncate)) {
            computation = values[id.value].operands[0];
            removed.push_back(computation);
        }
        const auto& item = values[computation.value];
        if (!binary(item, op)) return std::nullopt;
        if (computation == id) return std::array{item.operands[0], item.operands[1]};
        const auto left = strip(item.operands[0], removed);
        const auto right = strip(item.operands[1], removed);
        return std::array{left, right};
    };
    for (unsigned orientation = 0; orientation < 2; ++orientation) {
        const auto first = orientation == 0 ? *compare0 : *compare1;
        const auto second = orientation == 0 ? *compare1 : *compare0;
        for (const bool subtract : {false, true}) {
            auto replaced = flag_values;
            const auto op = subtract ? Bin::Subtract : Bin::Add;
            const auto partial = second[subtract ? 0 : 1];
            const auto half = arithmetic(partial, op, replaced);
            if (!half) continue;
            auto [left, right] = *half;
            const auto bits = word_width(hir, values[partial.value].type);
            if (!profitable(subtarget, bits, subtract) || word_width(hir, values[left.value].type) != bits ||
                word_width(hir, values[right.value].type) != bits)
                continue;
            if (subtract ? first[0] != left || first[1] != right
                         : first[0] != partial || (first[1] != left && first[1] != right))
                continue;

            std::optional<ValueId> result;
            auto incoming = second[subtract ? 1 : 0];
            if (subtract) {
                // Look through the promotion of the first difference and
                // through the matching truncation of the second difference.
                std::vector<ValueId> partial_views{partial};
                for (const auto& use : uses.uses(partial))
                    if (use.user && zero_extend(values[use.user->value]))
                        partial_views.push_back(*use.user);
                for (const auto view : partial_views) {
                    for (const auto& use : uses.uses(view)) {
                        if (!use.user || !binary(values[use.user->value], op)) continue;
                        const auto& candidate = values[use.user->value];
                        auto root = candidate.id;
                        if (word_width(hir, candidate.type) != bits) {
                            const auto& users = uses.uses(root);
                            if (users.size() != 1 || !users.front().user ||
                                !cast_is(*users.front().user, CastOperation::Truncate)) continue;
                            root = *users.front().user;
                        }
                        auto private_values = replaced;
                        const auto args = arithmetic(root, op, private_values);
                        if (!args || (*args)[0] != partial || (*args)[1] != incoming) continue;
                        result = root;
                        replaced = std::move(private_values);
                        break;
                    }
                    if (result) break;
                }
            } else {
                result = incoming;
                const auto final = arithmetic(*result, op, replaced);
                if (!final) continue;
                if ((*final)[0] == partial) incoming = (*final)[1];
                else if ((*final)[1] == partial) incoming = (*final)[0];
                else continue;
            }
            if (!result || word_width(hir, values[result->value].type) != bits ||
                word_width(hir, values[incoming.value].type) != bits) continue;
            if (!one_bit(function, incoming)) {
                // With one bit and two full words the sum crosses the
                // modulus at most once, in either order. The two tests can
                // therefore be joined even when the bit was added first.
                if (subtract) continue;
                if (one_bit(function, right)) std::swap(incoming, right);
                else if (one_bit(function, left)) std::swap(incoming, left);
                else continue;
            }

            replaced.push_back(partial);
            auto output = carry.id;
            // A following word may read the carry through a promotion of
            // this width. Keep the narrow value available so that selecting
            // the following word can use its original, unpromoted input.
            while (word_width(hir, values[output.value].type) != bits) {
                const auto& output_uses = uses.uses(output);
                if (output_uses.size() != 1 || output_uses.front().kind != UseKind::Operand ||
                    !output_uses.front().user) break;
                const auto user = *output_uses.front().user;
                const auto& extension = values[user.value];
                if (extension.kind != ValueKind::Cast ||
                    (extension.cast != CastOperation::ZeroExtend && extension.cast != CastOperation::Truncate &&
                     extension.cast != CastOperation::Reinterpret) ||
                    word_width(hir, extension.type) == 0) break;
                output = user;
                replaced.push_back(output);
            }
            // A promotion reused outside the pair still computes an
            // original input. Leave it, and retain its dependencies.
            std::erase_if(replaced, [&](ValueId id) {
                if (!zero_extend(values[id.value]) && !cast_is(id, CastOperation::Reinterpret))
                    return false;
                auto root = values[id.value].operands[0];
                while (zero_extend(values[root.value]) || cast_is(root, CastOperation::Reinterpret))
                    root = values[root.value].operands[0];
                return root == left || root == right || root == incoming;
            });
            const auto block = uses.definition_block(*result);
            if (std::ranges::any_of(replaced, [&](ValueId id) {
                    return uses.definition_block(id) != block;
                })) continue;
            if (std::ranges::any_of(uses.uses(output), [&](const ValueUse& use) {
                    return use.kind != UseKind::PhiIncoming && use.block == block && use.user &&
                           order[use.user->value] <= order[result->value];
                })) continue;
            if (std::ranges::any_of(replaced, [&](ValueId id) {
                    return id != output && std::ranges::any_of(uses.uses(id), [&](const ValueUse& use) {
                        return use.kind != UseKind::Operand || !use.user ||
                               (*use.user != *result && std::ranges::find(replaced, *use.user) == replaced.end());
                    });
                })) continue;
            return Pair{*result, {left, right, incoming, output, subtract}, std::move(replaced)};
        }
    }
    return std::nullopt;
}

// A final addition may consume a carry in a word or as the low
// operand of the pair that mir_wide joins for native addition.
// Issue the add at the carry producer so nothing can change flags
// in between. All other operands must already be available there.
void finish_addition(const ManagedFunction& function, const hir::Module& hir, const UseLists& uses,
                     const std::vector<unsigned>& order, ValueId result, CarryStep& step,
                     CarrySelection& plan) {
    const auto& values = function.values;
    const auto block = uses.definition_block(result);
    const auto next = [&](ValueId id) -> const ManagedValue* {
        const auto& users = uses.uses(id);
        if (users.size() != 1 || users.front().kind != UseKind::Operand || !users.front().user)
            return nullptr;
        const auto user = *users.front().user;
        if (uses.definition_block(user) != block || plan.suppressed.contains(user.value) ||
            plan.steps.contains(user.value)) return nullptr;
        return &values[user.value];
    };
    const auto available = [&](ValueId id) {
        return !plan.suppressed.contains(id.value) && word_width(hir, values[id.value].type) == 32 &&
               (uses.definition_block(id) != block || order[id.value] < order[result.value]);
    };
    const auto high_word = [&](ValueId id) -> std::optional<ValueId> {
        const auto& shift = values[id.value];
        if (!binary(shift, Bin::ShiftLeft)) return {};
        const auto& amount = values[shift.operands[1].value];
        const auto& input = values[shift.operands[0].value];
        if (amount.kind != ValueKind::ConstantInteger || amount.integer != 32 ||
            !zero_extend(input) || !available(input.operands[0])) return {};
        return input.operands[0];
    };

    const auto other = [](const ManagedValue& v, ValueId id) {
        return v.operands[v.operands[0] == id ? 1 : 0];
    };
    const auto* extension = next(step.output);
    if (!extension) return;
    if (binary(*extension, Bin::Add)) {
        const auto x = other(*extension, step.output);
        if (!available(x)) return;
        const auto& partial = values[x.value];
        if (binary(partial, Bin::Add) && !plan.steps.contains(x.value) && next(x) == extension &&
            available(partial.operands[0]) && available(partial.operands[1])) {
            step.tail = CarryTail{extension->id, {}, partial.operands[0], partial.operands[1]};
        } else {
            step.tail = CarryTail{extension->id, {}, x, {}};
        }
        plan.suppressed.insert(extension->id.value);
        return;
    }
    if (!zero_extend(*extension) || word_width(hir, extension->type) != 64) return;
    auto* item = next(extension->id);
    if (!item) return;
    auto carry = extension->id;
    std::optional<ValueId> addend;
    if (binary(*item, Bin::BitOr)) {
        addend = high_word(other(*item, carry));
        if (!addend) return;
        carry = item->id;
        item = next(carry);
    }
    if (!item || !binary(*item, Bin::Add)) return;
    const auto& pair = values[other(*item, carry).value];
    if (!binary(pair, Bin::BitOr)) return;
    for (unsigned i : {0U, 1U}) {
        const auto& low = values[pair.operands[i].value];
        if (!zero_extend(low) || !available(low.operands[0])) continue;
        const auto high = high_word(pair.operands[1 - i]);
        if (!high) continue;
        step.tail = CarryTail{item->id, low.operands[0], *high, addend};
        plan.suppressed.insert(extension->id.value);
        plan.suppressed.insert(carry.value);
        plan.suppressed.insert(item->id.value);
        return;
    }
}

} // namespace

CarrySelection recognize_carry_steps(
    const ManagedFunction& function, const hir::Module& hir, const Subtarget& subtarget,
    bool (*profitable)(const Subtarget&, unsigned, bool),
    bool (*preserves_flags)(const ManagedFunction&, const hir::Module&, const ManagedValue&)) {
    CarrySelection plan;
    // Avoid constructing use lists for ordinary bitwise code. Both
    // sides of a carry OR must be comparisons or their promoted views.
    if (std::ranges::none_of(function.values, [&](const auto& value) {
            return binary(value, Bin::BitOr) && std::ranges::all_of(value.operands, [&](ValueId id) {
                const auto& input = function.values[id.value];
                return input.kind == ValueKind::Cast ||
                       (input.kind == ValueKind::Binary && is_comparison(input.binary));
            });
        })) return plan;

    const UseLists uses(function);
    std::vector<unsigned> order(function.values.size());
    for (const auto& block : function.blocks)
        for (unsigned position = 0; position < block.values.size(); ++position)
            order[block.values[position].value] = position;
    std::unordered_map<std::uint32_t, ValueId> removed_by;
    for (const auto& value : function.values) {
        if (!binary(value, Bin::BitOr)) continue;
        const auto pair = match(function, hir, uses, order, value, subtarget, profitable);
        if (!pair || plan.steps.contains(pair->result.value) || plan.suppressed.contains(pair->result.value) ||
            std::ranges::any_of(pair->replaced, [&](ValueId id) {
                return plan.steps.contains(id.value) || plan.suppressed.contains(id.value);
            })) continue;
        plan.steps.emplace(pair->result.value, pair->step);
        for (const auto id : pair->replaced) {
            plan.suppressed.insert(id.value);
            removed_by.emplace(id.value, pair->result);
        }
    }
    if (plan.steps.empty()) return plan;

    for (const auto& block : function.blocks) {
        std::optional<ValueId> previous;
        std::vector<std::uint32_t> between;
        for (const auto id : block.values) {
            if (const auto it = plan.steps.find(id.value); it != plan.steps.end()) {
                auto& next = it->second;
                if (previous) {
                    auto& prior = plan.steps.at(previous->value);
                    const auto& users = uses.uses(prior.output);
                    if (prior.subtract == next.subtract && prior.output == next.input &&
                        prior.output != next.left && prior.output != next.right &&
                        !users.empty() && std::ranges::all_of(users, [&](const ValueUse& use) {
                            if (!use.user) return false;
                            const auto owner = removed_by.find(use.user->value);
                            return use.user == id || (owner != removed_by.end() && owner->second == id);
                        })) {
                        prior.output_in_flags = next.input_in_flags = true;
                        plan.between_steps.insert(between.begin(), between.end());
                    }
                }
                previous = id;
                between.clear();
            } else if (previous && !plan.suppressed.contains(id.value)) {
                if (preserves_flags(function, hir, function.values[id.value])) {
                    between.push_back(id.value);
                } else {
                    previous.reset();
                    between.clear();
                }
            }
        }
    }
    // Software-operation bodies keep a complete residue word for
    // rounding. Limit the longer chain to these private functions.
    if (subtarget.target().select_pair_arithmetic && shared_operation(hir.function(function.source))) {
        for (auto& [id, step] : plan.steps)
            if (!step.subtract && !step.input_in_flags && !step.output_in_flags &&
                word_width(hir, function.values[step.output.value].type) == 32)
                finish_addition(function, hir, uses, order, ValueId{id}, step, plan);
    }
    return plan;
}

} // namespace cross::mir
