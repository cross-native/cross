// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_transform.hpp"

#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <map>
#include <tuple>
#include <unordered_set>

namespace cross::mir {
namespace {

using Bin = BinaryOperation;

constexpr unsigned byte_bits = 8;

std::uint64_t low_mask(unsigned bits) {
    return std::uint64_t(-1) >> (64 - bits);
}

bool binary(const ManagedValue& value, Bin op) {
    return value.kind == ValueKind::Binary && value.binary == op;
}

unsigned state_width(const hir::Module& hir, hir::TypeId type) {
    const auto& t = hir.type(type);
    if (t.kind != hir::Type::Kind::Builtin) return 0;
    switch (t.builtin) {
    case BuiltinType::U8: case BuiltinType::I8: return 8;
    case BuiltinType::U16: case BuiltinType::I16: return 16;
    case BuiltinType::U32: case BuiltinType::I32: return 32;
    case BuiltinType::U64: case BuiltinType::I64: return 64;
    default: return 0;
    }
}

struct Step {
    ValueId input;
    std::vector<ValueId> expression;
    std::uint64_t feedback{};
    bool reflected{};
};

class Recurrences {
public:
    Recurrences(hir::Module& hir, data::Module& data,
                const Subtarget& subtarget, const CompilerOptions& options)
        : hir_(hir), data_(data), subtarget_(subtarget), options_(options) {}

    void run(ManagedFunction& function) {
        if (std::ranges::none_of(function.values, [](const ManagedValue& v) {
                return binary(v, Bin::ShiftRightLogical) || binary(v, Bin::ShiftRightArithmetic) ||
                       binary(v, Bin::ShiftLeft);
            }))
            return;
        const UseLists uses(function);
        bool changed = false;
        for (auto& block : function.blocks) {
            std::vector<ValueId> values;
            auto effect = block.effect;
            for (const auto id : block.values) {
                auto& value = function.values[id.value];
                if (value.effect_output) {
                    value.effect_input = effect;
                    function.effects[value.effect_output->value].input = effect;
                    effect = *value.effect_output;
                }
                if (binary(value, Bin::BitXor) ||
                    (value.kind == ValueKind::Cast && value.cast == CastOperation::Truncate)) {
                    const auto original = value;
                    changed |= replace(function, original, block.id, uses, values, effect);
                }
                values.push_back(id);
            }
            if (values.size() != block.values.size()) block.values = std::move(values);
            if (effect == block.terminator.effect) continue;
            block.terminator.effect = effect;
            for (const auto successor : block.terminator.successors)
                for (auto& incoming : function.effects[function.blocks[successor.value].effect.value].incoming)
                    if (incoming.predecessor == block.id) incoming.effect = effect;
        }
        if (changed) {
            remove_dead_values(function, hir_, options_.floating_environment);
            refresh_debug_bindings(function);
        }
    }

private:
    using Basis = std::array<std::uint64_t, byte_bits>;

    std::optional<std::uint64_t> constant(const ManagedFunction& f, ValueId id) const {
        const auto& value = f.values[id.value];
        if (value.kind == ValueKind::ConstantInteger && value.integer_high == 0)
            return value.integer;
        return std::nullopt;
    }

