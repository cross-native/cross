// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_mul_div.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_share.hpp"
#include "middle/mir_types.hpp"
#include "middle/mir_vector_unit.hpp"

#include "common/diagnostic.hpp"
#include "common/integer_semantics.hpp"
#include "common/options.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {
namespace {

struct Pair {
    ValueId low;
    ValueId high;
};

// Keep the source vector type at storage and ABI boundaries. Ordinary
// vector pieces carry its representation as pairs of 64-bit words, while
// arithmetic and conversions continue to use the scalar lane types.
class WideVectorExpansion {
public:
    WideVectorExpansion(ManagedFunction& function, hir::Module& module, ByteOrder byte_order)
        : function_(function), module_(module),
          word_(*module.builtin(BuiltinType::U64)), index_(*module.builtin(BuiltinType::Uptr)),
          boolean_(*module.builtin(BuiltinType::Bool)), big_endian_(byte_order == ByteOrder::Big) {}

    void run() {
        if (std::ranges::none_of(function_.values,
                                [&](const auto& value) { return wide_vector(value.type); })) return;
        for (auto& block : function_.blocks) {
            auto original = std::move(block.values);
            values_ = &block.values;
            for (const auto id : original) {
                const auto& item = function_.values[id.value];
                if (!needs_expansion(item)) {
                    values_->push_back(id);
                    continue;
                }
                const auto operation = item;
                location_ = operation.location;
                site_ = operation.inline_site;
                replacements_.add(id, expand(operation));
            }
        }
        if (replacements_.empty()) return;
        replacements_.apply(function_);
        compact_managed_values(function_);
    }

private:
    bool wide_vector(hir::TypeId id) const {
        const auto& type = module_.type(id);
        if (type.kind != hir::Type::Kind::Vector || type.scalable || !type.element) return false;
        const auto& element = module_.type(*type.element);
        return element.kind == hir::Type::Kind::Builtin && integer128(element.builtin);
    }

    static bool integer128(BuiltinType type) {
        return type == BuiltinType::U128 || type == BuiltinType::I128;
    }

    bool needs_expansion(const ManagedValue& item) const {
        switch (item.kind) {
        case ValueKind::Cast:
            if (item.cast == CastOperation::Reinterpret) return false;
            [[fallthrough]];
        case ValueKind::Binary:
        case ValueKind::Unary:
        case ValueKind::Splat:
        case ValueKind::ExtractElement:
        case ValueKind::InsertElement:
            return wide_vector(item.type) || std::ranges::any_of(item.operands,
                [&](ValueId id) { return wide_vector(type_of(id)); });
        default:
            // Phi, scalar-controlled Select, memory and calls already move
            // opaque vector pieces on both targets.
            return false;
        }
    }

    hir::TypeId type_of(ValueId id) const { return function_.values[id.value].type; }

    hir::TypeId words(hir::TypeId type) {
        return module_.vector_of(word_, module_.type(type).lanes * 2);
    }

    ValueId add(ManagedValue value) {
        value.id = ValueId{static_cast<std::uint32_t>(function_.values.size())};
        value.location = location_;
        value.inline_site = site_;
        values_->push_back(value.id);
        function_.values.push_back(std::move(value));
        return values_->back();
    }

    ValueId make(ValueKind kind, hir::TypeId type, std::initializer_list<ValueId> operands) {
        ManagedValue value;
        value.kind = kind;
        value.type = type;
        value.operands = operands;
        return add(std::move(value));
    }

    ValueId constant(hir::TypeId type, std::uint64_t number) {
        ManagedValue value;
        value.type = type;
        value.integer = number;
        return add(std::move(value));
    }

    ValueId cast(CastOperation operation, hir::TypeId type, ValueId input) {
        return add(make_cast(function_, module_, type, operation, input));
    }

    ValueId binary(BinaryOperation operation, hir::TypeId type, ValueId left, ValueId right) {
        ManagedValue value;
        value.kind = ValueKind::Binary;
        value.type = type;
        value.binary = operation;
        value.operands = {left, right};
        return add(std::move(value));
    }

    Pair word_indices(ValueId lane) {
        const auto& value = function_.values[lane.value];
        ValueId first, second;
        if (value.kind == ValueKind::ConstantInteger) {
            const auto index = value.integer * 2;
            first = constant(index_, index);
            second = constant(index_, index + 1);
        } else {
            if (integer128(module_.type(value.type).builtin))
                lane = cast(CastOperation::Truncate, index_, lane);
            const auto type = type_of(lane);
            first = binary(BinaryOperation::Add, type, lane, lane);
            second = binary(BinaryOperation::Add, type, first, constant(type, 1));
        }
        return big_endian_ ? Pair{second, first} : Pair{first, second};
    }

    ValueId extract(ValueId vector, ValueId index, hir::TypeId element) {
        if (!wide_vector(type_of(vector))) return make(ValueKind::ExtractElement, element, {vector, index});
        const auto repr = cast(CastOperation::Reinterpret, words(type_of(vector)), vector);
        const auto lane = word_indices(index);
        const auto low = make(ValueKind::ExtractElement, word_, {repr, lane.low});
        const auto high = make(ValueKind::ExtractElement, word_, {repr, lane.high});
        const auto ext_low = cast(CastOperation::ZeroExtend, element, low);
        const auto ext_high = cast(CastOperation::ZeroExtend, element, high);
        const auto top = binary(BinaryOperation::ShiftLeft, element, ext_high, constant(element, 64));
        return binary(BinaryOperation::BitOr, element, ext_low, top);
    }

    ValueId insert(std::optional<ValueId> vector, hir::TypeId type, ValueId index, ValueId scalar) {
        if (!wide_vector(type)) {
            if (!vector) return make(ValueKind::Splat, type, {scalar});
            return make(ValueKind::InsertElement, type, {*vector, index, scalar});
        }
        const auto representation = words(type);
        const auto lane = word_indices(index);
        const auto low = cast(CastOperation::Truncate, word_, scalar);
        const auto shifted = binary(BinaryOperation::ShiftRightLogical, type_of(scalar),
                                    scalar, constant(type_of(scalar), 64));
        const auto high = cast(CastOperation::Truncate, word_, shifted);
        // The initial splat already puts the low half in its lane.
        const auto with_low = vector
            ? make(ValueKind::InsertElement, representation, {*vector, lane.low, low})
            : make(ValueKind::Splat, representation, {low});
        return make(ValueKind::InsertElement, representation, {with_low, lane.high, high});
    }

    ValueId from_words(ValueId value, hir::TypeId type) {
        return wide_vector(type) ? cast(CastOperation::Reinterpret, type, value) : value;
    }

    ValueId scalar_operation(const ManagedValue& operation, ValueId index, hir::TypeId element) {
        ManagedValue scalar;
        scalar.kind = operation.kind;
        scalar.type = element;
        scalar.cast = operation.cast;
        scalar.unary = operation.unary;
        scalar.binary = operation.binary;
        for (const auto operand : operation.operands)
            scalar.operands.push_back(extract(operand, index, *module_.type(type_of(operand)).element));
        const bool comparison = (operation.kind == ValueKind::Binary && operation.binary >= BinaryOperation::Equal) ||
                                (operation.kind == ValueKind::Unary && operation.unary == UnaryOperation::IsZero);
        if (comparison) scalar.type = boolean_;
        const auto result = add(std::move(scalar));
        if (!comparison) return result;
        const auto bit = cast(CastOperation::ZeroExtend, element, result);
        return binary(BinaryOperation::Subtract, element, constant(element, 0), bit);
    }

    ValueId expand(const ManagedValue& operation) {
        const auto& operands = operation.operands;
        const auto type = operation.type;
        if (operation.kind == ValueKind::ExtractElement) return extract(operands[0], operands[1], type);
        if (operation.kind == ValueKind::InsertElement) {
            const auto repr = cast(CastOperation::Reinterpret, words(type), operands[0]);
            return from_words(insert(repr, type, operands[1], operands[2]), type);
        }
        const auto lanes = module_.type(type).lanes;
        const auto element = *module_.type(type).element;
        std::optional<ValueId> output;
        for (std::uint32_t lane = 0; lane < lanes; ++lane) {
            const auto index = constant(index_, lane);
            const auto scalar = operation.kind == ValueKind::Splat ? operands[0]
                : scalar_operation(operation, index, element);
            output = insert(output, type, index, scalar);
        }
        return from_words(*output, type);
    }

    ManagedFunction& function_;
    hir::Module& module_;
    hir::TypeId word_;
    hir::TypeId index_;
    hir::TypeId boolean_;
    bool big_endian_;
    std::vector<ValueId>* values_{};
    SourceLocation location_;
    std::optional<InlineSiteId> site_;
    ValueReplacements replacements_;
};

void replace_effect_uses(ManagedFunction& function, EffectId from, EffectId to) {
    for (auto& value : function.values)
        if (value.effect_input == from) value.effect_input = to;
    for (auto& effect : function.effects) {
        if (effect.input == from) effect.input = to;
        for (auto& incoming : effect.incoming)
            if (incoming.effect == from) incoming.effect = to;
    }
    for (auto& block : function.blocks)
        if (block.terminator.effect == from) block.terminator.effect = to;
}

// Splits integers into halves at one width. Parameters and call results
// keep their type and are split after their definitions; call arguments and
// returned values are joined from their halves, so the target sees only
// those boundary forms: truncations, logical right shifts by the half
// width, zero extensions, left shifts by that width, and their bitwise or.
class WideIntegerExpansion {
public:
    WideIntegerExpansion(ManagedFunction& function, hir::Module& module,
                         const Subtarget& subtarget, Diagnostics& diagnostics,
                         unsigned half_bits, const CompilerOptions& options, bool split_floating = false)
        : function_(function), module_(module), subtarget_(subtarget),
          diagnostics_(diagnostics),
          options_(options),
          half_bits_(half_bits), split_floating_(split_floating),
          half_(*module.builtin(half_bits == 64 ? BuiltinType::U64 : BuiltinType::U32)),
          bool_(*module.builtin(BuiltinType::Bool)),
          u32_(*module.builtin(BuiltinType::U32)),
          index_(*module.builtin(BuiltinType::Uptr)) {}

    // A word divide outside a loop is cheaper than preparing the inverse.
    // Put only pure arithmetic in the preheader, even for a zero-trip loop.
    bool invariant_divisions() {
        using Op = BinaryOperation;
        if (!options_.move_loop_invariants || !use_reciprocal()) return false;
        const auto eligible = [&](const ManagedValue& v) {
            return v.kind == ValueKind::Binary && v.binary >= Op::SignedDivide &&
                v.binary <= Op::UnsignedRemainder && integer_bits(v.type) == 32 &&
                !constant_of(v.operands[1]);
        };
        if (!std::ranges::any_of(function_.values, eligible)) return false;
        const DominatorTree dom(function_);
        const LoopForest loops(function_, dom);
        if (loops.loops().empty()) return false;
        const UseLists uses(function_);
        struct Inverse { ValueId divisor, sign, shift, inverse; };
        std::map<std::tuple<std::uint32_t, std::uint32_t, bool>, Inverse> prepared;
        const auto apply_sign = [&](ValueId word, ValueId mask) {
            return binary(Op::Subtract, half_, binary(Op::BitXor, half_, word, mask), mask);
        };
        for (auto& block : function_.blocks) {
            const auto loop = loops.innermost_loop(block.id);
            if (!loop) continue;
            const auto before = loops.loops()[*loop].preheader;
            if (!before) continue;
            current_.clear();
            for (const auto id : block.values) {
                const auto& v = function_.values[id.value];
                if (!eligible(v)) {
                    current_.push_back(id);
                    continue;
                }
                const auto a = v.operands[0], b = v.operands[1];
                const auto den = uses.definition_block(b);
                const auto num = uses.definition_block(a);
                if (!den || !dom.dominates(*den, *before) || !num || dom.dominates(*num, *before)) {
                    current_.push_back(id);
                    continue;
                }
                const auto type = v.type;
                location_ = v.location;
                inline_site_ = v.inline_site;
                const bool sign = v.binary == Op::SignedDivide || v.binary == Op::SignedRemainder;
                const bool rem = v.binary == Op::SignedRemainder || v.binary == Op::UnsignedRemainder;
                auto [it, fresh] = prepared.try_emplace(std::tuple{before->value, b.value, sign});
                if (fresh) {
                    auto& prefix = function_.blocks[before->value].values;
                    current_.swap(prefix);
                    const auto word = cast(CastOperation::Reinterpret, half_, b);
                    const auto mask = sign ? shifted(Op::ShiftRightArithmetic, word, 31) : zero();
                    const auto d = sign ? apply_sign(word, mask) : word;
                    // clz(d | 1) stays below 32 even if d == 0.
                    const auto s = half_clz(binary(Op::BitOr, half_, d, constant(half_, UInt128{1})));
                    it->second = {d, mask, s, reciprocal(binary(Op::ShiftLeft, half_, d, s), false)};
                    current_.swap(prefix);
                }
                const auto [d, mask, s, inverse] = it->second;
                auto word = cast(CastOperation::Reinterpret, half_, a);
                ValueId result_mask;
                if (sign) {
                    const auto negative = shifted(Op::ShiftRightArithmetic, word, 31);
                    word = apply_sign(word, negative);
                    result_mask = rem ? negative : binary(Op::BitXor, half_, mask, negative);
                }
                const auto qr = reciprocal_quotient(word, d, s, inverse);
                auto result = rem ? qr.high : qr.low;
                if (sign) result = apply_sign(result, result_mask);
                replacements_.add(id, cast(CastOperation::Reinterpret, type, result));
            }
            current_.swap(block.values);
        }
        if (prepared.empty()) return false;
        replacements_.apply(function_);
        compact_managed_values(function_);
        return true;
    }

    bool run() {
        if (!uses_wide_values()) return false;
        if (!supported()) return false;
        // Once division has become a loop, folding its divisor is too
        // late. Resolve expressions such as a widened (1 << k) first,
        // and the bound of an order, such as a widened -1.
        if (options_.tree_ccp && std::ranges::any_of(function_.values, [&](const auto& v) {
                if (v.kind != ValueKind::Binary || v.operands.size() != 2 || constant_of(v.operands[1]) ||
                    !wide(function_.values[v.operands[0].value].type)) return false;
                if (v.binary >= BinaryOperation::SignedDivide && v.binary <= BinaryOperation::UnsignedRemainder)
                    return true;
                const auto& bound = function_.values[v.operands[1].value];
                return is_comparison(v.binary) && (bound.kind == ValueKind::Cast || bound.kind == ValueKind::Unary);
            }))
            (void)fold_constants(function_, module_, options_.floating_environment, subtarget_.nan_encoding());
        // A pair of complementary variable shifts needs two selections
        // per half. A split rotate swaps the two halves just once.
        if (options_.peephole2 && options_.tree_dce && half_bits_ == 32 &&
            std::ranges::any_of(function_.values, [&](const auto& v) {
                return v.kind == ValueKind::Binary && v.binary == BinaryOperation::BitOr && wide(v.type);
            })) {
            const UseLists uses(function_);
            for (const auto& b : function_.blocks) for (const auto id : b.values) {
                auto& v = function_.values[id.value];
                if (v.kind != ValueKind::Binary || v.binary != BinaryOperation::BitOr || !wide(v.type)) continue;
                if (const auto r = match_rotate(function_, module_, uses, b.id, id); r && !constant_of(r->amount)) {
                    v.binary = r->operation;
                    v.operands = {r->input, r->amount};
                }
            }
        }
        if (half_bits_ == 32 && options_.tree_ccp)
            shift_words_ = wide_shift_words(function_, module_);
        if (half_bits_ == 32 && options_.tree_sink && options_.optimize_for == OptimizationGoal::Speed) {
            std::optional<UseLists> uses;
            for (const auto& v : function_.values) {
                if (v.kind != ValueKind::Cast || v.cast != CastOperation::Truncate) continue;
                const auto& shifted = function_.values[v.operands.front().value];
                if (shifted.kind == ValueKind::Binary && shifted.binary == BinaryOperation::ShiftRightLogical &&
                    wide(shifted.type) && !constant_of(shifted.operands[1])) {
                    auto n = shifted.operands[1];
                    while (function_.values[n.value].kind == ValueKind::Cast &&
                           function_.values[n.value].cast == CastOperation::ZeroExtend)
                        n = function_.values[n.value].operands.front();
                    const auto& count = function_.values[n.value];
                    if (count.kind == ValueKind::Binary && count.binary == BinaryOperation::Subtract &&
                        is_constant(count.operands[0], UInt128{2 * half_bits_})) {
                        if (!uses) uses.emplace(function_);
                        if (uses->uses(shifted.id).size() == 1) narrow_.insert(shifted.id.value);
                    }
                }
            }
        }
        for (const auto block : block_order()) rebuild(block);
        for (const auto& [id, placeholder] : placeholders_) {
            const auto found = halves_.find(id);
            if (found == halves_.end()) continue;
            replacements_.add(placeholder.low, found->second.low);
            replacements_.add(placeholder.high, found->second.high);
        }
        split_debug_bindings();
        replacements_.apply(function_);
        compact_managed_values(function_);
        return true;
    }

    // Native i128 selection also converts from fields. When exceptions
    // matter, expand just these casts and keep all other wide operations.
    bool expand_native_casts() {
        if (!observe_conversion_exceptions()) return false;
        bool changed = false;
        for (auto& block : function_.blocks) {
            current_.clear();
            for (const auto id : block.values) {
                const auto& value = function_.values[id.value];
                if (value.kind != ValueKind::Cast || !wide(value.type) ||
                    (value.cast != CastOperation::FloatToSignedInteger &&
                     value.cast != CastOperation::FloatToUnsignedInteger) ||
                    floating_bits(function_.values[value.operands.front().value].type) > 64) {
                    current_.push_back(id);
                    continue;
                }
                location_ = value.location;
                inline_site_ = value.inline_site;
                expand_cast(id, value);
                replacements_.add(id, join(id));
                changed = true;
            }
            block.values.swap(current_);
        }
        if (!changed) return false;
        replacements_.apply(function_);
        compact_managed_values(function_);
        return true;
    }

private:
    // ---- Types ----

    unsigned integer_bits(hir::TypeId id) const {
        const auto& type = module_.type(id);
        if (type.kind == hir::Type::Kind::Pointer) return hir::pointer_bits(module_, type.address_space);
        if (split_floating_ && hir::is_floating(module_, id)) return floating_bits(id);
        if (type.kind != hir::Type::Kind::Builtin) return 0;
        switch (type.builtin) {
        case BuiltinType::Bool: case BuiltinType::I8: case BuiltinType::U8: return 8;
        case BuiltinType::I16: case BuiltinType::U16: return 16;
        case BuiltinType::I32: case BuiltinType::U32: return 32;
        case BuiltinType::I64: case BuiltinType::U64: return 64;
        case BuiltinType::I128: case BuiltinType::U128: return 128;
        case BuiltinType::Iptr: case BuiltinType::Uptr: return module_.address_bits;
        default: return 0;
        }
    }

    bool wide(hir::TypeId id) const {
        const auto& type = module_.type(id);
        return type.kind == hir::Type::Kind::Builtin &&
               integer_bits(id) == 2 * half_bits_;
    }

    unsigned floating_bits(hir::TypeId id) const {
        const auto& type = module_.type(id);
        if (type.builtin == BuiltinType::F128 || type.builtin == BuiltinType::F80)
            return 128; // Object representation, including extended80 padding.
        if (type.builtin == BuiltinType::Fptr) return module_.address_bits;
        return type.builtin == BuiltinType::F32 ? 32U
             : type.builtin == BuiltinType::F64 ? 64U : 0U;
    }

    hir::TypeId floating_type(unsigned bits) const {
        return *module_.builtin(bits == 32 ? BuiltinType::F32 : BuiltinType::F64);
    }

    // The operand that a value stores, if it stores one.
    std::optional<ValueId> stored(const ManagedValue& value) const {
        if (value.kind == ValueKind::Store && value.operands.size() == 1)
            return value.operands[0];
        if (value.kind == ValueKind::PointerStore && value.operands.size() == 2)
            return value.operands[1];
        if (value.kind == ValueKind::GlobalStore && value.operands.size() == 1)
            return value.operands[0];
        return std::nullopt;
    }

    bool wide_operand(const ManagedValue& value) const {
        for (const auto operand : value.operands)
            if (wide(function_.values[operand.value].type)) return true;
        for (const auto& incoming : value.incoming)
            if (wide(function_.values[incoming.value.value].type)) return true;
        for (const auto& argument : value.call_arguments)
            if (argument.value && wide(function_.values[argument.value->value].type))
                return true;
        return false;
    }

    bool uses_wide_values() const {
        for (const auto& block : function_.blocks) {
            for (const auto id : block.values) {
                const auto& value = function_.values[id.value];
                if (wide(value.type) || wide_operand(value)) return true;
            }
            if (block.terminator.value &&
                wide(function_.values[block.terminator.value->value].type))
                return true;
        }
        return false;
    }

    // A software float can need pairs on a target that still selects
    // whole wide integers. Keep its other native numeric casts at that
    // boundary and legalize their integer inputs and outputs as needed.
    bool native_numeric_boundary(const ManagedValue& value) const {
        // A target may expand missing arithmetic at a smaller width
        // while still transferring native words through built-ins.
        if (value.kind == ValueKind::MachineInstruction)
            return 2 * half_bits_ <= subtarget_.integer_register_bits() &&
                   subtarget_.selected_integer_bits() < subtarget_.integer_register_bits();
        // A native vector can have a lane wider than a core register.
        // Join a pair at insertion and split it again at extraction.
        if (value.kind == ValueKind::Splat || value.kind == ValueKind::InsertElement ||
            value.kind == ValueKind::ExtractElement)
            return pairs();
        if (value.kind != ValueKind::Cast) return false;
        const auto selected = subtarget_.selected_integer_bits();
        switch (value.cast) {
        case CastOperation::SignedIntegerToFloat:
        case CastOperation::UnsignedIntegerToFloat:
            return (selected > half_bits_ || (selected == half_bits_ && subtarget_.target().select_pair_arithmetic &&
                    floating_bits(value.type) == 64)) && wide(function_.values[value.operands.front().value].type);
        case CastOperation::FloatToSignedInteger:
        case CastOperation::FloatToUnsignedInteger:
            return selected > half_bits_ && wide(value.type);
        default:
            return false;
        }
    }

    // The bits of a vector constant, which a packed unit loads whole.
    bool vector_literal(const ManagedValue& value) const {
        return value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
            vector_type(module_, value.type) && packed_vector_unit(subtarget_) &&
            function_.values[value.operands.front().value].kind == ValueKind::ConstantInteger;
    }

    // Diagnoses the operations on wide integers this pass does not split,
    // before it changes anything.
    bool supported() {
        bool valid = true;
        const auto reject = [&](const ManagedValue& value, std::string what) {
            diagnostics_.error(value.location,
                               what + " on a " + std::to_string(2 * half_bits_) +
                                   "-bit integer has no runtime-free lowering for the target");
            valid = false;
        };
        for (const auto& block : function_.blocks) {
            for (const auto id : block.values) {
                const auto& value = function_.values[id.value];
                if ((!wide(value.type) && !wide_operand(value)) || native_numeric_boundary(value) ||
                    vector_literal(value)) continue;
                switch (value.kind) {
                case ValueKind::Parameter:
                case ValueKind::Undefined:
                case ValueKind::ConstantInteger:
                case ValueKind::ConstantFloating:
                case ValueKind::Unary:
                case ValueKind::Select:
                case ValueKind::Phi:
                case ValueKind::Load:
                case ValueKind::Store:
                case ValueKind::PointerLoad:
                case ValueKind::PointerStore:
                case ValueKind::IndexedLoad:
                case ValueKind::GlobalLoad:
                case ValueKind::GlobalStore:
                case ValueKind::Call:
                    break;
                case ValueKind::Binary:
                    if (half_bits_ == 64 &&
                        (value.binary == BinaryOperation::UnsignedMultiplyHigh ||
                         value.binary == BinaryOperation::SignedMultiplyHigh))
                        reject(value, "a multiply-high");
                    break;
                case ValueKind::Cast: {
                    const auto source = function_.values[value.operands[0].value].type;
                    const bool to_wide = wide(value.type);
                    const auto other = to_wide ? source : value.type;
                    switch (value.cast) {
                    case CastOperation::SignExtend:
                    case CastOperation::ZeroExtend:
                    case CastOperation::Truncate:
                        break;
                    case CastOperation::Reinterpret:
                        if (integer_bits(source) != integer_bits(value.type) &&
                            floating_bits(other) != 2 * half_bits_)
                            reject(value, "a bit reinterpretation");
                        break;
                    case CastOperation::SignedIntegerToFloat:
                    case CastOperation::UnsignedIntegerToFloat:
                    case CastOperation::FloatToSignedInteger:
                    case CastOperation::FloatToUnsignedInteger:
                        if (floating_bits(other) != 32 && floating_bits(other) != 64)
                            reject(value, "a conversion to or from this floating type");
                        break;
                    default:
                        reject(value, "this conversion");
                        break;
                    }
                    break;
                }
                case ValueKind::Intrinsic:
                    if (value.intrinsic != IntrinsicOperation::Expect &&
                        value.intrinsic != IntrinsicOperation::Assume &&
                        !bit_intrinsic_operation(value.intrinsic)) {
                        reject(value, "this intrinsic");
                    }
                    break;
                case ValueKind::Atomic:
                    if (!hir::lock_free_atomic_type(
                            module_, *module_.type(function_.values[value.operands.front().value].type).pointee,
                            subtarget_.target(), subtarget_))
                        reject(value, "an atomic operation");
                    break;
                case ValueKind::PatchValue:
                    if (half_bits_ == 64) reject(value, "a patch value");
                    break;
                case ValueKind::MachineInstruction:
                    reject(value, "a machine instruction");
                    break;
                default:
                    reject(value, "this operation");
                    break;
                }
            }
        }
        return valid;
    }

    // Reverse postorder from the entry, then the unreachable blocks, so that
    // a definition usually precedes its uses.
    std::vector<BlockId> block_order() const {
        std::vector<BlockId> order;
        std::vector<bool> seen(function_.blocks.size());
        std::vector<std::pair<BlockId, std::size_t>> stack{{function_.entry, 0}};
        seen[function_.entry.value] = true;
        std::vector<BlockId> postorder;
        while (!stack.empty()) {
            auto& [block, next] = stack.back();
            const auto& successors = function_.blocks[block.value].terminator.successors;
            if (next < successors.size()) {
                const auto successor = successors[next++];
                if (!seen[successor.value]) {
                    seen[successor.value] = true;
                    stack.push_back({successor, 0});
                }
                continue;
            }
            postorder.push_back(block);
            stack.pop_back();
        }
        order.assign(postorder.rbegin(), postorder.rend());
        for (std::size_t index = 0; index < function_.blocks.size(); ++index)
            if (!seen[index]) order.push_back({static_cast<std::uint32_t>(index)});
        return order;
    }

    // ---- Emission ----

    ValueId add(ManagedValue value) {
        value.id = {static_cast<std::uint32_t>(function_.values.size())};
        value.location = location_;
        value.inline_site = inline_site_;
        const auto id = value.id;
        function_.values.push_back(std::move(value));
        current_.push_back(id);
        return id;
    }

    std::optional<UInt128> constant_of(ValueId id) const {
        const auto& value = function_.values[id.value];
        if (value.kind != ValueKind::ConstantInteger) return std::nullopt;
        const auto bits = integer_bits(value.type);
        if (bits == 0) return std::nullopt;
        return mask_to(UInt128{value.integer, value.integer_high}, bits);
    }

    bool is_constant(ValueId id, UInt128 expected) const {
        const auto found = constant_of(id);
        return found && *found == expected;
    }

    ValueId constant(hir::TypeId type, UInt128 integer) {
        ManagedValue value;
        value.kind = ValueKind::ConstantInteger;
        value.type = type;
        const auto masked = mask_to(integer, std::max(1U, integer_bits(type)));
        value.integer = masked.low;
        value.integer_high = masked.high;
        return add(std::move(value));
    }

    ValueId zero() { return constant(half_, UInt128{}); }

    ValueId floating_constant(unsigned bits, std::uint64_t pattern) {
        ManagedValue value;
        value.kind = ValueKind::ConstantFloating;
        value.type = floating_type(bits);
        value.integer = pattern;
        return add(std::move(value));
    }

    static bool comparison(BinaryOperation operation) {
        return operation >= BinaryOperation::Equal;
    }

    ValueId binary(BinaryOperation operation, hir::TypeId type, ValueId left,
                   ValueId right) {
        const auto bits = integer_bits(type);
        const auto l = constant_of(left);
        const auto r = constant_of(right);
        if (l && r && bits != 0 && !comparison(operation)) {
            if (const auto folded = fold_integer_binary(operation, *l, *r, bits))
                return constant(type, *folded);
        }
        if (l && r && comparison(operation)) {
            const auto operand_bits = integer_bits(function_.values[left.value].type);
            if (const auto folded = fold_integer_binary(operation, *l, *r, operand_bits))
                return constant(bool_, *folded);
        }
        const UInt128 all = mask_to(bit_not(UInt128{}), std::max(1U, bits));
        switch (operation) {
        case BinaryOperation::Add:
        case BinaryOperation::BitOr:
        case BinaryOperation::BitXor:
            if (r && *r == UInt128{}) return left;
            if (l && *l == UInt128{}) return right;
            break;
        case BinaryOperation::Subtract:
        case BinaryOperation::ShiftLeft:
        case BinaryOperation::ShiftRightLogical:
        case BinaryOperation::ShiftRightArithmetic:
            if (r && *r == UInt128{}) return left;
            if (l && *l == UInt128{} && operation != BinaryOperation::Subtract &&
                operation != BinaryOperation::ShiftRightArithmetic) {
                return left;
            }
            break;
        case BinaryOperation::BitAnd:
            if ((r && *r == UInt128{}) || (l && *l == UInt128{}))
                return constant(type, UInt128{});
            if (r && *r == all) return left;
            if (l && *l == all) return right;
            break;
        case BinaryOperation::Multiply:
            if ((r && *r == UInt128{}) || (l && *l == UInt128{}))
                return constant(type, UInt128{});
            if (r && *r == UInt128{1}) return left;
            if (l && *l == UInt128{1}) return right;
            break;
        default:
            break;
        }
        ManagedValue value;
        value.kind = ValueKind::Binary;
        value.binary = operation;
        value.type = comparison(operation) ? bool_ : type;
        value.operands = {left, right};
        return add(std::move(value));
    }

    ValueId compare(BinaryOperation operation, ValueId left, ValueId right) {
        return binary(operation, function_.values[left.value].type, left, right);
    }

    ValueId unary(UnaryOperation operation, hir::TypeId type, ValueId operand) {
        if (const auto known = constant_of(operand)) {
            const auto bits = integer_bits(type);
            if (operation == UnaryOperation::Negate)
                return constant(type, mask_to(negate(*known), bits));
            if (operation == UnaryOperation::BitNot)
                return constant(type, mask_to(bit_not(*known), bits));
        }
        ManagedValue value;
        value.kind = ValueKind::Unary;
        value.unary = operation;
        value.type = type;
        value.operands = {operand};
        return add(std::move(value));
    }

    ValueId cast(CastOperation operation, hir::TypeId type, ValueId operand) {
        const auto source = function_.values[operand.value].type;
        if (source == type) return operand;
        if (const auto known = constant_of(operand); known && !hir::is_floating(module_, type)) {
            if (const auto folded = fold_integer_cast(
                    operation, *known, integer_bits(source), integer_bits(type)))
                return constant(type, *folded);
        }
        ManagedValue value;
        value.kind = ValueKind::Cast;
        value.cast = operation;
        value.type = type;
        value.operands = {operand};
        return add(std::move(value));
    }

    ValueId select(ValueId condition, ValueId truth, ValueId falsity) {
        if (truth == falsity) return truth;
        if (const auto known = constant_of(condition))
            return *known != UInt128{} ? truth : falsity;
        ManagedValue value;
        value.kind = ValueKind::Select;
        value.type = function_.values[truth.value].type;
        value.operands = {condition, truth, falsity};
        return add(std::move(value));
    }

    ValueId flag(ValueId condition) {
        return cast(CastOperation::ZeroExtend, half_, condition);
    }

    ValueId shifted(BinaryOperation operation, ValueId value, unsigned amount) {
        return binary(operation, half_, value, constant(half_, UInt128{amount}));
    }

    // ---- Halves ----

    Pair halves(ValueId id) {
        if (const auto found = halves_.find(id.value); found != halves_.end())
            return found->second;
        if (const auto found = placeholders_.find(id.value);
            found != placeholders_.end()) {
            return found->second;
        }
        // A use before the definition is expanded (a phi input on a back
        // edge or unreachable code) takes placeholders, which the definition
        // replaces at the end.
        const auto placeholder = [&] {
            ManagedValue value;
            value.kind = ValueKind::Phi;
            value.type = half_;
            value.id = {static_cast<std::uint32_t>(function_.values.size())};
            function_.values.push_back(value);
            return value.id;
        };
        const Pair pair{placeholder(), placeholder()};
        placeholders_[id.value] = pair;
        return pair;
    }

    Pair constant_pair(UInt128 value) {
        return {constant(half_, value), constant(half_, shift_right(value, half_bits_))};
    }

    // The full-width value of a wide operand: a kept boundary value itself,
    // otherwise the halves joined.
    ValueId join(ValueId id) {
        if (kept_.contains(id.value)) return id;
        const auto original = function_.values[id.value].type;
        return cast(CastOperation::Reinterpret, original, join(representation(original), halves(id)));
    }