    std::optional<Step> match(const ManagedFunction& f, const ManagedValue& value,
                              unsigned bits) const {
        Step step;
        std::vector<ValueId>& expression = step.expression;
        const auto width = [&](ValueId id) { return state_width(hir_, f.values[id.value].type); };
        // The low bits of these casts are unchanged. Follow the promoted
        // computation only while it retains every bit of the narrow word.
        const auto through_casts = [&](ValueId id, bool stop_at_word) {
            while (!stop_at_word || width(id) != bits) {
                const auto& op = f.values[id.value];
                if (op.kind != ValueKind::Cast ||
                    (op.cast != CastOperation::ZeroExtend && op.cast != CastOperation::Truncate &&
                     op.cast != CastOperation::Reinterpret) ||
                    width(id) < bits || width(op.operands[0]) < bits) break;
                expression.push_back(id);
                id = op.operands[0];
            }
            return id;
        };
        const auto core = through_casts(value.id, false);
        const auto& combine = f.values[core.value];
        if (!binary(combine, Bin::BitXor)) return std::nullopt;
        expression.push_back(core);
        auto shift_id = through_casts(combine.operands[0], false);
        auto term_id = through_casts(combine.operands[1], false);
        const auto shift_kind = [&](ValueId id) {
            const auto& v = f.values[id.value];
            return binary(v, Bin::ShiftLeft) || binary(v, Bin::ShiftRightLogical) ||
                   binary(v, Bin::ShiftRightArithmetic);
        };
        if (!shift_kind(shift_id)) std::swap(shift_id, term_id);
        if (!shift_kind(shift_id)) return std::nullopt;
        const auto& shift = f.values[shift_id.value];
        if (width(shift_id) < bits || constant(f, shift.operands[1]) != 1)
            return std::nullopt;
        step.reflected = shift.binary != Bin::ShiftLeft;
        const auto input_view = shift.operands[0];
        const auto input = through_casts(input_view, true);
        if (width(input) != bits) return std::nullopt;
        // A promoted arithmetic right shift agrees with a narrow logical
        // shift only when the narrow word was zero-extended.
        const auto unsigned_view = [&](ValueId view) {
            const auto& promoted = f.values[view.value];
            return promoted.kind == ValueKind::Cast && promoted.cast == CastOperation::ZeroExtend &&
                   promoted.operands[0] == input && width(view) > bits;
        };
        if ((shift.binary == Bin::ShiftRightArithmetic ||
             (step.reflected && input_view != input)) && !unsigned_view(input_view))
            return std::nullopt;
        step.input = input;
        expression.push_back(shift_id);
        expression.push_back(term_id);
        const auto& term = f.values[term_id.value];
        const auto bit_source = [&](ValueId candidate) {
            const auto id = through_casts(candidate, false);
            const auto& bit = f.values[id.value];
            expression.push_back(id);
            if (step.reflected)
                return binary(bit, Bin::BitAnd) &&
                    ((constant(f, bit.operands[1]) == 1 && through_casts(bit.operands[0], true) == input) ||
                     (constant(f, bit.operands[0]) == 1 && through_casts(bit.operands[1], true) == input));
            if ((!binary(bit, Bin::ShiftRightLogical) && !binary(bit, Bin::ShiftRightArithmetic)) ||
                constant(f, bit.operands[1]) != bits - 1U)
                return false;
            const auto from = bit.operands[0];
            return through_casts(from, true) == input &&
                   ((from == input && binary(bit, Bin::ShiftRightLogical)) || unsigned_view(from));
        };
        std::optional<std::uint64_t> feedback;
        if (term.kind == ValueKind::Select && constant(f, term.operands[2]) == 0) {
            feedback = constant(f, term.operands[1]);
            const auto condition = term.operands[0];
            const auto& test = f.values[condition.value];
            if (!feedback || !binary(test, Bin::NotEqual)) return std::nullopt;
            expression.push_back(condition);
            auto bit = test.operands[0];
            auto zero = test.operands[1];
            if (constant(f, bit) == 0) std::swap(bit, zero);
            if (constant(f, zero) != 0 || !bit_source(bit)) return std::nullopt;
        } else {
            if (!binary(term, Bin::BitAnd)) return std::nullopt;
            feedback = constant(f, term.operands[0]);
            auto mask = term.operands[1];
            if (!feedback) {
                feedback = constant(f, term.operands[1]);
                mask = term.operands[0];
            }
            if (!feedback) return std::nullopt;
            mask = through_casts(mask, false);
            const auto& neg = f.values[mask.value];
            expression.push_back(mask);
            if (neg.kind == ValueKind::Unary && neg.unary == UnaryOperation::Negate) {
                if (!bit_source(neg.operands[0])) return std::nullopt;
            } else if (binary(neg, Bin::Subtract) && constant(f, neg.operands[0]) == 0) {
                if (!bit_source(neg.operands[1])) return std::nullopt;
            } else {
                return std::nullopt;
            }
        }
        step.feedback = *feedback & low_mask(bits);
        return step;
    }