    ValueId join(hir::TypeId type, Pair pair) {
        const auto low = constant_of(pair.low);
        const auto high = constant_of(pair.high);
        if (low && high) return constant(type, bit_or(*low, shift_left(*high, half_bits_)));
        const auto low_value = cast(CastOperation::ZeroExtend, type, pair.low);
        const auto high_value = cast(CastOperation::ZeroExtend, type, pair.high);
        const auto shift = constant(type, UInt128{half_bits_});
        const auto upper = binary(BinaryOperation::ShiftLeft, type, high_value, shift);
        return binary(BinaryOperation::BitOr, type, low_value, upper);
    }

    // Whether the selector computes pairs of the register width whole,
    // through its carry flag.
    bool pairs() const {
        return subtarget_.target().select_pair_arithmetic && half_bits_ == subtarget_.selected_integer_bits();
    }

    hir::TypeId representation(hir::TypeId type) const {
        if (!split_floating_ || !hir::is_floating(module_, type)) return type;
        return *module_.builtin(half_bits_ == 64 ? BuiltinType::U128 : BuiltinType::U64);
    }

    // Splits a kept boundary value after its definition.
    void split(ValueId id) {
        kept_.insert(id.value);
        const auto type = representation(function_.values[id.value].type);
        const auto bits = cast(CastOperation::Reinterpret, type, id);
        const auto low = cast(CastOperation::Truncate, half_, bits);
        const auto high = cast(
            CastOperation::Truncate, half_,
            binary(BinaryOperation::ShiftRightLogical, type, bits,
                   constant(type, UInt128{half_bits_})));
        halves_[id.value] = {low, high};
    }

    ValueId operand(ValueId id) { return replacements_.resolve(id); }

    // ---- Arithmetic on halves ----

    Pair negated(Pair x) {
        const auto low = binary(BinaryOperation::Subtract, half_, zero(), x.low);
        const auto borrow = flag(compare(BinaryOperation::NotEqual, x.low, zero()));
        const auto high = binary(
            BinaryOperation::Subtract, half_,
            binary(BinaryOperation::Subtract, half_, zero(), x.high), borrow);
        return {low, high};
    }

    Pair sum(Pair a, Pair b) {
        const auto low = binary(BinaryOperation::Add, half_, a.low, b.low);
        const auto carry = flag(compare(BinaryOperation::UnsignedLess, low, a.low));
        return {low, binary(BinaryOperation::Add, half_,
                            binary(BinaryOperation::Add, half_, a.high, b.high), carry)};
    }

    Pair difference(Pair a, Pair b) {
        const auto low = binary(BinaryOperation::Subtract, half_, a.low, b.low);
        const auto borrow = flag(compare(BinaryOperation::UnsignedLess, a.low, b.low));
        return {low, binary(BinaryOperation::Subtract, half_,
                            binary(BinaryOperation::Subtract, half_, a.high, b.high),
                            borrow)};
    }

    Pair bitwise(BinaryOperation operation, Pair a, Pair b) {
        return {binary(operation, half_, a.low, b.low),
                binary(operation, half_, a.high, b.high)};
    }

    Pair choose(ValueId condition, Pair truth, Pair falsity) {
        return {select(condition, truth.low, falsity.low),
                select(condition, truth.high, falsity.high)};
    }

    // The high half of the product of two halves, from the target's
    // multiply-high where it has one, else from the four products of their
    // quarters.
    ValueId multiply_high(ValueId x, ValueId y, bool native_only = false) {
        const auto l = constant_of(x);
        const auto r = constant_of(y);
        if (l && r) return constant(half_, shift_right(multiply(*l, *r), half_bits_));
        if ((l && *l == UInt128{}) || (r && *r == UInt128{})) return zero();
        IntegerOperationCostQuery query{half_bits_, false};
        query.native_only = native_only;
        if (subtarget_.integer_operation_cost(CostedIntegerOperation::MultiplyHigh, query)) {
            ManagedValue value;
            value.kind = ValueKind::Binary;
            value.binary = BinaryOperation::UnsignedMultiplyHigh;
            value.type = half_;
            value.operands = {x, y};
            return add(std::move(value));
        }
        const auto quarter = half_bits_ / 2;
        const auto mask = constant(half_, mask_to(bit_not(UInt128{}), quarter));
        const auto low = [&](ValueId v) {
            return binary(BinaryOperation::BitAnd, half_, v, mask);
        };
        const auto high = [&](ValueId v) {
            return shifted(BinaryOperation::ShiftRightLogical, v, quarter);
        };
        const auto product = [&](ValueId a, ValueId b) {
            return binary(BinaryOperation::Multiply, half_, a, b);
        };
        const auto ll_x = low(x);
        const auto ll_y = low(y);
        const auto ll = product(ll_x, ll_y);
        const auto lh_x = low(x);
        const auto lh_y = high(y);
        const auto lh = product(lh_x, lh_y);
        const auto hl_x = high(x);
        const auto hl_y = low(y);
        const auto hl = product(hl_x, hl_y);
        const auto hh_x = high(x);
        const auto hh_y = high(y);
        const auto hh = product(hh_x, hh_y);
        const auto ll_high = high(ll);
        const auto lh_low = low(lh);
        const auto first_middle = binary(BinaryOperation::Add, half_, ll_high, lh_low);
        const auto hl_low = low(hl);
        const auto middle = binary(BinaryOperation::Add, half_, first_middle, hl_low);
        const auto upper = binary(BinaryOperation::Add, half_, hh, high(lh));
        const auto hl_high = high(hl);
        const auto middle_high = high(middle);
        const auto carry = binary(BinaryOperation::Add, half_, hl_high, middle_high);
        return binary(BinaryOperation::Add, half_, upper, carry);
    }

    bool sign_extended(Pair x) const {
        const auto& high = function_.values[x.high.value];
        if (const auto bits = constant_of(x.low)) {
            const auto sign = bits->low >> (half_bits_ - 1);
            return is_constant(x.high, mask_to(negate(UInt128{sign}), half_bits_));
        }
        return high.kind == ValueKind::Binary && high.binary == BinaryOperation::ShiftRightArithmetic &&
               high.operands[0] == x.low && is_constant(high.operands[1], UInt128{half_bits_ - 1});
    }

    bool signed_high_product() const {
        constexpr auto op = CostedIntegerOperation::MultiplyHigh;
        if (subtarget_.integer_operation_cost(op, {half_bits_, true, {}, true})) return true;
        // A word product synthesized by the selector can incorporate the
        // sign for free. Wider products are themselves split by this pass.
        if (half_bits_ != 32) return false;
        const auto cost = subtarget_.integer_operation_cost(op, {half_bits_, true});
        const auto other = subtarget_.integer_operation_cost(op, {half_bits_, false});
        return cost && other && *cost <= *other;
    }

    // A cross product only contributes its low word. If the multiplier
    // discards all but one byte, the top byte is enough for a byte swap.
    ValueId cross_factor(ValueId high, ValueId low) {
        const auto& v = function_.values[high.value];
        if (options_.tree_bit_ccp && v.kind == ValueKind::Intrinsic &&
            v.intrinsic == IntrinsicOperation::Bswap) {
            const auto scale = constant_of(low);
            if (scale && *scale != UInt128{} && mask_to(shift_left(*scale, 8), half_bits_) == UInt128{})
                return shifted(BinaryOperation::ShiftRightLogical, v.operands[0], half_bits_ - 8);
        }
        return high;
    }

    // x * 2^s (2^k + 1) or x * 2^s (2^k - 1) as shifts and one sum or
    // difference, where the two words of the product take longer.
    std::optional<Pair> scaled(Pair x, Pair factor) {
        const auto low = constant_of(factor.low), high = constant_of(factor.high);
        if (!options_.tree_slsr || !low || !high || *low == UInt128{}) return std::nullopt;
        const auto value = bit_or(*low, shift_left(*high, half_bits_));
        const auto zeros = count_trailing_zeros(value, 2 * half_bits_);
        const auto odd = shift_right(value, zeros);
        const auto exponent = [&](UInt128 n) -> std::optional<unsigned> {
            if (bit_and(n, subtract(n, UInt128{1})) != UInt128{}) return std::nullopt;
            return count_trailing_zeros(n, 2 * half_bits_);
        };
        const auto above = exponent(subtract(odd, UInt128{1}));
        const auto shift = above ? above : exponent(cross::add(odd, UInt128{1}));
        if (!shift || *shift >= 2 * half_bits_) return std::nullopt;

        using O = CostedIntegerOperation;
        const bool speed = options_.optimize_for == OptimizationGoal::Speed;
        const auto price = [&](O op, const IntegerOperationCostQuery& query) {
            return speed ? subtarget_.integer_operation_cost(op, query)
                         : subtarget_.integer_operation_instructions(op, query);
        };
        const auto& model = subtarget_.target().cost_model;
        const unsigned carried = model.carry_flag ? 2 : 4;
        const unsigned shifts = model.shifted_operand && model.shifted_operand(subtarget_) ? 3 : 4;
        const auto moved = [&](unsigned n) { return !n ? 0U : n == 1 ? carried : shifts; };
        if (const auto wide = price(O::MultiplyHigh, {half_bits_, false})) {
            // The upper word of x needs a product and an addition of its own,
            // unless it only repeats a sign. The factor must be formed.
            const auto plan = plan_constant_multiplication(subtarget_, options_, half_bits_, false, low->low, false);
            const auto word = plan ? plan->operations : price(O::Multiply, {half_bits_, false, low->low}).value_or(1);
            const bool joint = model.long_product && model.long_product(subtarget_);
            const auto words = sign_extended(x) || is_constant(x.high, {}) ? 1U : 2U;
            if (moved(*shift) + carried + moved(zeros) >= *wide + words + (words - joint) * word) return std::nullopt;
        }
        const auto combine = [&](BinaryOperation op, Pair a, Pair b) {
            if (!pairs()) return op == BinaryOperation::Add ? sum(a, b) : difference(a, b);
            const auto type = *module_.builtin(half_bits_ == 64 ? BuiltinType::U128 : BuiltinType::U64);
            const auto left = join(type, a);
            const auto whole = binary(op, type, left, join(type, b));
            split(whole);
            return halves_.at(whole.value);
        };
        const auto move = [&](Pair y, unsigned n) {
            return n == 1 ? combine(BinaryOperation::Add, y, y) : shift_constant(BinaryOperation::ShiftLeft, y, n);
        };
        const auto top = move(x, *shift);
        return move(combine(above ? BinaryOperation::Add : BinaryOperation::Subtract, top, x), zeros);
    }

    Pair product(Pair a, Pair b) {
        // Once split, the high product hides a shift spanning both words.
        if (const auto bit = power_of_two(b))
            return shift_constant(BinaryOperation::ShiftLeft, a, *bit);
        if (const auto bit = power_of_two(a))
            return shift_constant(BinaryOperation::ShiftLeft, b, *bit);
        if (const auto pair = scaled(a, b)) return *pair;
        if (const auto pair = scaled(b, a)) return *pair;
        // A halfword times a word needs two low products. The carry
        // from the lower one fits above the second product.
        if (half_bits_ == 32 && !subtarget_.integer_operation_cost(
                CostedIntegerOperation::MultiplyHigh, {32, false, {}, true})) {
            const auto small = [&](Pair x) {
                return is_constant(x.high, {}) && known_leading_zeros(function_, module_, x.low) >= 16;
            };
            const bool first = small(a);
            const bool second = small(b);
            if (first && second)
                return {binary(BinaryOperation::Multiply, half_, a.low, b.low), zero()};
            if (first || second) {
                if (second) std::swap(a, b);
                const auto lower = binary(BinaryOperation::BitAnd, half_, b.low, constant(half_, {65535}));
                const auto upper = shifted(BinaryOperation::ShiftRightLogical, b.low, 16);
                const auto lo = binary(BinaryOperation::Multiply, half_, a.low, lower);
                const auto mid = binary(BinaryOperation::Multiply, half_, a.low, upper);
                const auto carry = shifted(BinaryOperation::ShiftRightLogical, lo, 16);
                const auto sum = binary(BinaryOperation::Add, half_, mid, carry);
                const auto tail = binary(BinaryOperation::BitAnd, half_, lo, constant(half_, {65535}));
                const auto high = binary(BinaryOperation::Multiply, half_, a.low, b.high);
                return {binary(BinaryOperation::BitOr, half_, tail, shifted(BinaryOperation::ShiftLeft, sum, 16)),
                        binary(BinaryOperation::Add, half_, high, shifted(BinaryOperation::ShiftRightLogical, sum, 16))};
            }
        }
        const auto low = binary(BinaryOperation::Multiply, half_, a.low, b.low);
        // If both high words only repeat the sign, the signed high product
        // includes both cross terms. Keep the low product unsigned.
        if (sign_extended(a) && sign_extended(b) && signed_high_product())
            return {low, binary(BinaryOperation::SignedMultiplyHigh, half_, a.low, b.low)};
        const auto carry = multiply_high(a.low, b.low);
        const auto low_high = binary(BinaryOperation::Multiply, half_, a.low, cross_factor(b.high, a.low));
        const auto partial = binary(BinaryOperation::Add, half_, carry, low_high);
        const auto high_low = binary(BinaryOperation::Multiply, half_, cross_factor(a.high, b.low), b.low);
        const auto high = binary(BinaryOperation::Add, half_, partial, high_low);
        return {low, high};
    }

    Pair high_product(Pair a, Pair b, bool sign) {
        const auto full_product = [&](ValueId x, ValueId y) {
            return Pair{binary(BinaryOperation::Multiply, half_, x, y),
                        multiply_high(x, y)};
        };
        const auto ll = full_product(a.low, b.low);
        const auto lh = full_product(a.low, b.high);
        const auto hl = full_product(a.high, b.low);
        const auto hh = full_product(a.high, b.high);
        const Pair ll_high{ll.high, zero()};
        const Pair lh_low{lh.low, zero()};
        const auto first_middle = sum(ll_high, lh_low);
        const Pair hl_low{hl.low, zero()};
        const auto middle = sum(first_middle, hl_low);
        const auto upper = sum(hh, Pair{lh.high, zero()});
        const Pair hl_high{hl.high, zero()};
        const Pair middle_high{middle.high, zero()};
        const auto carry = sum(hl_high, middle_high);
        auto high = sum(upper, carry);
        if (sign) {
            const auto a_negative = negative(a);
            high = difference(high, choose(a_negative, b, Pair{zero(), zero()}));
            const auto b_negative = negative(b);
            high = difference(high, choose(b_negative, a, Pair{zero(), zero()}));
        }
        return high;
    }

    // A shift by a constant number of bits below the full width.
    Pair shift_constant(BinaryOperation operation, Pair x, unsigned amount) {
        const auto bits = half_bits_;
        if (amount == 0) return x;
        const bool left = operation == BinaryOperation::ShiftLeft;
        const bool arithmetic = operation == BinaryOperation::ShiftRightArithmetic;
        if (amount >= bits) {
            const auto rest = amount - bits;
            if (left)
                return {zero(), shifted(BinaryOperation::ShiftLeft, x.low, rest)};
            const auto sign = arithmetic
                ? shifted(BinaryOperation::ShiftRightArithmetic, x.high, bits - 1)
                : zero();
            return {shifted(operation, x.high, rest), sign};
        }
        if (left) {
            const auto low = shifted(BinaryOperation::ShiftLeft, x.low, amount);
            const auto upper = shifted(BinaryOperation::ShiftLeft, x.high, amount);
            const auto carry = shifted(BinaryOperation::ShiftRightLogical, x.low, bits - amount);
            return {low, binary(BinaryOperation::BitOr, half_, upper, carry)};
        }
        const auto lower = shifted(BinaryOperation::ShiftRightLogical, x.low, amount);
        const auto carry = shifted(BinaryOperation::ShiftLeft, x.high, bits - amount);
        return {binary(BinaryOperation::BitOr, half_, lower, carry),
                shifted(operation, x.high, amount)};
    }

    // A shift by the count modulo the full width. A count of the half width
    // or more moves one half into the other; within a half, the bits that
    // cross between the halves shift by one and then by the complement of
    // the count, which never reaches the half width.
    Pair shift_variable(BinaryOperation operation, Pair x, ValueId count,
                        ShiftWord word = ShiftWord::Either, bool narrow = false) {
        const auto bits = half_bits_;
        const auto masked = binary(BinaryOperation::BitAnd, half_, count,
                                   constant(half_, UInt128{2 * bits - 1}));
        const auto within = word == ShiftWord::First ? count :
            binary(BinaryOperation::BitAnd, half_, masked, constant(half_, UInt128{bits - 1}));
        if (word == ShiftWord::Second) {
            if (operation == BinaryOperation::ShiftLeft)
                return {zero(), binary(operation, half_, x.low, within)};
            const auto fill = operation == BinaryOperation::ShiftRightArithmetic
                ? shifted(operation, x.high, bits - 1) : zero();
            return {binary(operation, half_, x.high, within), fill};
        }
        const auto complement = binary(BinaryOperation::BitXor, half_, within,
                                       constant(half_, UInt128{bits - 1}));
        const auto across_bit = binary(BinaryOperation::BitAnd, half_, masked,
                                       constant(half_, UInt128{bits}));
        const auto across = compare(BinaryOperation::NotEqual, across_bit, zero());
        if (operation == BinaryOperation::ShiftLeft) {
            const auto low = binary(BinaryOperation::ShiftLeft, half_, x.low, within);
            const auto upper = binary(BinaryOperation::ShiftLeft, half_, x.high, within);
            const auto carry = binary(BinaryOperation::ShiftRightLogical, half_,
                shifted(BinaryOperation::ShiftRightLogical, x.low, 1), complement);
            const auto high = binary(BinaryOperation::BitOr, half_, upper, carry);
            if (word == ShiftWord::First) return {low, high};
            return {select(across, zero(), low), select(across, low, high)};
        }
        const auto fill = operation == BinaryOperation::ShiftRightArithmetic
            ? shifted(BinaryOperation::ShiftRightArithmetic, x.high, bits - 1)
            : zero();
        // A top field narrowed to one word often fits in that word.
        // Keep both cases, but let the common path skip the low product
        // and the shifts that span both words.
        BlockId after{}, large{};
        ValueId high{};
        if (narrow && word == ShiftWord::Either) {
            after = continuation();
            large = division_block();
            const auto merge = division_block();
            ManagedValue hint;
            hint.kind = ValueKind::Intrinsic;
            hint.type = bool_;
            hint.intrinsic = IntrinsicOperation::Expect;
            hint.integer = 1;
            hint.operands = {across};
            division_branch(add(std::move(hint)), {large, merge});
            division_enter(large);
            high = binary(operation, half_, x.high, within);
            division_branch(std::nullopt, {after});
            division_enter(merge);
        }
        const auto upper = binary(operation, half_, x.high, within);
        const auto lower = binary(BinaryOperation::ShiftRightLogical, half_, x.low, within);
        const auto carry = binary(BinaryOperation::ShiftLeft, half_,
            shifted(BinaryOperation::ShiftLeft, x.high, 1), complement);
        const auto low = binary(BinaryOperation::BitOr, half_, lower, carry);
        if (word == ShiftWord::First) return {low, upper};
        if (narrow) {
            const auto merge = block_;
            division_branch(std::nullopt, {after});
            division_enter(after);
            const auto result = division_phi({{large, high}, {merge, low}});
            return {result, division_phi({{large, fill}, {merge, upper}})};
        }
        return {select(across, upper, low), select(across, fill, upper)};
    }

    Pair shift(BinaryOperation operation, Pair x, Pair count, ValueId id) {
        if (const auto known = constant_of(count.low))
            return shift_constant(operation, x,
                                  static_cast<unsigned>(known->low % (2 * half_bits_)));
        const auto it = shift_words_.find(id.value);
        const auto word = it == shift_words_.end() ? ShiftWord::Either : it->second;
        return shift_variable(operation, x, count.low, word, narrow_.contains(id.value));
    }

    // A rotation by the count modulo the full width: a count of the half
    // width or more exchanges the halves first.
    Pair rotate(bool left, Pair x, ValueId count) {
        const auto bits = half_bits_;
        if (const auto known = constant_of(count)) {
            auto amount = static_cast<unsigned>(known->low % (2 * bits));
            if (!left) amount = (2 * bits - amount) % (2 * bits);
            if (amount >= bits) {
                x = {x.high, x.low};
                amount -= bits;
            }
            if (amount == 0) return x;
            const auto lower = shifted(BinaryOperation::ShiftLeft, x.low, amount);
            const auto low_carry = shifted(BinaryOperation::ShiftRightLogical, x.high, bits - amount);
            const auto low = binary(BinaryOperation::BitOr, half_, lower, low_carry);
            const auto upper = shifted(BinaryOperation::ShiftLeft, x.high, amount);
            const auto high_carry = shifted(BinaryOperation::ShiftRightLogical, x.low, bits - amount);
            return {low, binary(BinaryOperation::BitOr, half_, upper, high_carry)};
        }
        auto masked = binary(BinaryOperation::BitAnd, half_, count,
                             constant(half_, UInt128{2 * bits - 1}));
        if (!left) {
            const auto negated = unary(UnaryOperation::Negate, half_, masked);
            const auto mask = constant(half_, UInt128{2 * bits - 1});
            masked = binary(BinaryOperation::BitAnd, half_, negated, mask);
        }
        const auto across_bit = binary(BinaryOperation::BitAnd, half_, masked,
                                       constant(half_, UInt128{bits}));
        const auto across = compare(BinaryOperation::NotEqual, across_bit, zero());
        const Pair swapped = choose(across, Pair{x.high, x.low}, x);
        const auto within = binary(BinaryOperation::BitAnd, half_, masked,
                                   constant(half_, UInt128{bits - 1}));
        const auto complement = binary(BinaryOperation::BitXor, half_, within,
                                       constant(half_, UInt128{bits - 1}));
        const auto funnel = [&](ValueId upper, ValueId lower) {
            const auto first = binary(BinaryOperation::ShiftLeft, half_, upper, within);
            const auto second = binary(BinaryOperation::ShiftRightLogical, half_,
                shifted(BinaryOperation::ShiftRightLogical, lower, 1), complement);
            return binary(BinaryOperation::BitOr, half_, first, second);
        };
        return {funnel(swapped.low, swapped.high), funnel(swapped.high, swapped.low)};
    }

    // A comparison of two wide values: the high halves decide unless they
    // are equal, when the low halves decide as unsigned values.
    ValueId compared(BinaryOperation operation, Pair a, Pair b) {
        if (operation == BinaryOperation::Equal ||
            operation == BinaryOperation::NotEqual) {
            const auto low = binary(BinaryOperation::BitXor, half_, a.low, b.low);
            const auto high = binary(BinaryOperation::BitXor, half_, a.high, b.high);
            const auto different = binary(BinaryOperation::BitOr, half_, low, high);
            return compare(operation, different, zero());
        }
        if (const auto below = constant_of(b.low), above = constant_of(b.high); below && above) {
            const auto bound = bit_or(*below, shift_left(*above, half_bits_));
            if (const auto test = half_test(operation, bound, half_bits_)) {
                const auto half = test->both ? binary(BinaryOperation::BitOr, half_, a.low, a.high) : a.high;
                return compare(test->operation, half, constant(half_, test->bound));
            }
        }
        const auto move = subtarget_.select_cost({half_bits_});
        if (!subtarget_.target().select_pair_arithmetic && move && *move <= 2) return chosen(operation, a, b);
        BinaryOperation strict{};
        BinaryOperation low{};
        switch (operation) {
        case BinaryOperation::SignedLess:
            strict = BinaryOperation::SignedLess;
            low = BinaryOperation::UnsignedLess;
            break;
        case BinaryOperation::SignedLessEqual:
            strict = BinaryOperation::SignedLess;
            low = BinaryOperation::UnsignedLessEqual;
            break;
        case BinaryOperation::SignedGreater:
            strict = BinaryOperation::SignedGreater;
            low = BinaryOperation::UnsignedGreater;
            break;
        case BinaryOperation::SignedGreaterEqual:
            strict = BinaryOperation::SignedGreater;
            low = BinaryOperation::UnsignedGreaterEqual;
            break;
        case BinaryOperation::UnsignedLess:
        case BinaryOperation::UnsignedLessEqual:
            strict = BinaryOperation::UnsignedLess;
            low = operation;
            break;
        default:
            strict = BinaryOperation::UnsignedGreater;
            low = operation;
            break;
        }
        const auto high_decides = compare(strict, a.high, b.high);
        const auto high_equal = compare(BinaryOperation::Equal, a.high, b.high);
        const auto low_decides = compare(low, a.low, b.low);
        const auto tied = binary(BinaryOperation::BitAnd, bool_, high_equal, low_decides);
        return binary(BinaryOperation::BitOr, bool_, high_decides, tied);
    }

    // The same by a conditional move: where the high halves are equal, the
    // order of the low ones replaces theirs. Only the strict order needs no
    // complement, so the others negate it for their readers to fold.
    ValueId chosen(BinaryOperation operation, Pair a, Pair b) {
        using B = BinaryOperation;
        const bool sign = operation == B::SignedLess || operation == B::SignedLessEqual ||
                          operation == B::SignedGreater || operation == B::SignedGreaterEqual;
        bool negate = operation == B::SignedGreaterEqual || operation == B::UnsignedGreaterEqual;
        if (operation == B::SignedGreater || operation == B::UnsignedGreater ||
            operation == B::SignedLessEqual || operation == B::UnsignedLessEqual) {
            const bool greater = operation == B::SignedGreater || operation == B::UnsignedGreater;
            const auto low = constant_of(b.low), high = constant_of(b.high);
            const auto bound = low && high ? std::optional{bit_or(*low, shift_left(*high, half_bits_))} : std::nullopt;
            const auto bits = 2U * half_bits_;
            if (bound && *bound != mask_to(bit_not(UInt128{}), sign ? bits - 1U : bits)) {
                const auto next = mask_to(cross::add(*bound, UInt128{1}), bits);
                b = {constant(half_, mask_to(next, half_bits_)), constant(half_, shift_right(next, half_bits_))};
                negate = greater;
            } else {
                std::swap(a, b);
                negate = !greater;
            }
        }
        const auto equal = compare(B::Equal, a.high, b.high);
        const auto low_less = compare(B::UnsignedLess, a.low, b.low);
        const auto high_less = compare(sign ? B::SignedLess : B::UnsignedLess, a.high, b.high);
        const auto less = select(equal, low_less, high_less);
        return negate ? unary(UnaryOperation::IsZero, bool_, less) : less;
    }

    ValueId negative(Pair x) {
        return compare(BinaryOperation::SignedLess, x.high, zero());
    }

    // ---- Division ----

    std::optional<unsigned> power_of_two(Pair x) const {
        const auto low = constant_of(x.low);
        const auto high = constant_of(x.high);
        if (!low || !high) return std::nullopt;
        const auto value = bit_or(*low, shift_left(*high, half_bits_));
        if (value == UInt128{} || bit_and(value, subtract(value, UInt128{1})) != UInt128{})
            return std::nullopt;
        for (unsigned bit = 0; bit < 2 * half_bits_; ++bit)
            if (value == shift_left(UInt128{1}, bit)) return bit;
        return std::nullopt;
    }

    Pair divide(const ManagedValue& value, Pair a, Pair b) {
        const bool is_signed = value.binary == BinaryOperation::SignedDivide ||
                               value.binary == BinaryOperation::SignedRemainder;
        const bool remainder = value.binary == BinaryOperation::SignedRemainder ||
                               value.binary == BinaryOperation::UnsignedRemainder;
        // A power of two shifts and masks; a signed dividend adds the
        // divisor less one when it is negative.
        if (const auto bit = power_of_two(b); bit && (!is_signed || *bit < 2 * half_bits_ - 1)) {
            if (!is_signed && remainder) {
                const auto mask = mask_to(bit_not(UInt128{}), *bit);
                return bitwise(BinaryOperation::BitAnd, a, constant_pair(mask));
            }
            auto dividend = a;
            if (is_signed && *bit != 0) {
                const auto sign = shift_constant(BinaryOperation::ShiftRightArithmetic,
                                                 a, 2 * half_bits_ - 1);
                dividend = sum(a, shift_constant(BinaryOperation::ShiftRightLogical, sign,
                                                 2 * half_bits_ - *bit));
            }
            const auto quotient = shift_constant(
                is_signed ? BinaryOperation::ShiftRightArithmetic
                          : BinaryOperation::ShiftRightLogical,
                dividend, *bit);
            if (!remainder) return quotient;
            return difference(a, shift_constant(BinaryOperation::ShiftLeft, quotient, *bit));
        }
        // A narrower division must be native or split by a later round.
        IntegerOperationCostQuery half_divide{half_bits_, false};
        half_divide.native_only = true;
        if (!is_signed && is_constant(a.high, UInt128{}) && is_constant(b.high, UInt128{}) &&
            (half_bits_ > subtarget_.selected_integer_bits() ||
             subtarget_.integer_operation_cost(CostedIntegerOperation::Divide, half_divide))) {
            return {binary(value.binary, half_, a.low, b.low), zero()};
        }
        const bool variable_divisor = !constant_of(b.low) || !constant_of(b.high);
        const bool inverse = use_reciprocal();
        // Without a word divide or a count of leading zeros the
        // normalized algorithms cannot pay for their setup. Even then
        // a two-word divisor needs at most one digit of quotient.
        // The short paths still need a software word divide.
        const bool restoring = !inverse && variable_divisor && options_.wide_digit_division &&
            options_.optimize_for == OptimizationGoal::Speed && half_bits_ == 32 &&
            half_bits_ == subtarget_.selected_integer_bits() &&
            !subtarget_.integer_operation_cost(CostedIntegerOperation::Divide, half_divide) &&
            !subtarget_.bit_operation_cost(CostedBitOperation::CountLeadingZeros, half_bits_) &&
            subtarget_.integer_operation_cost(CostedIntegerOperation::Divide, {half_bits_, false}) &&
            subtarget_.integer_operation_cost(CostedIntegerOperation::Multiply, half_divide);
        const bool masks = inverse || restoring;
        const bool digits = masks || (variable_divisor && digit_division_profitable());
        // Pair targets can keep the compact restoring loop at size goals
        // and still use a native divide for two word-sized magnitudes.
        const bool narrow = options_.optimize_for == OptimizationGoal::Size &&
            pairs() &&
            subtarget_.integer_operation_cost(CostedIntegerOperation::Divide, half_divide);
        // The restoring loop produces both results too. Reuse them before
        // its control flow separates a quotient from a following remainder.
        const bool share = digits || narrow || options_.tree_fre;
        if (share) {
            // Two occurrences of the same literal may still have different
            // identities before value numbering.
            const auto literal = constant_of(value.operands[1]);
            for (const auto& result : divisions_)
                if (result.dividend == value.operands[0] && result.is_signed == is_signed &&
                    (result.divisor == value.operands[1] || (literal && is_constant(result.divisor, *literal))))
                    return remainder ? result.rest : result.quotient;
        }
        // Word signs cost one arithmetic shift. Keep them as masks
        // through the digit calculation, including the quotient sign.
        const auto sign = [&](Pair x) {
            return masks ? shifted(BinaryOperation::ShiftRightArithmetic, x.high, half_bits_ - 1)
                         : negative(x);
        };
        const auto apply = [&](Pair x, ValueId sign_bit) {
            if (!masks) return choose(sign_bit, negated(x), x);
            const Pair mask{sign_bit, sign_bit};
            return difference(bitwise(BinaryOperation::BitXor, x, mask), mask);
        };
        ValueId dividend_sign{}, divisor_sign{};
        if (is_signed) {
            dividend_sign = sign(a);
            divisor_sign = sign(b);
            a = apply(a, dividend_sign);
            const bool word = masks && sign_extended(b);
            b = apply(b, divisor_sign);
            if (word) b.high = zero();
        }
        auto [quotient, rest] = digits
            ? divide_digits(a, b, inverse, restoring) : divide_loop(a, b, narrow);
        if (is_signed) {
            const auto both = binary(BinaryOperation::BitXor, masks ? half_ : bool_,
                                     dividend_sign, divisor_sign);
            quotient = apply(quotient, both);
            rest = apply(rest, dividend_sign);
        }
        if (share)
            divisions_.push_back({value.operands[0], value.operands[1], is_signed,
                                  quotient, rest});
        return remainder ? rest : quotient;
    }

    bool use_reciprocal() const {
        return half_bits_ == 32 && use_word_reciprocal(subtarget_, options_);
    }

    bool digit_division_profitable() const {
        if (!options_.wide_digit_division ||
            options_.optimize_for == OptimizationGoal::Size ||
            options_.optimize_for == OptimizationGoal::MinimumSize)
            return false;
        IntegerOperationCostQuery query{half_bits_, false};
        query.native_only = true;
        const auto div = subtarget_.integer_operation_cost(
            CostedIntegerOperation::Divide, query);
        const auto mul = subtarget_.integer_operation_cost(
            CostedIntegerOperation::Multiply, query);
        const auto clz = subtarget_.bit_operation_cost(
            CostedBitOperation::CountLeadingZeros, half_bits_);
        const auto add = subtarget_.integer_operation_cost(
            CostedIntegerOperation::Add, query).value_or(1);
        // Three divides in the longest path, normalization and corrections,
        // versus two words of restoring iterations with carry/borrow chains.
        return div && mul &&
            3ULL * *div + 8ULL * *mul + clz.value_or(40) + 80ULL * add <
                2ULL * half_bits_ * 16 * add;
    }

    BlockId division_block() {
        ManagedEffect effect;
        effect.id = {static_cast<std::uint32_t>(function_.effects.size())};
        effect.kind = EffectKind::Phi;
        effect.location = location_;
        function_.effects.push_back(effect);
        ManagedBlock block;
        block.id = {static_cast<std::uint32_t>(function_.blocks.size())};
        block.effect = effect.id;
        block.location = location_;
        function_.blocks.push_back(block);
        return block.id;
    }

    void division_branch(std::optional<ValueId> condition,
                         std::vector<BlockId> successors) {
        auto& block = function_.blocks[block_.value];
        block.values = std::move(current_);
        current_.clear();
        block.terminator = {condition ? TerminatorKind::ConditionalBranch
                                     : TerminatorKind::Branch,
                            location_, condition, successors, effect_, inline_site_};
        for (const auto target : successors) {
            auto& next = function_.blocks[target.value];
            next.predecessors.push_back(block_);
            function_.effects[next.effect.value].incoming.push_back({block_, effect_});
        }
    }