    hir::ObjectId table(const ManagedFunction& function, const ManagedValue& value,
                        unsigned width, unsigned index_bits, const Basis& basis) {
        const auto key = std::tuple(width, index_bits, basis);
        const auto entries = 1U << index_bits;
        if (const auto found = tables_.find(key); found != tables_.end()) return found->second;
        const auto id = hir::ObjectId{static_cast<std::uint32_t>(hir_.objects.size())};
        const auto element = *hir_.builtin(width == 8 ? BuiltinType::U8 :
                                           width == 16 ? BuiltinType::U16 :
                                           width == 32 ? BuiltinType::U32 : BuiltinType::U64);
        const auto type = hir_.array_of(element, entries);
        const auto bytes = width / 8;
        const auto& owner = hir_.function(function.source);
        hir::Object entity{};
        entity.id = id;
        entity.location = value.location;
        entity.source_unit = owner.source_unit;
        entity.unit_index = owner.unit_index;
        entity.link_symbol = ".Lcross.linear." + owner.link_symbol + "." + std::to_string(value.id.value);
        entity.linkage = Linkage::Static;
        entity.type = type;
        entity.minimum_alignment = bytes;
        entity.literal = true;
        data::Object image{};
        image.source = id;
        image.location = value.location;
        image.type = type;
        image.initializer = data::InitializerKind::Aggregate;
        image.alignment = bytes;
        image.size = entries * bytes;
        image.read_only = image.invariant = true;
        for (unsigned i = 0; i < entries; ++i) {
            std::uint64_t entry{};
            for (unsigned b = 0; b < index_bits; ++b)
                if (i & (1U << b)) entry ^= basis[b];
            for (unsigned j = 0; j < bytes; ++j) {
                const auto shift = data_.byte_order == ByteOrder::Little ? j : bytes - 1U - j;
                image.bytes.push_back(static_cast<unsigned char>(entry >> (8 * shift)));
            }
        }
        hir_.objects.push_back(std::move(entity));
        data_.object_indices.emplace(id.value, data_.objects.size());
        data_.objects.push_back(std::move(image));
        tables_.emplace(key, id);
        return id;
    }