    void division_enter(BlockId block) {
        block_ = block;
        effect_ = function_.blocks[block.value].effect;
    }

    ValueId division_phi(std::vector<PhiIncoming> incoming) {
        ManagedValue value;
        value.kind = ValueKind::Phi;
        value.type = half_;
        value.incoming = std::move(incoming);
        return add(std::move(value));
    }

    std::pair<Pair, Pair> divide_word(ValueId a, ValueId b) {
        const auto q = binary(BinaryOperation::UnsignedDivide, half_, a, b);
        const Pair quotient{q, zero()};
        const Pair remainder{binary(BinaryOperation::Subtract, half_, a,
            binary(BinaryOperation::Multiply, half_, q, b)), zero()};
        return {quotient, remainder};
    }

    ValueId half_clz(ValueId operand) {
        ManagedValue value;
        value.kind = ValueKind::Intrinsic;
        value.intrinsic = IntrinsicOperation::Clz;
        value.type = u32_;
        value.operands = {operand};
        return cast(CastOperation::ZeroExtend, half_, add(std::move(value)));
    }

    // The bits carried across a word by a left shift, including count zero.
    ValueId shift_carry(ValueId word, ValueId count) {
        const auto first = shifted(BinaryOperation::ShiftRightLogical, word, 1);
        const auto rest = binary(BinaryOperation::BitXor, half_, count,
                                 constant(half_, UInt128{half_bits_ - 1}));
        return binary(BinaryOperation::ShiftRightLogical, half_, first, rest);
    }

    // B = 2^32, B/2 <= d < B. Return floor((B^2 - 1) / d) - B.
    // The line (24 - 16 d/B) / 17 approximates B/(2d) with relative
    // error <= 1/17. Each Newton step squares that error and rounds
    // down by less than four units. After three, 0 < B^2/(2d) - x < 5.
    ValueId reciprocal(ValueId d, bool exact = true) {
        using Op = BinaryOperation;
        const auto intercept = constant(half_, UInt128{0x69696969});
        const auto slope = constant(half_, UInt128{0xf0f0f0f0});
        auto x = binary(Op::Subtract, half_, intercept, multiply_high(d, slope));
        for (unsigned i = 0; i < 3; ++i) {
            const auto factor = unary(UnaryOperation::BitNot, half_, multiply_high(x, d));
            x = shifted(Op::ShiftLeft, multiply_high(x, factor), 1);
        }
        // E = B^2/2 - xd. The remaining increment to 2x is 2E/d.
        // Using 4Ex/B^2 misses by < 100/B. Round E up by 112..127
        // before scaling, so the estimate is high by less than one.
        const auto low = unary(UnaryOperation::BitNot, half_, binary(Op::Multiply, half_, x, d));
        const auto high = unary(UnaryOperation::BitNot, half_, multiply_high(x, d));
        const auto upper = shifted(Op::ShiftLeft, high, 28);
        const auto residual = binary(Op::BitOr, half_, upper, shifted(Op::ShiftRightLogical, low, 4));
        const auto rounded = binary(Op::Add, half_, residual, constant(half_, UInt128{8}));
        const auto extra = shifted(Op::ShiftRightLogical, multiply_high(x, rounded), 26);
        const auto v = binary(Op::Add, half_, shifted(Op::ShiftLeft, x, 1), extra);
        // For a word dividend, subtract one unconditionally. An
        // underestimate below two units still changes its quotient
        // by less than one before flooring (a < B and s <= 31).
        if (!exact) return binary(Op::Subtract, half_, v, constant(half_, UInt128{1}));
        // v == 0 encodes 2B, possible only at the lower endpoint.
        const auto wrap = compare(Op::Equal, v, zero());
        const auto check = multiply_high(v, d);
        const auto over = compare(Op::UnsignedGreaterEqual, check, unary(UnaryOperation::Negate, half_, d));
        return binary(Op::Subtract, half_, v, flag(binary(Op::BitOr, bool_, wrap, over)));
    }

    Pair reciprocal_quotient(ValueId a, ValueId b, ValueId s, ValueId v) {
        using Op = BinaryOperation;
        // floor(a * (B + v) / 2^(64-s)) is at most one short.
        const auto p = multiply_high(a, v);
        const auto avg = binary(Op::Add, half_, p,
            shifted(Op::ShiftRightLogical, binary(Op::Subtract, half_, a, p), 1));
        const auto right = binary(Op::BitXor, half_, s, constant(half_, UInt128{31}));
        const auto q = binary(Op::ShiftRightLogical, half_, avg, right);
        const auto r = binary(Op::Subtract, half_, a, binary(Op::Multiply, half_, q, b));
        const auto up = compare(Op::UnsignedGreaterEqual, r, b);
        const auto hi = select(up, binary(Op::Add, half_, q, constant(half_, UInt128{1})), q);
        const auto rem = select(up, binary(Op::Subtract, half_, r, b), r);
        return {hi, rem};
    }

    // Divide (h,l) by normalized d with h < d. Keep the low word of
    // h*v + l to distinguish a negative trial remainder from a large
    // positive one. Either correction may wrap in word arithmetic.
    Pair reciprocal_digit(Pair n, ValueId d, ValueId v) {
        using Op = BinaryOperation;
        const auto lo = binary(Op::Multiply, half_, n.high, v);
        const auto hi = multiply_high(n.high, v);
        const auto product = sum({lo, hi}, {n.low, n.high});
        auto q = binary(Op::Add, half_, product.high, constant(half_, UInt128{1}));
        auto r = binary(Op::Subtract, half_, n.low, binary(Op::Multiply, half_, d, q));
        const auto down = compare(Op::UnsignedGreater, r, product.low);
        q = select(down, product.high, q);
        r = select(down, binary(Op::Add, half_, r, d), r);
        const auto up = compare(Op::UnsignedGreaterEqual, r, d);
        q = select(up, binary(Op::Add, half_, q, constant(half_, UInt128{1})), q);
        r = select(up, binary(Op::Subtract, half_, r, d), r);
        return {q, r};
    }

    // Divide two words by a normalized word, with high < divisor. Base
    // 2^(word_bits/2) keeps each digit estimate within a hardware divide.
    // Knuth's estimate is at most two too large (Hacker's Delight, divlu).
    Pair divide_normalized(Pair n, ValueId divisor) {
        const auto digit_bits = half_bits_ / 2;
        const auto mask = constant(half_, subtract(shift_left(UInt128{1}, digit_bits), UInt128{1}));
        const auto top = shifted(BinaryOperation::ShiftRightLogical, divisor, digit_bits);
        const auto bottom = binary(BinaryOperation::BitAnd, half_, divisor, mask);
        const auto digit = [&](ValueId high, ValueId low) {
            auto q = binary(BinaryOperation::UnsignedDivide, half_, high, top);
            auto r = binary(BinaryOperation::Subtract, half_, high,
                            binary(BinaryOperation::Multiply, half_, q, top));
            const auto product = binary(BinaryOperation::Multiply, half_, q, bottom);
            r = binary(BinaryOperation::BitOr, half_,
                       shifted(BinaryOperation::ShiftLeft, r, digit_bits), low);
            auto bad = compare(BinaryOperation::UnsignedLess, r, product);
            q = binary(BinaryOperation::Subtract, half_, q, flag(bad));
            r = binary(BinaryOperation::Add, half_, r, select(bad, divisor, zero()));
            // A carry from the first add makes a second correction unnecessary.
            const auto no_carry = compare(BinaryOperation::UnsignedGreaterEqual, r, divisor);
            const auto still_large = compare(BinaryOperation::UnsignedLess, r, product);
            bad = binary(BinaryOperation::BitAnd, bool_, bad,
                binary(BinaryOperation::BitAnd, bool_, no_carry, still_large));
            q = binary(BinaryOperation::Subtract, half_, q, flag(bad));
            r = binary(BinaryOperation::Add, half_, r, select(bad, divisor, zero()));
            const auto rest = binary(BinaryOperation::Subtract, half_, r, product);
            return Pair{q, rest};
        };
        const auto first = digit(n.high, shifted(BinaryOperation::ShiftRightLogical, n.low, digit_bits));
        const auto second = digit(first.high, binary(BinaryOperation::BitAnd, half_, n.low, mask));
        return {binary(BinaryOperation::BitOr, half_,
                       shifted(BinaryOperation::ShiftLeft, first.low, digit_bits), second.low),
                second.high};
    }

    BlockId continuation() {
        const auto head = block_;
        const auto entry_effect = effect_;
        const auto after = division_block();
        auto terminator = function_.blocks[head.value].terminator;
        for (const auto successor : terminator.successors) {
            auto& target = function_.blocks[successor.value];
            std::replace(target.predecessors.begin(), target.predecessors.end(), head, after);
            for (auto& incoming : function_.effects[target.effect.value].incoming)
                if (incoming.predecessor == head) incoming.predecessor = after;
            for (const auto id : target.values)
                for (auto& incoming : function_.values[id.value].incoming)
                    if (incoming.predecessor == head) incoming.predecessor = after;
        }
        const auto after_effect = function_.blocks[after.value].effect;
        replace_effect_uses(function_, entry_effect, after_effect);
        if (terminator.effect == entry_effect) terminator.effect = after_effect;
        function_.blocks[after.value].terminator = terminator;
        return after;
    }

    // For a two-word divisor, dividing by its leading normalized word
    // overestimates the quotient by at most one. Test the low product
    // against the two remaining words and add the divisor back on borrow.
    std::pair<Pair, Pair> correct_digit(Pair a, ValueId d, ValueId d_low, ValueId count, Pair trial) {
        const Pair tail{binary(BinaryOperation::ShiftLeft, half_, a.low, count), trial.high};
        const Pair product{binary(BinaryOperation::Multiply, half_, trial.low, d_low),
                           multiply_high(trial.low, d_low, true)};
        const auto correction = compared(BinaryOperation::UnsignedGreater, product, tail);
        const auto quotient = binary(BinaryOperation::Subtract, half_, trial.low, flag(correction));
        const auto uncorrected = difference(tail, product);
        const auto add_back = choose(correction, Pair{d_low, d}, Pair{zero(), zero()});
        const auto rest = sum(uncorrected, add_back);
        const Pair estimated_quotient{quotient, zero()};
        const auto estimated_remainder = shift_variable(BinaryOperation::ShiftRightLogical, rest, count);
        return {estimated_quotient, estimated_remainder};
    }

    // Both divisor widths use one reciprocal and a common quotient digit.
    // A one-word divisor can require an additional, upper quotient word.
    void reciprocal_digits(Pair a, Pair b, const auto& finish) {
        using Op = BinaryOperation;
        // a >= b on entry. If the high half of b exceeds that of
        // a/2, the quotient is one and no inverse is needed.
        const auto one = division_block();
        const auto more = division_block();
        division_branch(compare(Op::UnsignedGreater, b.high,
                                shifted(Op::ShiftRightLogical, a.high, 1)), {one, more});
        division_enter(one);
        const Pair unit{constant(half_, UInt128{1}), zero()};
        finish(unit, difference(a, b));
        division_enter(more);
        const auto empty = division_block();
        const auto nonzero = division_block();
        const auto bits = binary(Op::BitOr, half_, b.low, b.high);
        division_branch(compare(Op::Equal, bits, zero()), {empty, nonzero});
        division_enter(empty);
        finish(constant_pair(mask_to(bit_not(UInt128{}), 2 * half_bits_)), a);

        division_enter(nonzero);
        // For a general divisor the quotient can be cheap enough
        // that even preparing the inverse dominates. Since a >= b,
        // a one-word dividend also proves the divisor fits. A known
        // word divisor retains its loop-invariant inverse instead.
        if (!is_constant(b.high, UInt128{})) {
            const auto single = division_block();
            const auto pair = division_block();
            division_branch(compare(Op::Equal, a.high, zero()), {single, pair});
            division_enter(single);
            const auto [quotient, rest] = divide_word(a.low, b.low);
            finish(quotient, rest);
            division_enter(pair);
        }
        const auto narrow = compare(Op::Equal, b.high, zero());
        const auto s = half_clz(select(narrow, b.low, b.high));
        const auto bottom = binary(Op::ShiftLeft, half_, b.low, s);
        const auto head = binary(Op::ShiftLeft, half_, b.high, s);
        const auto d = select(narrow, bottom, binary(Op::BitOr, half_, head, shift_carry(b.low, s)));
        const auto v = reciprocal(d);
        const auto start = block_;
        const auto upper = division_block();
        const auto lower = division_block();
        const auto z = zero();
        const auto large = compare(Op::UnsignedGreaterEqual, a.high, b.low);
        division_branch(binary(Op::BitAnd, bool_, narrow, large), {upper, lower});
        division_enter(upper);
        const auto [hi, rem] = reciprocal_quotient(a.high, b.low, s, v);
        division_branch(std::nullopt, {lower});
        division_enter(lower);
        const auto top = division_phi({{start, z}, {upper, hi}});
        const auto rest = division_phi({{start, a.high}, {upper, rem}});
        // Normalize the dividend to three words, then take the two
        // starting at the same position as the leading divisor word.
        const auto low = binary(Op::ShiftLeft, half_, a.low, s);
        const auto shifted_rest = binary(Op::ShiftLeft, half_, rest, s);
        const auto mid = binary(Op::BitOr, half_, shifted_rest, shift_carry(a.low, s));
        const auto high = shift_carry(a.high, s);
        const auto digit = reciprocal_digit(choose(narrow, {low, mid}, {mid, high}), d, v);
        const auto single = division_block();
        const auto wide = division_block();
        division_branch(narrow, {single, wide});
        division_enter(single);
        finish({digit.low, top}, {binary(Op::ShiftRightLogical, half_, digit.high, s), zero()});

        division_enter(wide);
        const auto [quotient, remainder] = correct_digit(a, d, bottom, s, digit);
        finish(quotient, remainder);
    }

    // One quotient digit, with a.high < b. The incoming low word
    // supplies a dividend bit on each step and receives a quotient
    // bit in its place. Only a word divisor can overflow the trial:
    // for a wide divisor even the last trial cannot exceed a.
    void restoring_digit(Pair a, Pair b, ValueId upper, bool word, const auto& finish) {
        using Op = BinaryOperation;
        const auto start = block_;
        const auto loop = division_block();
        const auto done = division_block();
        const auto z = zero();
        const auto steps = constant(half_, UInt128{half_bits_});
        division_branch(std::nullopt, {loop});
        division_enter(loop);
        const auto count = division_phi({{start, steps}});
        const auto q = division_phi({{start, a.low}});
        const auto low = division_phi({{start, a.high}});
        const auto high = word ? z : division_phi({{start, z}});
        const auto shift = [&](ValueId x, ValueId in) {
            const auto left = shifted(Op::ShiftLeft, x, 1);
            const auto carry = shifted(Op::ShiftRightLogical, in, half_bits_ - 1);
            return binary(Op::BitOr, half_, left, carry);
        };
        const Pair trial{shift(low, q), word ? z : shift(high, low)};
        ValueId bit;
        Pair rest;
        if (word) {
            const auto overflow = shifted(Op::ShiftRightLogical, low, half_bits_ - 1);
            const auto fits = compare(Op::UnsignedGreaterEqual, trial.low, b.low);
            bit = binary(Op::BitOr, half_, overflow, flag(fits));
            const auto mask = unary(UnaryOperation::Negate, half_, bit);
            const auto amount = binary(Op::BitAnd, half_, b.low, mask);
            rest = {binary(Op::Subtract, half_, trial.low, amount), z};
        } else {
            const auto fits = compared(Op::UnsignedGreaterEqual, trial, b);
            bit = flag(fits);
            rest = choose(fits, difference(trial, b), trial);
        }
        const auto next = binary(Op::BitOr, half_, shifted(Op::ShiftLeft, q, 1), bit);
        const auto left = binary(Op::Subtract, half_, count, constant(half_, UInt128{1}));
        const auto carry = [&](ValueId node, ValueId value) {
            function_.values[node.value].incoming.push_back({loop, value});
        };
        carry(q, next);
        carry(count, left);
        carry(low, rest.low);
        if (!word) carry(high, rest.high);
        division_branch(compare(Op::NotEqual, left, z), {loop, done});
        division_enter(done);
        finish({next, upper}, rest);
    }

    void word_digits(Pair a, Pair b, bool restoring, const auto& finish) {
        const auto narrow = division_block();
        const auto wide = division_block();
        division_branch(compare(BinaryOperation::Equal, b.high, zero()), {narrow, wide});

        division_enter(narrow);
        const auto zero_divisor = division_block();
        const auto narrow_nonzero = division_block();
        division_branch(compare(BinaryOperation::Equal, b.low, zero()), {zero_divisor, narrow_nonzero});
        division_enter(zero_divisor);
        // Preserve the restoring loop's result for a zero divisor.
        finish(constant_pair(mask_to(bit_not(UInt128{}), 2 * half_bits_)), a);

        division_enter(narrow_nonzero);
        const auto single = division_block();
        const auto double_word = division_block();
        division_branch(compare(BinaryOperation::Equal, a.high, zero()), {single, double_word});
        division_enter(single);
        const auto [single_quotient, single_remainder] = divide_word(a.low, b.low);
        finish(single_quotient, single_remainder);

        division_enter(double_word);
        const auto high_divide = division_block();
        const auto low_divide = division_block();
        const auto high_start = block_;
        const auto z = zero();
        division_branch(compare(BinaryOperation::UnsignedGreaterEqual, a.high, b.low),
                        {high_divide, low_divide});
        division_enter(high_divide);
        const auto high_q = binary(BinaryOperation::UnsignedDivide, half_, a.high, b.low);
        const auto high_r = binary(BinaryOperation::Subtract, half_, a.high,
                                  binary(BinaryOperation::Multiply, half_, high_q, b.low));
        division_branch(std::nullopt, {low_divide});
        division_enter(low_divide);
        const auto q_high = division_phi({{high_start, z}, {high_divide, high_q}});
        const auto r_high = division_phi({{high_start, a.high}, {high_divide, high_r}});
        if (restoring) {
            restoring_digit({a.low, r_high}, b, q_high, true, finish);
            division_enter(wide);
            restoring_digit(a, b, zero(), false, finish);
            return;
        }
        const auto shift = half_clz(b.low);
        const auto normalized = binary(BinaryOperation::ShiftLeft, half_, b.low, shift);
        const auto n_low = binary(BinaryOperation::ShiftLeft, half_, a.low, shift);
        const auto n_upper = binary(BinaryOperation::ShiftLeft, half_, r_high, shift);
        const auto n_carry = shift_carry(a.low, shift);
        const Pair n{n_low, binary(BinaryOperation::BitOr, half_, n_upper, n_carry)};
        const auto qr = divide_normalized(n, normalized);
        finish({qr.low, q_high}, {binary(BinaryOperation::ShiftRightLogical, half_, qr.high, shift), zero()});

        division_enter(wide);
        const auto one = division_block();
        const auto estimate = division_block();
        const auto count = half_clz(b.high);
        division_branch(compare(BinaryOperation::Equal, count, zero()), {one, estimate});
        division_enter(one);
        const Pair one_quotient{constant(half_, UInt128{1}), zero()};
        const auto one_remainder = difference(a, b);
        finish(one_quotient, one_remainder);

        division_enter(estimate);
        const auto d_upper = binary(BinaryOperation::ShiftLeft, half_, b.high, count);
        const auto d_carry = shift_carry(b.low, count);
        const auto d = binary(BinaryOperation::BitOr, half_, d_upper, d_carry);
        const auto d_low = binary(BinaryOperation::ShiftLeft, half_, b.low, count);
        const auto numerator_upper = binary(BinaryOperation::ShiftLeft, half_, a.high, count);
        const auto numerator_carry = shift_carry(a.low, count);
        const Pair numerator{binary(BinaryOperation::BitOr, half_, numerator_upper, numerator_carry),
                             shift_carry(a.high, count)};
        const auto trial = divide_normalized(numerator, d);
        const auto [quotient, remainder] = correct_digit(a, d, d_low, count, trial);
        finish(quotient, remainder);
    }

    std::pair<Pair, Pair> divide_digits(Pair a, Pair b, bool inverse, bool restoring) {
        const auto after = continuation();
        std::vector<std::pair<BlockId, std::pair<Pair, Pair>>> results;
        const auto finish = [&](Pair q, Pair r) {
            results.push_back({block_, {q, r}});
            division_branch(std::nullopt, {after});
        };
        const auto small = division_block();
        const auto nonzero = division_block();
        division_branch(compared(BinaryOperation::UnsignedLess, a, b), {small, nonzero});
        division_enter(small);
        finish({zero(), zero()}, a);

        division_enter(nonzero);
        if (inverse) reciprocal_digits(a, b, finish);
        else word_digits(a, b, restoring, finish);

        division_enter(after);
        const auto result_phi = [&](bool remainder, bool high) {
            std::vector<PhiIncoming> incoming;
            for (const auto& [predecessor, result] : results) {
                const auto pair = remainder ? result.second : result.first;
                incoming.push_back({predecessor, high ? pair.high : pair.low});
            }
            return division_phi(std::move(incoming));
        };
        return {{result_phi(false, false), result_phi(false, true)},
                {result_phi(true, false), result_phi(true, true)}};
    }

    // Restoring division of unsigned values, one quotient bit per pass.
    // The full loop shifts dividend bits into the remainder. With leading
    // zero counts we can shift an aligned divisor down the dividend instead.
    std::pair<Pair, Pair> divide_loop(Pair dividend, Pair divisor, bool try_word) {
        const auto head = block_;
        const auto entry_effect = effect_;
        const BlockId loop{static_cast<std::uint32_t>(function_.blocks.size())};
        const BlockId after{loop.value + 1};
        const auto location = location_;
        auto count_start = constant(u32_, UInt128{2 * half_bits_});
        const auto zero_value = zero();
        IntegerOperationCostQuery word{half_bits_, false};
        word.native_only = true;
        const bool normalize = options_.wide_digit_division &&
            options_.optimize_for != OptimizationGoal::MinimumSize &&
            half_bits_ == subtarget_.selected_integer_bits() &&
            !subtarget_.integer_operation_cost(CostedIntegerOperation::Divide, word) &&
            subtarget_.bit_operation_cost(CostedBitOperation::CountLeadingZeros, half_bits_);
        // With no word divide, align the top bits and shift the divisor
        // down instead. Only the possible quotient bits need a trial.
        // A zero divisor retains the full count and the all-ones quotient.
        if (normalize) {
            const auto a = leading_zeros(dividend);
            const auto b = leading_zeros(divisor);
            const auto delta = binary(BinaryOperation::Subtract, u32_, b, a);
            const auto smaller = compare(BinaryOperation::UnsignedLess, b, a);
            const auto amount = select(smaller, constant(u32_, UInt128{}), delta);
            const auto empty = compare(BinaryOperation::Equal, b, count_start);
            const auto distance = select(empty, constant(u32_, UInt128{2 * half_bits_ - 1}), amount);
            count_start = binary(BinaryOperation::Add, u32_, distance, constant(u32_, UInt128{1}));
            divisor = shift_variable(BinaryOperation::ShiftLeft, divisor,
                                     cast(CastOperation::ZeroExtend, half_, distance));
        }
        // A zero divisor still goes through the original loop.
        std::optional<ValueId> narrow;
        if (try_word) {
            const auto high = binary(BinaryOperation::BitOr, half_, dividend.high, divisor.high);
            const auto small = compare(BinaryOperation::Equal, high, zero_value);
            const auto valid = compare(BinaryOperation::NotEqual, divisor.low, zero_value);
            narrow = binary(BinaryOperation::BitAnd, bool_, small, valid);
        }

        // The continuation receives the rest of the block and its terminator.
        function_.blocks[head.value].values = std::move(current_);
        current_.clear();
        auto terminator = function_.blocks[head.value].terminator;
        for (const auto successor : terminator.successors) {
            auto& target = function_.blocks[successor.value];
            std::replace(target.predecessors.begin(), target.predecessors.end(),
                         head, after);
            for (auto& incoming : function_.effects[target.effect.value].incoming)
                if (incoming.predecessor == head) incoming.predecessor = after;
            for (const auto id : target.values)
                for (auto& incoming : function_.values[id.value].incoming)
                    if (incoming.predecessor == head) incoming.predecessor = after;
        }
        const auto new_effect = [&](EffectKind kind) {
            ManagedEffect effect;
            effect.id = {static_cast<std::uint32_t>(function_.effects.size())};
            effect.location = location;
            effect.kind = kind;
            function_.effects.push_back(effect);
            return effect.id;
        };
        const auto loop_effect = new_effect(EffectKind::Phi);
        const auto after_effect = new_effect(EffectKind::Phi);
        // Everything after the division now follows the loop.
        replace_effect_uses(function_, entry_effect, after_effect);
        terminator.effect =
            terminator.effect == entry_effect ? after_effect : terminator.effect;
        function_.effects[loop_effect.value].incoming = {{head, entry_effect},
                                                         {loop, loop_effect}};
        function_.effects[after_effect.value].incoming = {{loop, loop_effect}};

        auto& start = function_.blocks[head.value];
        start.terminator = {TerminatorKind::Branch, location, std::nullopt, {loop},
                            entry_effect, inline_site_};

        ManagedBlock body;
        body.id = loop;
        body.location = location;
        body.predecessors = {head, loop};
        body.effect = loop_effect;
        ManagedBlock rest;
        rest.id = after;
        rest.location = location;
        rest.predecessors = {loop};
        rest.effect = after_effect;
        rest.terminator = terminator;
        function_.blocks.push_back(std::move(body));
        function_.blocks.push_back(std::move(rest));

        block_ = loop;
        const auto phi = [&](hir::TypeId type, ValueId initial) {
            ManagedValue value;
            value.kind = ValueKind::Phi;
            value.type = type;
            value.incoming = {{head, initial}};
            return add(std::move(value));
        };
        const auto count = phi(u32_, count_start);
        const auto pair_phi = [&](Pair x) { return Pair{phi(half_, x.low), phi(half_, x.high)}; };
        const Pair zeros{zero_value, zero_value};
        const auto q = pair_phi(normalize ? zeros : dividend);
        const auto r = pair_phi(normalize ? dividend : zeros);
        const auto d = normalize ? pair_phi(divisor) : divisor;
        const auto top = half_bits_ - 1;
        auto trial = r;
        if (!normalize) {
            const auto low = shifted(BinaryOperation::ShiftLeft, r.low, 1);
            const auto carry = shifted(BinaryOperation::ShiftRightLogical, q.high, top);
            trial.low = binary(BinaryOperation::BitOr, half_, low, carry);
            const auto high = shifted(BinaryOperation::ShiftLeft, r.high, 1);
            const auto upper = shifted(BinaryOperation::ShiftRightLogical, r.low, top);
            trial.high = binary(BinaryOperation::BitOr, half_, high, upper);
        }
        const auto quotient_low = shifted(BinaryOperation::ShiftLeft, q.low, 1);
        const auto quotient_high = shifted(BinaryOperation::ShiftLeft, q.high, 1);
        const auto quotient_carry = shifted(BinaryOperation::ShiftRightLogical, q.low, top);
        const Pair shifted_quotient{quotient_low,
            binary(BinaryOperation::BitOr, half_, quotient_high, quotient_carry)};
        const auto fits = compared(BinaryOperation::UnsignedGreaterEqual, trial, d);
        const auto bit = flag(fits);
        // Subtract the divisor, or zero when it does not fit.
        Pair next_rest;
        if (normalize) {
            next_rest = choose(fits, difference(trial, d), trial);
            const auto next = shift_constant(BinaryOperation::ShiftRightLogical, d, 1);
            function_.values[d.low.value].incoming.push_back({loop, next.low});
            function_.values[d.high.value].incoming.push_back({loop, next.high});
        } else {
            const auto mask = unary(UnaryOperation::Negate, half_, bit);
            next_rest = difference(trial, bitwise(BinaryOperation::BitAnd, d, Pair{mask, mask}));
        }
        const Pair next_quotient{
            binary(BinaryOperation::BitOr, half_, shifted_quotient.low, bit),
            shifted_quotient.high};
        const auto next_count = binary(BinaryOperation::Subtract, u32_, count,
                                       constant(u32_, UInt128{1}));
        const auto more = compare(BinaryOperation::NotEqual, next_count,
                                  constant(u32_, UInt128{}));
        for (const auto& [node, next] :
             {std::pair{count, next_count}, std::pair{q.low, next_quotient.low},
              std::pair{q.high, next_quotient.high}, std::pair{r.low, next_rest.low},
              std::pair{r.high, next_rest.high}}) {
            function_.values[node.value].incoming.push_back({loop, next});
        }
        auto& loop_block = function_.blocks[loop.value];
        loop_block.values = std::move(current_);
        current_.clear();
        loop_block.terminator = {TerminatorKind::ConditionalBranch, location, more,
                                 {loop, after}, loop_effect, inline_site_};

        if (narrow) {
            const auto single = division_block();
            auto& entry = function_.blocks[head.value];
            entry.terminator = {TerminatorKind::ConditionalBranch, location, narrow, {single, loop},
                                entry_effect, inline_site_};
            auto& fast = function_.blocks[single.value];
            fast.predecessors.push_back(head);
            function_.effects[fast.effect.value].incoming.push_back({head, entry_effect});
            division_enter(single);
            const auto [quotient, remainder] = divide_word(dividend.low, divisor.low);
            division_branch(std::nullopt, {after});
            division_enter(after);
            const auto join = [&](Pair fast_result, Pair slow_result) {
                return Pair{division_phi({{loop, slow_result.low}, {single, fast_result.low}}),
                            division_phi({{loop, slow_result.high}, {single, fast_result.high}})};
            };
            const auto result = join(quotient, next_quotient);
            const auto residue = join(remainder, next_rest);
            return {result, residue};
        }
        division_enter(after);
        return {next_quotient, next_rest};
    }

    // ---- Floating conversions ----

    // The leading zeros of a wide value as a u32: of the high half, plus
    // those of the low half when the high half is zero.
    ValueId leading_zeros(Pair x) {
        const auto count = [&](ValueId half) {
            ManagedValue value;
            value.kind = ValueKind::Intrinsic;
            value.intrinsic = IntrinsicOperation::Clz;
            value.type = u32_;
            value.operands = {half};
            return add(std::move(value));
        };
        const auto empty = compare(BinaryOperation::Equal, x.high, zero());
        const auto mask = unary(UnaryOperation::Negate, u32_,
                                cast(CastOperation::ZeroExtend, u32_, empty));
        const auto high = count(x.high);
        const auto low = binary(BinaryOperation::BitAnd, u32_, count(x.low), mask);
        return binary(BinaryOperation::Add, u32_, high, low);
    }

    // An integer to f32 or f64. The magnitude is normalized so that its top
    // bit is set; its leading 31 bits (and for f64 the next 31) convert
    // exactly from signed words that carry the value's sign, every bit below
    // folded into the last word's lowest bit, below the rounding position.
    // The one conversion or addition that rounds sees the signed value, so
    // it rounds in the current mode, and the scaling by a power of two that
    // follows is exact apart from overflow to infinity.
    ValueId to_floating(Pair x, bool is_signed, unsigned bits) {
        const auto i32 = *module_.builtin(BuiltinType::I32);
        const auto sign = is_signed ? negative(x) : constant(bool_, UInt128{});
        const auto magnitude = is_signed ? choose(sign, negated(x), x) : x;
        const auto zeros = leading_zeros(magnitude);
        const auto normal = shift_variable(BinaryOperation::ShiftLeft, magnitude,
                                           cast(CastOperation::ZeroExtend, half_, zeros));
        const auto word_mask = constant(half_, UInt128{0x7fffffffU});
        const auto signed_word = [&](ValueId word) {
            const auto narrow = cast(CastOperation::Truncate, i32, word);
            return select(sign, unary(UnaryOperation::Negate, i32, narrow), narrow);
        };
        const auto convert = [&](ValueId word) {
            ManagedValue value;
            value.kind = ValueKind::Cast;
            value.cast = CastOperation::SignedIntegerToFloat;
            value.type = floating_type(bits);
            value.operands = {signed_word(word)};
            return add(std::move(value));
        };
        const auto floating_binary = [&](BinaryOperation operation, ValueId left,
                                         ValueId right) {
            ManagedValue value;
            value.kind = ValueKind::Binary;
            value.binary = operation;
            value.type = floating_type(bits);
            value.operands = {left, right};
            return add(std::move(value));
        };
        // The leading word is bits 127-97 of the normalized value.
        const auto leading = half_bits_ == 64
            ? shifted(BinaryOperation::ShiftRightLogical, normal.high, 33)
            : shifted(BinaryOperation::ShiftRightLogical, normal.high, 1);
        ValueId rounded;
        ValueId exponent;
        if (bits == 32) {
            const auto below = binary(
                BinaryOperation::BitOr, half_,
                binary(BinaryOperation::BitAnd, half_, normal.high,
                       constant(half_, mask_to(bit_not(UInt128{}), half_bits_ - 31))),
                normal.low);
            const auto word = binary(BinaryOperation::BitOr, half_, leading,
                                     flag(compare(BinaryOperation::NotEqual, below, zero())));
            rounded = convert(word);
            // The leading word counts in units of 2^(97 - zeros).
            exponent = binary(BinaryOperation::Subtract, u32_,
                              constant(u32_, UInt128{127 + 2 * half_bits_ - 31}), zeros);
            const auto scale_bits = binary(BinaryOperation::ShiftLeft, u32_, exponent,
                                           constant(u32_, UInt128{23}));
            ManagedValue scale;
            scale.kind = ValueKind::Cast;
            scale.cast = CastOperation::Reinterpret;
            scale.type = floating_type(32);
            scale.operands = {scale_bits};
            return floating_binary(BinaryOperation::Multiply, rounded, add(std::move(scale)));
        }
        // The second word is bits 96-66.
        const auto second = binary(
            BinaryOperation::BitAnd, half_,
            half_bits_ == 64
                ? shifted(BinaryOperation::ShiftRightLogical, normal.high, 2)
                : shift_constant(BinaryOperation::ShiftRightLogical, normal, 2).low,
            word_mask);
        const auto below = half_bits_ == 64
            ? binary(BinaryOperation::BitOr, half_,
                     binary(BinaryOperation::BitAnd, half_, normal.high,
                            constant(half_, UInt128{3})), normal.low)
            : binary(BinaryOperation::BitAnd, half_, normal.low,
                     constant(half_, UInt128{3}));
        const auto last = binary(BinaryOperation::BitOr, half_, second,
                                 flag(compare(BinaryOperation::NotEqual, below, zero())));
        const auto leading_float = convert(leading);
        const auto scale_float = floating_constant(64, 0x41e0000000000000ULL);
        const auto upper = floating_binary(BinaryOperation::Multiply, leading_float, scale_float);
        rounded = floating_binary(BinaryOperation::Add, upper, convert(last));
        // The words count in units of 2^(66 - zeros).
        exponent = binary(BinaryOperation::Subtract, u32_,
                          constant(u32_, UInt128{1023 + 2 * half_bits_ - 62}), zeros);
        const auto u64 = *module_.builtin(BuiltinType::U64);
        const auto wide_exponent = cast(CastOperation::ZeroExtend, u64, exponent);
        const auto exponent_shift = constant(u64, UInt128{52});
        const auto scale_bits = binary(BinaryOperation::ShiftLeft, u64, wide_exponent, exponent_shift);
        ManagedValue scale;
        scale.kind = ValueKind::Cast;
        scale.cast = CastOperation::Reinterpret;
        scale.type = floating_type(64);
        scale.operands = {scale_bits};
        return floating_binary(BinaryOperation::Multiply, rounded, add(std::move(scale)));
    }