    bool replace(ManagedFunction& function, const ManagedValue& result, BlockId block,
                 const UseLists& uses, std::vector<ValueId>& values, EffectId& effect) {
        const auto bits = state_width(hir_, result.type);
        if (!bits || bits > subtarget_.integer_register_bits()) return false;
        // Narrow promoted recurrences typically retain a four-step
        // unrolled body. Fit that body without changing its loop edges.
        const auto index_bits = bits < 32 ? 4U : byte_bits;
        const auto entries = 1U << index_bits;
        std::array<Step, byte_bits> matched;
        const auto steps = std::span(matched).first(index_bits);
        auto id = result.id;
        std::unordered_set<std::uint32_t> expression;
        for (auto i = index_bits; i-- > 0;) {
            if (uses.definition_block(id) != block) return false;
            auto step = match(function, function.values[id.value], bits);
            if (!step || (i + 1 < index_bits && step->reflected != steps[i + 1].reflected))
                return false;
            for (const auto member : step->expression) expression.insert(member.value);
            steps[i] = std::move(*step);
            id = steps[i].input;
        }
        for (const auto member : expression) {
            if (member == result.id.value) continue;
            if (uses.definition_block(ValueId{member}) != block ||
                std::ranges::any_of(uses.uses(ValueId{member}), [&](const ValueUse& use) {
                    return use.kind != UseKind::Operand || !use.user || !expression.contains(use.user->value);
                })) return false;
        }
        const auto& first = steps.front();
        // Each matched operation is linear by construction. Evaluate its
        // composition on every input basis vector and verify that the bits
        // outside the table index need only the original shift.
        Basis basis{};
        const auto low_index = first.reflected ? 0 : bits - index_bits;
        const auto index_mask = low_mask(index_bits) << low_index;
        const auto word_mask = low_mask(bits);
        for (unsigned bit = 0; bit < bits; ++bit) {
            const auto input = std::uint64_t{1} << bit;
            const auto shifted = [&](std::uint64_t x, unsigned n) {
                return first.reflected ? x >> n : (x << n) & word_mask;
            };
            auto image = input;
            for (const auto& step : steps) {
                const auto selected = first.reflected ? image & 1 : image >> (bits - 1);
                image = shifted(image, 1) ^ (selected ? step.feedback : 0);
            }
            const auto correction = image ^ shifted(input, index_bits);
            if (input & index_mask) basis[bit - low_index] = correction;
            else if (correction) return false;
        }
        const auto& costs = subtarget_.target().cost_model;
        const auto bytes = bits / 8;
        const auto load = subtarget_.memory_access_instructions(options_, {bytes, bytes, false});
        const auto address = costs.indexed_address ? costs.indexed_address(subtarget_, bytes, bytes) : 1;
        // Charge the table's read-only footprint as well as the address,
        // load, index extraction, and merge.
        const auto original_cost = 4 * index_bits;
        const auto latency = subtarget_.integer_reload_latency(bits).value_or(load);
        const auto table_cost = load ? 5 + address + latency + entries * bytes / 128 : original_cost;
        unsigned terms_cost = bits != index_bits;
        for (const auto coefficient : basis) {
            if (!coefficient) continue;
            terms_cost += std::has_single_bit(coefficient) ? 3U : 5U;
            if (!std::has_single_bit(coefficient))
                terms_cost += subtarget_.integer_constant_materialization_cost(
                    {bits, coefficient, 0, false});
        }
        std::optional<TargetCostModel::PolynomialByteInstruction> instruction;
        if (costs.polynomial_byte && index_bits == byte_bits && first.reflected &&
            std::ranges::all_of(steps, [&](const Step& step) { return step.feedback == first.feedback; }))
            instruction = costs.polynomial_byte(subtarget_, bits, first.feedback);
        const auto append = [&](ManagedValue value) {
            const auto next = ValueId{static_cast<std::uint32_t>(function.values.size())};
            value.id = next;
            value.location = result.location;
            value.inline_site = result.inline_site;
            function.values.push_back(std::move(value));
            values.push_back(next);
            return next;
        };
        const auto emit = [&](hir::TypeId type, ValueKind kind, std::vector<ValueId> operands = {},
                              std::uint64_t integer = 0, Bin op = Bin::Add) -> ValueId {
            ManagedValue value{};
            value.type = type;
            value.kind = kind;
            value.binary = op;
            value.integer = integer;
            value.operands = std::move(operands);
            return append(std::move(value));
        };
        if (instruction && instruction->latency + 1 < std::min({table_cost, terms_cost, original_cost})) {
            const auto position = std::ranges::find(values, first.input);
            // Peel a byte XOR when it is still visible. Otherwise pass the
            // original combined input as the state and a zero byte.
            const auto& input = function.values[first.input.value];
            auto state = first.input;
            std::optional<ValueId> byte;
            if (position != values.end() && binary(input, Bin::BitXor)) {
                for (const auto operand : input.operands) {
                    const auto& extension = function.values[operand.value];
                    if (extension.kind == ValueKind::Cast && extension.cast == CastOperation::ZeroExtend &&
                        state_width(hir_, function.values[extension.operands.front().value].type) == 8) {
                        byte = instruction->input_bits == 8 ? extension.operands.front() : operand;
                        state = input.operands[operand == input.operands[0] ? 1 : 0];
                        break;
                    }
                }
            }
            if (!byte) {
                const auto type = instruction->input_bits == 8 ? *hir_.builtin(BuiltinType::U8) : result.type;
                byte = emit(type, ValueKind::ConstantInteger);
            }
            auto& replacement = function.values[result.id.value];
            replacement.kind = ValueKind::MachineInstruction;
            replacement.instruction_form = instruction->form;
            replacement.operands = {state, *byte};
            return true;
        }
        if (std::min(terms_cost, table_cost) >= original_cost) return false;
        // Narrow source shifts were promoted to word arithmetic, then
        // truncated. Keep the truncation explicit on the replacement too.
        const auto work_type = bits < 32 ? *hir_.builtin(BuiltinType::U32) : result.type;
        const auto work_bits = std::max(32U, bits);
        const auto cast = [&](hir::TypeId type, ValueId input, CastOperation op) {
            return append(make_cast(function, hir_, type, op, input));
        };
        const auto input = bits < 32 ? cast(work_type, first.input, CastOperation::ZeroExtend) : first.input;
        const auto literal = [&](std::uint64_t integer) {
            return emit(work_type, ValueKind::ConstantInteger, {}, integer);
        };
        const auto oper = [&](Bin op, ValueId left, ValueId right) {
            return emit(work_type, ValueKind::Binary, {left, right}, 0, op);
        };
        const auto shift = [&](ValueId source, int distance) {
            if (distance == 0) return source;
            const auto count = literal(static_cast<unsigned>(distance < 0 ? -distance : distance));
            return oper(distance < 0 ? Bin::ShiftRightLogical : Bin::ShiftLeft, source, count);
        };
        const auto finish = [&](ValueId result_value) {
            auto& value = function.values[result.id.value];
            value.kind = ValueKind::Cast;
            value.cast = bits < work_bits ? CastOperation::Truncate : CastOperation::Reinterpret;
            value.operands = {result_value};
        };
        if (terms_cost < table_cost) {
            std::vector<ValueId> terms;
            if (bits != index_bits)
                terms.push_back(shift(input, first.reflected ? -int(index_bits) : int(index_bits)));
            for (unsigned bit = 0; bit < index_bits; ++bit) {
                const auto image = basis[bit];
                if (!image) continue;
                const auto position = bit + low_index;
                if (std::has_single_bit(image)) {
                    const auto mask = literal(std::uint64_t{1} << position);
                    const auto selected = oper(Bin::BitAnd, input, mask);
                    terms.push_back(shift(selected, std::countr_zero(image) - static_cast<int>(position)));
                } else {
                    const auto one = literal(1);
                    const auto selected = shift(input, -static_cast<int>(position));
                    const auto bit_value = oper(Bin::BitAnd, selected, one);
                    const auto zero = literal(0);
                    const auto mask = oper(Bin::Subtract, zero, bit_value);
                    const auto coefficient = literal(image);
                    terms.push_back(oper(Bin::BitAnd, mask, coefficient));
                }
            }
            if (terms.empty()) terms.push_back(literal(0));
            // Pairwise reduction leaves the contributions independent until
            // the merge, with logarithmic dependency depth.
            while (terms.size() > 1) {
                std::vector<ValueId> merged;
                for (std::size_t i = 1; i < terms.size(); i += 2)
                    merged.push_back(oper(Bin::BitXor, terms[i - 1], terms[i]));
                if (terms.size() % 2) merged.push_back(terms.back());
                terms = std::move(merged);
            }
            finish(terms.front());
            return true;
        }
        const auto object = table(function, result, bits, index_bits, basis);
        const auto array = hir_.object(object).type;
        const auto element = *hir_.type(array).element;
        const auto array_pointer = hir_.pointer_to(array);
        const auto pointer = hir_.pointer_to(element);
        const auto index_type = *hir_.builtin(BuiltinType::Uptr);
        const auto whole = emit(array_pointer, ValueKind::GlobalAddress);
        function.values[whole.value].object = object;
        const auto base = emit(pointer, ValueKind::Cast, {whole});
        auto index = input;
        if (bits != index_bits) {
            const auto constant = literal(first.reflected ? low_mask(index_bits) : low_index);
            index = oper(first.reflected ? Bin::BitAnd : Bin::ShiftRightLogical, index, constant);
        }
        const auto index_cast = work_bits < hir_.address_bits ? CastOperation::ZeroExtend :
            work_bits == hir_.address_bits ? CastOperation::Reinterpret : CastOperation::Truncate;
        const auto address_index = cast(index_type, index, index_cast);
        const auto loaded = emit(result.type, ValueKind::IndexedLoad, {base, address_index});
        auto& load_value = function.values[loaded.value];
        const auto output = EffectId{static_cast<std::uint32_t>(function.effects.size())};
        load_value.memory_alignment = bytes;
        load_value.effect_input = effect;
        load_value.effect_output = output;
        function.effects.push_back({output, result.location, EffectKind::Operation, effect, loaded, {}});
        effect = output;
        const auto correction = bits < work_bits
            ? cast(work_type, loaded, CastOperation::ZeroExtend) : loaded;
        if (bits == index_bits) finish(correction);
        else {
            const auto shifted = shift(input, first.reflected ? -int(index_bits) : int(index_bits));
            const auto sum = oper(Bin::BitXor, shifted, correction);
            finish(sum);
        }
        return true;
    }

    hir::Module& hir_;
    data::Module& data_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    std::map<std::tuple<unsigned, unsigned, Basis>, hir::ObjectId> tables_;
};

} // namespace

void lower_linear_recurrences(ManagedModule& module, hir::Module& hir, data::Module& data,
                              const Subtarget& subtarget, const CompilerOptions& options) {
    if (options.optimize_for != OptimizationGoal::Speed || !options.tree_dce ||
        !options.tree_reassoc) return;
    Recurrences recurrences(hir, data, subtarget, options);
    for (auto& function : module.functions) recurrences.run(function);
}

} // namespace cross::mir