    bool observe_conversion_exceptions() const {
        const auto& environment = options_.floating_environment;
        constexpr auto exceptions = floating::exception_set(floating::Exception::Inexact) |
                                    floating::exception_set(floating::Exception::DenormalOperand);
        return (environment.traps & exceptions) &&
               exception_behavior(function_, module_, environment) != floating::ExceptionBehavior::Ignore;
    }

    ValueId conversion_sign(ValueId value, unsigned bits, ValueId sign, ValueId large) {
        if (!observe_conversion_exceptions()) return sign;

        // Integer shifts alone lose the exceptions of a conversion. Add a
        // same-sign 2^p, where p is the number of fraction bits. The sum
        // has unit spacing, so it raises inexact exactly for a fraction.
        // Larger inputs are already integers. Zero them before adding to
        // avoid rounding or overflowing, and take the sign from the sum.
        const auto type = floating_type(bits);
        const auto scale = floating_constant(
            bits, bits == 32 ? 0x4b000000U : 0x4330000000000000ULL);
        const auto offset = select(sign, unary(UnaryOperation::Negate, type, scale), scale);
        const auto zero_float = floating_constant(bits, 0);
        const auto input = cast(CastOperation::Reinterpret, type, value);
        const auto bounded = select(large, zero_float, input);
        const auto rounded = binary(BinaryOperation::Add, type, offset, bounded);
        return compare(BinaryOperation::SignedLess, rounded, zero_float);
    }

    Pair truncate_double(ValueId value, Pair raw, ValueId exponent, bool known_large) {
        // Put the implicit one at bit 63. Every representable
        // magnitude >= 1 then needs only a right shift, including
        // integers with more than 53 significant positions.
        const auto aligned = shift_constant(BinaryOperation::ShiftLeft, raw, 11);
        const auto leading = constant(half_, UInt128{0x80000000});
        const Pair significand{aligned.low, binary(BinaryOperation::BitOr, half_, aligned.high, leading)};
        const auto count = binary(BinaryOperation::Subtract, half_,
                                  constant(half_, UInt128{1023 + 63}), exponent);
        const auto scaled = shift_variable(BinaryOperation::ShiftRightLogical, significand, count);
        auto magnitude = scaled;
        if (!known_large) {
            const auto small = compare(BinaryOperation::UnsignedLess, exponent,
                                       constant(half_, UInt128{1023}));
            magnitude = choose(small, {zero(), zero()}, scaled);
        }
        const auto sign = shifted(BinaryOperation::ShiftRightArithmetic, raw.high, 31);
        if (observe_conversion_exceptions()) {
            const auto integral = compare(BinaryOperation::UnsignedGreaterEqual, exponent,
                                          constant(half_, UInt128{1023 + 52}));
            const auto negative = compare(BinaryOperation::NotEqual, sign, zero());
            const auto sign_bit = conversion_sign(value, 64, negative, integral);
            return choose(sign_bit, negated(magnitude), magnitude);
        }
        const Pair mask{sign, sign};
        return difference(bitwise(BinaryOperation::BitXor, magnitude, mask), mask);
    }

    // An f32 or f64 to an integer, truncated toward zero from its fields:
    // the significand with its leading one shifts left or right by its
    // exponent. Values of magnitude below one give zero; a value out of
    // range has no defined result.
    Pair from_floating(ValueId value, unsigned bits) {
        if (half_bits_ == 32 && bits == 64) {
            const auto u64 = *module_.builtin(BuiltinType::U64);
            const auto raw_value = cast(CastOperation::Reinterpret, u64, value);
            split(raw_value);
            const auto raw = halves(raw_value);
            const auto exponent_bits = shifted(BinaryOperation::ShiftRightLogical, raw.high, 20);
            const auto exponent_mask = constant(half_, UInt128{0x7ff});
            const auto exponent = binary(BinaryOperation::BitAnd, half_, exponent_bits, exponent_mask);
            // With hardware double precision, magnitudes below 2^31
            // can truncate directly to a signed word. Check the exponent
            // before converting so no valid input can overflow the word.
            const auto software = subtarget_.target().software_float_expansion;
            if (options_.optimize_for != OptimizationGoal::Speed || split_floating_ ||
                subtarget_.selected_integer_bits() != 32 ||
                (software && software_float_width(software(subtarget_, true), 64)) ||
                exception_behavior(function_, module_, options_.floating_environment) !=
                    floating::ExceptionBehavior::Ignore)
                return truncate_double(value, raw, exponent, false);

            const auto after = continuation();
            const auto narrow = division_block();
            const auto wide = division_block();
            const auto fits = compare(BinaryOperation::UnsignedLess, exponent,
                                      constant(half_, UInt128{1023 + 31}));
            division_branch(fits, {narrow, wide});
            division_enter(narrow);
            const auto i32 = *module_.builtin(BuiltinType::I32);
            const auto low = cast(CastOperation::Reinterpret, half_,
                                  cast(CastOperation::FloatToSignedInteger, i32, value));
            const auto high = shifted(BinaryOperation::ShiftRightArithmetic, low, 31);
            division_branch(std::nullopt, {after});
            division_enter(wide);
            const auto pair = truncate_double(value, raw, exponent, true);
            division_branch(std::nullopt, {after});
            division_enter(after);
            return {division_phi({{narrow, low}, {wide, pair.low}}),
                    division_phi({{narrow, high}, {wide, pair.high}})};
        }
        const auto word = bits == 32 ? *module_.builtin(BuiltinType::U32) : half_;
        ManagedValue reinterpret;
        reinterpret.kind = ValueKind::Cast;
        reinterpret.cast = CastOperation::Reinterpret;
        reinterpret.type = word;
        reinterpret.operands = {value};
        const auto raw = cast(CastOperation::ZeroExtend, half_, add(std::move(reinterpret)));
        const unsigned fraction = bits == 32 ? 23 : 52;
        const unsigned exponent_mask = bits == 32 ? 0xff : 0x7ff;
        const unsigned bias = bits == 32 ? 127 : 1023;
        const auto exponent_bits = shifted(BinaryOperation::ShiftRightLogical, raw, fraction);
        const auto exponent_mask_value = constant(half_, UInt128{exponent_mask});
        const auto exponent = binary(BinaryOperation::BitAnd, half_, exponent_bits, exponent_mask_value);
        const auto fraction_bits = binary(BinaryOperation::BitAnd, half_, raw,
            constant(half_, subtract(shift_left(UInt128{1}, fraction), UInt128{1})));
        const auto leading = constant(half_, shift_left(UInt128{1}, fraction));
        const auto significand = binary(BinaryOperation::BitOr, half_, fraction_bits, leading);
        const auto point = constant(half_, UInt128{bias + fraction});
        const auto left = compare(BinaryOperation::UnsignedGreaterEqual, exponent, point);
        const auto small = compare(BinaryOperation::UnsignedLess, exponent,
                                   constant(half_, UInt128{bias}));
        const Pair significand_pair{significand, zero()};
        const auto left_shift = binary(BinaryOperation::Subtract, half_, exponent, point);
        const auto raised = shift_variable(BinaryOperation::ShiftLeft, significand_pair, left_shift);
        const auto lowered = binary(BinaryOperation::ShiftRightLogical, half_, significand,
                                    binary(BinaryOperation::Subtract, half_, point, exponent));
        const Pair magnitude = choose(
            left, raised, Pair{select(small, zero(), lowered), zero()});
        const auto sign_bit = shifted(BinaryOperation::ShiftRightLogical, raw, bits - 1);
        const auto sign = compare(BinaryOperation::NotEqual, sign_bit, zero());
        const auto negative = conversion_sign(value, bits, sign, left);
        return choose(negative, negated(magnitude), magnitude);
    }

    // ---- Memory ----

    struct HalfAddresses {
        ValueId low;
        ValueId high;
        hir::TypeId type;
    };

    // The addresses of the halves of a wide object at `pointer`, as
    // pointers to halves with the object's volatility; a const object may
    // still be initialized.
    HalfAddresses half_addresses(ValueId pointer) {
        const auto pointer_type = function_.values[pointer.value].type;
        const auto pointee = *module_.type(pointer_type).pointee;
        const bool is_volatile = module_.type(pointee).is_volatile;
        const bool may_alias = module_.type(pointee).may_alias;
        const auto element =
            module_.add_qualifiers(half_, false, is_volatile, may_alias);
        const auto half_pointer = module_.pointer_to(element);
        const auto base = cast(CastOperation::Reinterpret, half_pointer, pointer);
        const auto at = [&](unsigned index) {
            if (index == 0) return base;
            ManagedValue value;
            value.kind = ValueKind::IndexedAddress;
            value.type = half_pointer;
            value.operands = {base, constant(index_, UInt128{index})};
            return add(std::move(value));
        };
        const bool little =
            subtarget_.target().data_layout.byte_order == ByteOrder::Little;
        return {at(little ? 0 : 1), at(little ? 1 : 0), element};
    }

    // Where the low or high half of `access` starts in the record object
    // that the access path reaches (ManagedValue::access_offset).
    std::optional<std::uint64_t> half_offset(const ManagedValue& access, bool high) const {
        if (!access.access_offset) return std::nullopt;
        const bool little =
            subtarget_.target().data_layout.byte_order == ByteOrder::Little;
        return *access.access_offset + (high == little ? half_bits_ / 8 : 0);
    }

    unsigned half_alignment(const ManagedValue& access, hir::TypeId wide_type) const {
        auto alignment = access.memory_alignment;
        if (alignment == 0) {
            alignment = static_cast<unsigned>(
                hir::natural_alignment(module_, wide_type, subtarget_.target())
                    .value_or(1));
        }
        return alignment >= half_bits_ / 8 ? 0 : alignment;
    }

    // An operation of the effect chain, placed after the current effect.
    ValueId chained(ManagedValue value, std::optional<EffectId> output = std::nullopt) {
        value.effect_input = effect_;
        if (output) {
            value.effect_output = *output;
        } else {
            ManagedEffect effect;
            effect.id = {static_cast<std::uint32_t>(function_.effects.size())};
            effect.location = location_;
            effect.kind = EffectKind::Operation;
            function_.effects.push_back(effect);
            value.effect_output = effect.id;
        }
        const auto id = add(std::move(value));
        auto& effect = function_.effects[function_.values[id.value].effect_output->value];
        effect.input = effect_;
        effect.operation = id;
        effect_ = *function_.values[id.value].effect_output;
        return id;
    }

    // The address of the wide object that a load or store accesses.
    ValueId object_address(const ManagedValue& value) {
        if (value.slot) {
            auto& slot = function_.slots[value.slot->value];
            slot.address_taken = true;
            ManagedValue address;
            address.kind = ValueKind::SlotAddress;
            address.type = module_.pointer_to(slot.type);
            address.slot = value.slot;
            return add(std::move(address));
        }
        if (value.object) {
            ManagedValue address;
            address.kind = ValueKind::GlobalAddress;
            address.type = module_.pointer_to(module_.object(*value.object).type);
            address.object = value.object;
            return add(std::move(address));
        }
        if (value.kind == ValueKind::IndexedLoad) {
            ManagedValue address;
            address.kind = ValueKind::IndexedAddress;
            address.type = function_.values[value.operands[0].value].type;
            address.operands = {operand(value.operands[0]), operand(value.operands[1])};
            return add(std::move(address));
        }
        return operand(value.operands[0]);
    }

    Pair load(const ManagedValue& value) {
        const auto addresses = half_addresses(object_address(value));
        const auto alignment = half_alignment(value, value.type);
        const auto access = [&](ValueId address, bool high, std::optional<EffectId> output) {
            ManagedValue load;
            load.kind = ValueKind::PointerLoad;
            load.type = addresses.type;
            load.operands = {address};
            load.memory_alignment = alignment;
            load.type_classes = value.type_classes;
            load.access_record = value.access_record;
            load.access_offset = half_offset(value, high);
            load.is_volatile_access = module_.type(addresses.type).is_volatile;
            const auto id = chained(std::move(load), output);
            return addresses.type == half_
                ? id : cast(CastOperation::Reinterpret, half_, id);
        };
        const auto low = access(addresses.low, false, std::nullopt);
        const auto high = access(addresses.high, true, value.effect_output);
        return {low, high};
    }

    void store(const ManagedValue& value, ValueId source) {
        const auto addresses = half_addresses(object_address(value));
        const auto alignment = half_alignment(value, function_.values[source.value].type);
        const auto pair = halves(source);
        const auto access = [&](ValueId address, ValueId half, bool high,
                                std::optional<EffectId> output) {
            ManagedValue store;
            store.kind = ValueKind::PointerStore;
            store.type = *module_.builtin(BuiltinType::Void);
            store.operands = {address, half};
            store.memory_alignment = alignment;
            store.type_classes = value.type_classes;
            store.access_record = value.access_record;
            store.access_offset = half_offset(value, high);
            store.is_volatile_access = module_.type(addresses.type).is_volatile;
            chained(std::move(store), output);
        };
        access(addresses.low, pair.low, false, std::nullopt);
        access(addresses.high, pair.high, true, value.effect_output);
    }

    // ---- Values ----

    void keep(ValueId id) {
        current_.push_back(id);
        const auto& value = function_.values[id.value];
        if (value.effect_output) effect_ = *value.effect_output;
    }

    void rebuild(BlockId block) {
        // Earlier divisions from this original block dominate its continuation.
        divisions_.clear();
        block_ = block;
        effect_ = function_.blocks[block.value].effect;
        const auto original = function_.blocks[block.value].values;
        current_.clear();
        for (const auto id : original) {
            process(id);
            if (!function_.debug_bindings.empty()) {
                positions_.emplace(id.value, DebugPosition{
                    block_, current_.empty() ? std::nullopt : std::optional{current_.back()}});
            }
        }
        auto& terminator = function_.blocks[block_.value].terminator;
        if (terminator.value && wide(function_.values[terminator.value->value].type)) {
            location_ = terminator.location;
            inline_site_ = terminator.inline_site;
            const auto joined = join(*terminator.value);
            function_.blocks[block_.value].terminator.value = joined;
        }
        function_.blocks[block_.value].values = std::move(current_);
        current_.clear();
    }

    void split_debug_bindings() {
        if (function_.debug_bindings.empty()) return;
        const auto bytes = half_bits_ / 8U;
        const bool big = subtarget_.target().data_layout.byte_order == ByteOrder::Big;
        const auto bindings = std::exchange(function_.debug_bindings, {});
        std::unordered_map<std::uint32_t, std::pair<DebugVariableId, DebugVariableId>> variables;
        for (auto binding : bindings) {
            // Preserve the assignment boundary even if the original
            // instruction expanded into several operations or blocks.
            // At block entry there is no predecessor to remap. The old
            // first operation can now follow the low half of a constant
            // or disappear entirely. Stay ahead of both halves.
            if (binding.after.empty()) binding.before.clear();
            for (const auto id : binding.after) {
                const auto position = positions_.find(id.value);
                if (position == positions_.end()) continue;
                binding.block = position->second.block;
                binding.after.clear();
                if (position->second.after) binding.after.push_back(*position->second.after);
                binding.before.clear();
                break;
            }
            if (!wide(function_.debug_variables[binding.variable.value].type)) {
                function_.debug_bindings.push_back(std::move(binding));
                continue;
            }
            const auto [at, inserted] = variables.try_emplace(binding.variable.value);
            if (inserted) {
                at->second.first = add_debug_fragment(function_, binding.variable, half_, big ? bytes : 0, bytes);
                at->second.second = add_debug_fragment(function_, binding.variable, half_, big ? 0 : bytes, bytes);
            }
            const auto parts = binding.value ? halves_.find(binding.value->value) : halves_.end();
            binding.variable = at->second.first;
            binding.value = parts == halves_.end() ? std::nullopt : std::optional{parts->second.low};
            function_.debug_bindings.push_back(binding);
            binding.variable = at->second.second;
            binding.value = parts == halves_.end() ? std::nullopt : std::optional{parts->second.high};
            function_.debug_bindings.push_back(std::move(binding));
        }
    }

    void process(ValueId id) {
        auto value = function_.values[id.value];
        // The carry of an addition takes the top bit of the low half along.
        if (pairs() && value.kind == ValueKind::Binary && value.binary == BinaryOperation::ShiftLeft &&
            wide(value.type) && is_constant(halves(value.operands[1]).low, UInt128{1})) {
            value.binary = BinaryOperation::Add;
            value.operands[1] = value.operands[0];
            function_.values[id.value] = value;
        }
        location_ = value.location;
        inline_site_ = value.inline_site;
        if (value.kind == ValueKind::Parameter) {
            keep(id);
            if (wide(value.type)) split(id);
            return;
        }
        if (value.kind == ValueKind::PatchValue && wide(value.type)) {
            keep(id);
            split(id);
            return;
        }
        if (value.kind == ValueKind::Call) {
            // The ordinary operands repeat the value arguments after an
            // indirect call's target.
            auto arguments = value.call_arguments;
            std::vector<ValueId> operands;
            if (value.call_signature) operands.push_back(value.operands.front());
            std::size_t first = value.call_signature ? 1U : 0U;
            for (auto& argument : arguments) {
                if (argument.native_piece_count) {
                    const auto begin = value.operands.begin() + static_cast<std::ptrdiff_t>(first);
                    operands.insert(operands.end(), begin,
                                    begin + static_cast<std::ptrdiff_t>(argument.native_piece_count));
                    first += argument.native_piece_count;
                    continue;
                }
                if (argument.value && wide(function_.values[argument.value->value].type))
                    argument.value = join(*argument.value);
                if (argument.value) {
                    operands.push_back(*argument.value);
                    ++first;
                }
            }
            function_.values[id.value].call_arguments = std::move(arguments);
            function_.values[id.value].operands = std::move(operands);
            keep(id);
            // A must-tail call's result is only returned, as it is.
            if (wide(value.type) && value.must_tail) kept_.insert(id.value);
            else if (wide(value.type)) split(id);
            return;
        }
        const auto larger = [&](hir::TypeId type) {
            return integer_bits(type) > 2 * half_bits_;
        };
        const bool pair_arithmetic = pairs() &&
            ((value.kind == ValueKind::Binary &&
              (value.binary == BinaryOperation::Add || value.binary == BinaryOperation::Subtract ||
               is_comparison(value.binary))) ||
             (value.kind == ValueKind::Unary && value.unary == UnaryOperation::Negate)) &&
            wide(function_.values[value.operands[0].value].type);
        if (pair_arithmetic || value.kind == ValueKind::Atomic || native_numeric_boundary(value) || larger(value.type) ||
            std::any_of(value.operands.begin(), value.operands.end(),
                        [&](ValueId source) { return larger(function_.values[source.value].type); }) ||
            (!split_floating_ && value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
             (floating_bits(value.type) == 2 * half_bits_ ||
              floating_bits(function_.values[value.operands[0].value].type) == 2 * half_bits_))) {
            auto operands = value.operands;
            for (auto& source : operands)
                if (wide(function_.values[source.value].type)) source = join(source);
            function_.values[id.value].operands = std::move(operands);
            keep(id);
            if (wide(value.type)) split(id);
            return;
        }
        if (value.kind == ValueKind::Phi) {
            if (!wide(value.type)) {
                keep(id);
                return;
            }
            const auto phi = [&](bool high) {
                ManagedValue half;
                half.kind = ValueKind::Phi;
                half.type = half_;
                for (const auto& incoming : value.incoming) {
                    const auto pair = halves(incoming.value);
                    half.incoming.push_back(
                        {incoming.predecessor, high ? pair.high : pair.low});
                }
                return add(std::move(half));
            };
            const auto low = phi(false);
            const auto high = phi(true);
            halves_[id.value] = {low, high};
            return;
        }
        if (!wide(value.type) && !wide_operand(value)) {
            keep(id);
            return;
        }
        if (vector_literal(value)) {
            const auto bits = add(function_.values[value.operands.front().value]);
            function_.values[id.value].operands = {bits};
            keep(id);
            return;
        }
        expand(id, value);
    }

    void result(ValueId id, Pair pair) { halves_[id.value] = pair; }

    void result(ValueId id, ValueId replacement) { replacements_.add(id, replacement); }

    void expand(ValueId id, const ManagedValue& value) {
        switch (value.kind) {
        case ValueKind::Undefined: {
            auto half = value;
            half.type = half_;
            const auto low = add(half);
            const auto high = add(std::move(half));
            result(id, Pair{low, high});
            return;
        }
        case ValueKind::ConstantFloating:
        case ValueKind::ConstantInteger:
            result(id, constant_pair(UInt128{value.integer, value.integer_high}));
            return;
        case ValueKind::Unary: {
            const auto x = halves(value.operands[0]);
            if (value.unary == UnaryOperation::Negate) {
                result(id, negated(x));
            } else if (value.unary == UnaryOperation::BitNot) {
                result(id, Pair{unary(UnaryOperation::BitNot, half_, x.low),
                                unary(UnaryOperation::BitNot, half_, x.high)});
            } else {
                const auto combined = binary(BinaryOperation::BitOr, half_, x.low, x.high);
                result(id, compare(BinaryOperation::Equal, combined, zero()));
            }
            return;
        }
        case ValueKind::Binary:
            expand_binary(id, value);
            return;
        case ValueKind::Cast:
            expand_cast(id, value);
            return;
        case ValueKind::Select: {
            const auto condition = operand(value.operands[0]);
            const auto truth = halves(value.operands[1]);
            const auto falsity = halves(value.operands[2]);
            result(id, choose(condition, truth, falsity));
            return;
        }
        case ValueKind::Intrinsic:
            expand_intrinsic(id, value);
            return;
        case ValueKind::Load:
        case ValueKind::PointerLoad:
        case ValueKind::IndexedLoad:
        case ValueKind::GlobalLoad:
            result(id, load(value));
            return;
        case ValueKind::Store:
        case ValueKind::PointerStore:
        case ValueKind::GlobalStore:
            store(value, *stored(value));
            return;
        default:
            keep(id);
            return;
        }
    }

    void expand_binary(ValueId id, const ManagedValue& value) {
        const auto a = halves(value.operands[0]);
        const auto b = halves(value.operands[1]);
        switch (value.binary) {
        case BinaryOperation::Add: result(id, sum(a, b)); return;
        case BinaryOperation::Subtract: result(id, difference(a, b)); return;
        case BinaryOperation::Multiply: result(id, product(a, b)); return;
        case BinaryOperation::UnsignedMultiplyHigh:
        case BinaryOperation::SignedMultiplyHigh:
            result(id, high_product(a, b, value.binary == BinaryOperation::SignedMultiplyHigh));
            return;
        case BinaryOperation::BitAnd:
        case BinaryOperation::BitOr:
        case BinaryOperation::BitXor:
            result(id, bitwise(value.binary, a, b));
            return;
        case BinaryOperation::ShiftLeft:
        case BinaryOperation::ShiftRightLogical:
        case BinaryOperation::ShiftRightArithmetic:
            result(id, shift(value.binary, a, b, id));
            return;
        case BinaryOperation::RotateLeft:
        case BinaryOperation::RotateRight:
            result(id, rotate(value.binary == BinaryOperation::RotateLeft, a, b.low));
            return;
        case BinaryOperation::SignedDivide:
        case BinaryOperation::UnsignedDivide:
        case BinaryOperation::SignedRemainder:
        case BinaryOperation::UnsignedRemainder:
            result(id, divide(value, a, b));
            return;
        default:
            result(id, compared(value.binary, a, b));
            return;
        }
    }

    void expand_cast(ValueId id, const ManagedValue& value) {
        const auto source_id = value.operands[0];
        const auto source = function_.values[source_id.value].type;
        switch (value.cast) {
        case CastOperation::ZeroExtend:
        case CastOperation::SignExtend: {
            if (wide(source)) {
                result(id, halves(source_id));
                return;
            }
            const auto low = cast(integer_bits(source) == half_bits_
                                      ? CastOperation::Reinterpret : value.cast,
                                  half_, operand(source_id));
            const auto high = value.cast == CastOperation::ZeroExtend
                ? zero()
                : shifted(BinaryOperation::ShiftRightArithmetic, low, half_bits_ - 1);
            result(id, Pair{low, high});
            return;
        }
        case CastOperation::Truncate: {
            const auto x = halves(source_id);
            if (wide(value.type)) {
                result(id, x);
                return;
            }
            result(id, cast(integer_bits(value.type) == half_bits_
                                ? CastOperation::Reinterpret : CastOperation::Truncate,
                            value.type, x.low));
            return;
        }
        case CastOperation::Reinterpret:
            result(id, halves(source_id));
            return;
        case CastOperation::SignedIntegerToFloat:
        case CastOperation::UnsignedIntegerToFloat:
            result(id, cast(CastOperation::Reinterpret, value.type,
                            to_floating(halves(source_id),
                                        value.cast ==
                                            CastOperation::SignedIntegerToFloat,
                                        floating_bits(value.type))));
            return;
        default:
            result(id, from_floating(operand(source_id), floating_bits(source)));
            return;
        }
    }

    void expand_intrinsic(ValueId id, const ManagedValue& value) {
        if (value.intrinsic == IntrinsicOperation::Assume) {
            // The full-width range pass has consumed this unevaluated fact.
            // Neither half alone represents the named operand's ordering.
            auto& marker = function_.values[id.value];
            marker.operands.clear();
            marker.integer = marker.integer_high = 0;
            keep(id);
            return;
        }
        const auto x = halves(value.operands[0]);
        const auto intrinsic = [&](IntrinsicOperation operation, hir::TypeId type,
                                   ValueId half) {
            ManagedValue node;
            node.kind = ValueKind::Intrinsic;
            node.intrinsic = operation;
            node.type = type;
            node.operands = {half};
            return add(std::move(node));
        };
        switch (value.intrinsic) {
        case IntrinsicOperation::Expect:
            result(id, x);
            return;
        case IntrinsicOperation::Bswap:
            result(id, Pair{intrinsic(IntrinsicOperation::Bswap, half_, x.high),
                            intrinsic(IntrinsicOperation::Bswap, half_, x.low)});
            return;
        case IntrinsicOperation::Popcount: {
            const auto low = intrinsic(IntrinsicOperation::Popcount, u32_, x.low);
            const auto high = intrinsic(IntrinsicOperation::Popcount, u32_, x.high);
            result(id, cast(CastOperation::Truncate, value.type,
                            binary(BinaryOperation::Add, u32_, low, high)));
            return;
        }
        default: {
            // The count of the half on the counted side, plus the other
            // half's count when that half is zero.
            const bool leading = value.intrinsic == IntrinsicOperation::Clz;
            const auto first = leading ? x.high : x.low;
            const auto second = leading ? x.low : x.high;
            const auto empty = compare(BinaryOperation::Equal, first, zero());
            const auto mask = unary(UnaryOperation::Negate, u32_,
                                    cast(CastOperation::ZeroExtend, u32_, empty));
            const auto first_count = intrinsic(value.intrinsic, u32_, first);
            const auto second_count = binary(BinaryOperation::BitAnd, u32_,
                intrinsic(value.intrinsic, u32_, second), mask);
            result(id, cast(CastOperation::Truncate, value.type,
                            binary(BinaryOperation::Add, u32_, first_count, second_count)));
            return;
        }
        }
    }

    ManagedFunction& function_;
    hir::Module& module_;
    const Subtarget& subtarget_;
    Diagnostics& diagnostics_;
    const CompilerOptions& options_;
    unsigned half_bits_;
    bool split_floating_;
    hir::TypeId half_;
    hir::TypeId bool_;
    hir::TypeId u32_;
    hir::TypeId index_;
    struct DivisionResult {
        ValueId dividend;
        ValueId divisor;
        bool is_signed;
        Pair quotient;
        Pair rest;
    };
    std::vector<DivisionResult> divisions_;
    std::unordered_map<std::uint32_t, Pair> halves_;
    std::unordered_map<std::uint32_t, Pair> placeholders_;
    std::unordered_set<std::uint32_t> kept_;
    ValueReplacements replacements_;
    struct DebugPosition {
        BlockId block;
        std::optional<ValueId> after;
    };
    std::unordered_map<std::uint32_t, DebugPosition> positions_;
    std::unordered_map<std::uint32_t, ShiftWord> shift_words_;
    std::unordered_set<std::uint32_t> narrow_;
    std::vector<ValueId> current_;
    BlockId block_;
    EffectId effect_;
    SourceLocation location_;
    std::optional<InlineSiteId> inline_site_;
};

} // namespace

std::optional<HalfTest> half_test(BinaryOperation operation, UInt128 bound, unsigned half_bits) {
    using B = BinaryOperation;
    const auto bits = 2U * half_bits;
    const bool sign = operation == B::SignedLess || operation == B::SignedLessEqual ||
                      operation == B::SignedGreater || operation == B::SignedGreaterEqual;
    bool below = false;
    switch (operation) {
    case B::SignedLess: case B::UnsignedLess: case B::SignedLessEqual: case B::UnsignedLessEqual:
        below = true;
        break;
    case B::SignedGreater: case B::UnsignedGreater: case B::SignedGreaterEqual: case B::UnsignedGreaterEqual:
        break;
    case B::Equal: case B::NotEqual:
        return bound == UInt128{} ? std::optional{HalfTest{operation, {}, true}} : std::nullopt;
    default: return std::nullopt;
    }
    if (operation == B::SignedLessEqual || operation == B::UnsignedLessEqual ||
        operation == B::SignedGreater || operation == B::UnsignedGreater) {
        if (bound == mask_to(bit_not(UInt128{}), sign ? bits - 1U : bits)) return std::nullopt;
        bound = mask_to(add(bound, UInt128{1}), bits);
    }
    const auto high = shift_right(bound, half_bits);
    if (!sign && bound == UInt128{1}) return HalfTest{below ? B::Equal : B::NotEqual, {}, true};
    if (mask_to(bound, half_bits) != UInt128{} || (!sign && high == UInt128{})) return std::nullopt;
    if (!sign && high == UInt128{1}) return HalfTest{below ? B::Equal : B::NotEqual, {}};
    if (sign) return HalfTest{below ? B::SignedLess : B::SignedGreaterEqual, high};
    return HalfTest{below ? B::UnsignedLess : B::UnsignedGreaterEqual, high};
}

void expand_wide_vector_lanes(ManagedFunction& function, hir::Module& module,
                              ByteOrder byte_order) {
    WideVectorExpansion(function, module, byte_order).run();
}

bool use_word_reciprocal(const Subtarget& cpu, const CompilerOptions& options) {
    if (cpu.selected_integer_bits() != 32 ||
        !options.wide_digit_division || options.optimize_for != OptimizationGoal::Speed)
        return false;
    IntegerOperationCostQuery word{32, false};
    word.native_only = true;
    return !cpu.integer_operation_cost(CostedIntegerOperation::Divide, word) &&
        cpu.integer_operation_instructions(CostedIntegerOperation::MultiplyHigh, word) == 1 &&
        cpu.bit_operation_cost(CostedBitOperation::CountLeadingZeros, 32);
}

bool expand_wide_integers(ManagedFunction& function, hir::Module& hir_module,
                          const Subtarget& subtarget, Diagnostics& diagnostics,
                          const CompilerOptions& options, bool software_float, bool split_floating) {
    bool changed = false;
    if (subtarget.selected_integer_bits() > 64)
        changed = WideIntegerExpansion(function, hir_module, subtarget, diagnostics, 64, options)
                      .expand_native_casts();
    const auto selected = software_float ? std::min(64U, subtarget.selected_integer_bits()) : subtarget.selected_integer_bits();
    if (selected == 32)
        changed |= WideIntegerExpansion(function, hir_module, subtarget, diagnostics, 32, options)
                       .invariant_divisions();
    const auto expansion = subtarget.target().software_float_expansion;
    for (unsigned half = 64; half >= selected; half /= 2) {
        // Splitting a software quad must leave native doubles intact.
        const bool split = split_floating && (!expansion || software_float_width(expansion(subtarget, true), half * 2));
        changed |= WideIntegerExpansion(function, hir_module, subtarget, diagnostics, half, options, split).run();
    }
    return changed;
}

} // namespace cross::mir
