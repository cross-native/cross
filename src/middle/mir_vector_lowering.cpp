// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/abi_value.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_vector_lowering.hpp"
#include "middle/mir_vector_unit.hpp"
#include "middle/mir_permutation.hpp"

#include <algorithm>
#include <bit>
#include <numeric>

namespace cross::mir {
namespace {

using K = ValueKind;
using B = BinaryOperation;
using C = CastOperation;
using hir::TypeId;

bool fixed(const hir::Module& module, TypeId type) {
    const auto& t = module.type(type);
    return t.kind == hir::Type::Kind::Vector && !t.scalable;
}

bool checked_operation(const ManagedValue& v) {
    return v.kind == K::Binary || v.kind == K::Cast ||
           (v.kind == K::Unary && (v.unary == UnaryOperation::IsZero || v.unary == UnaryOperation::Negate));
}

bool is_shift(B op) { return op == B::ShiftLeft || op == B::ShiftRightArithmetic || op == B::ShiftRightLogical; }

// The constant by which every lane shifts. No integer conversion that still
// waits to be folded changes a count below 128.
std::optional<unsigned> uniform_count(const ManagedFunction& f, ValueId id) {
    if (f.values[id.value].kind != K::Splat) return std::nullopt;
    const auto* v = &f.values[f.values[id.value].operands.front().value];
    while (v->kind == K::Cast) v = &f.values[v->operands.front().value];
    return v->kind == K::ConstantInteger && !v->integer_high && v->integer < 128
        ? std::optional(static_cast<unsigned>(v->integer)) : std::nullopt;
}

bool split(const hir::Module& module, const Subtarget& target, TypeId type) {
    if (!fixed(module, type)) return false;
    const auto& t = module.type(type);
    return !target.target().select_vector(target, type_bits(module, *t.element), t.lanes,
                                          is_floating(module, *t.element));
}

// Parts always follow memory order. A scalar is a one-lane part. Different
// types in the same expression can have different partition boundaries.
struct Part {
    unsigned first, count;
    TypeId type;
    ValueId value;
};
using Parts = std::vector<Part>;

class VectorLowering final : public VectorEmitter {
public:
    VectorLowering(ManagedFunction& f, hir::Module& m, const Subtarget& target)
        : f_(f), m_(m), target_(target), index_(*m.builtin(BuiltinType::Uptr)),
          bool_(*m.builtin(BuiltinType::Bool)), parts_(f.values.size()) {}

    void run(const VectorChannels* channels, bool scalar, const CompilerOptions* options, bool packed = false) {
        channels_ = channels;
        auto unit = channels_ ? nullptr : vector_unit_for(*this, f_, m_, target_, *options, packed);
        if (packed && !unit) return;
        if (unit && unit->native_registers()) scalar = false;
        // Reserve typed forward references, including loop backedges, before
        // visiting any blocks. A native value is its own only part.
        for (unsigned i = 0; i < parts_.size(); ++i) {
            const auto type = f_.values[i].type;
            if (!fixed(m_, type)) continue;
            if (packed && scalar && (f_.values[i].kind == K::MachineInstruction ||
                           type_bits(m_, *m_.type(type).element) > 64)) continue;
            if (channels ? type_bits(m_, type) <= channels->bits : !scalar && !split(m_, target_, type)) {
                parts_[i].push_back({0, m_.type(type).lanes, type, {i}});
                continue;
            }
            const auto element = *m_.type(type).element;
            const auto bits = type_bits(m_, element);
            const auto lanes = m_.type(type).lanes;
            for (unsigned first = 0; first < lanes;) {
                unsigned count = 1;
                if (channels) {
                    count = channels->bits / bits;
                } else if (!scalar && !unit) for (const auto& width : target_.vector_widths()) {
                    const auto n = width.bits / bits;
                    if (n > count && n <= lanes - first &&
                        (width.supports(target_, is_floating(m_, element), bits) ||
                         (target_.target().legalize_vector_arithmetic &&
                          target_.target().select_vector(target_, bits, n, is_floating(m_, element))))) count = n;
                }
                const auto part = count == 1 ? element : m_.vector_of(element, count);
                ManagedValue placeholder;
                placeholder.type = part;
                placeholder.kind = K::Undefined;
                placeholder.id = {static_cast<std::uint32_t>(f_.values.size())};
                parts_[i].push_back({first, count, part, placeholder.id});
                f_.values.push_back(std::move(placeholder));
                first += count;
            }
        }
        VectorChannels transport{};
        if (!channels && target_.target().legalize_vector_arithmetic && !target_.vector_widths().empty()) {
            split_transfers(transport);
            channels_ = &transport;
        }
        // A unit keeps a vector's parts only while it knows of readers, which
        // it counts down.
        for (const auto at : definition_order(f_)) {
            auto& block = f_.blocks[at.value];
            auto original = std::exchange(block.values, {});
            current_ = &block.values;
            effect_ = block.effect;
            for (auto id : original) {
                if (packed && scalar && f_.values[id.value].kind == K::MachineInstruction) {
                    keep(id);
                    continue;
                }
                if (unit) {
                    location_ = f_.values[id.value].location;
                    site_ = f_.values[id.value].inline_site;
                    if (unit->lower(f_.values[id.value])) {
                        if (!f_.debug_bindings.empty() && !current_->empty())
                            positions_[id.value] = current_->back();
                        continue;
                    }
                }
                const auto& value = f_.values[id.value];
                if (!divided(id) && !needs_expansion(value) && !std::ranges::any_of(value.operands, [&](ValueId v) { return divided(v); })) {
                    keep(id);
                    continue;
                }
                location_ = value.location;
                site_ = value.inline_site;
                lower(value);
                if (!f_.debug_bindings.empty() && !current_->empty())
                    positions_[id.value] = current_->back();
            }
            if (unit) unit->flush();
            auto& end = block.terminator;
            if (end.value && divided(*end.value) && !f_.values[end.value->value].must_tail) {
                location_ = end.location;
                site_ = end.inline_site;
                if (channels_ && channels_->returns) {
                    ManagedValue result;
                    result.kind = K::RecordPieces;
                    result.type = type(*end.value);
                    for (const auto& p : parts_[end.value->value]) result.operands.push_back(p.value);
                    end.value = add(std::move(result));
                } else {
                    end.value = join(*end.value);
                }
            }
            end.effect = effect_;
        }
        for (auto& effect : f_.effects)
            for (auto& edge : effect.incoming)
                edge.effect = f_.blocks[edge.predecessor.value].terminator.effect;
        split_bindings();
        replacements_.apply(f_);
        compact_managed_values(f_);
        // A native instruction can consume a whole expression whose
        // intermediate lanes have already been split. Discard those
        // expansions even when optional optimization is off.
        if (unit && unit->native_registers() && !options->tree_dce)
            remove_dead_values(f_, m_, options->floating_environment);
    }

private:
    TypeId type(ValueId v) const { return f_.values[v.value].type; }
    bool divided(ValueId v) const {
        const auto& p = parts_[v.value];
        return !p.empty() && p.front().value != v;
    }
    const Part& containing(ValueId v, unsigned i) const {
        const auto& p = parts_[v.value];
        return *std::prev(std::ranges::upper_bound(p, i, {}, &Part::first));
    }
    // The part of a vector of other lanes that holds the bits of this one.
    const Part* same_bits(ValueId v, TypeId of, const Part& p) const {
        const auto bits = type_bits(m_, *m_.type(of).element), other = type_bits(m_, *m_.type(type(v)).element);
        const auto at = std::ranges::find_if(parts_[v.value], [&](const Part& q) {
            return q.first * other == p.first * bits && q.count * other == p.count * bits;
        });
        return at == parts_[v.value].end() ? nullptr : &*at;
    }
    ValueId add(ManagedValue v) {
        v.id = {static_cast<std::uint32_t>(f_.values.size())};
        v.location = location_;
        v.inline_site = site_;
        current_->push_back(v.id);
        f_.values.push_back(std::move(v));
        return current_->back();
    }
    ValueId make(K kind, TypeId result, std::initializer_list<ValueId> operands) {
        ManagedValue v;
        v.kind = kind;
        v.type = result;
        v.operands = operands;
        return add(std::move(v));
    }
    ValueId constant(TypeId t, std::uint64_t n) override {
        ManagedValue v;
        v.type = t;
        v.integer = n;
        return add(std::move(v));
    }
    ValueId binary(B op, TypeId result, ValueId a, ValueId b) override {
        ManagedValue v;
        v.kind = K::Binary;
        v.type = result;
        v.binary = op;
        v.operands = {a, b};
        return add(std::move(v));
    }
    ValueId cast(TypeId t, ValueId from, C op = C::Reinterpret) override {
        if (t == type(from)) return from;
        return add(make_cast(f_, m_, t, op, from));
    }
    ValueId lane(ValueId input, unsigned i) override {
        const auto& p = containing(input, i);
        if (p.count == 1) return p.value;
        const auto element = *m_.type(p.type).element;
        const auto index = constant(index_, i - p.first);
        return make(K::ExtractElement, element, {p.value, index});
    }
    template<class Emit>
    ValueId pack(const Part& p, Emit emit) {
        auto result = emit(p.first);
        if (p.count == 1) return cast(p.type, result);
        result = make(K::Splat, p.type, {result});
        for (unsigned i = 1; i < p.count; ++i) {
            const auto scalar = emit(p.first + i);
            const auto index = constant(index_, i);
            result = make(K::InsertElement, p.type, {result, index, scalar});
        }
        return result;
    }

    ValueId address(const ManagedValue& v) override {
        ManagedValue a;
        if (v.slot) {
            auto& slot = f_.slots[v.slot->value];
            slot.address_taken = true;
            a.kind = K::SlotAddress;
            a.slot = v.slot;
            a.type = m_.pointer_to(slot.type);
        } else if (v.object) {
            a.kind = K::GlobalAddress;
            a.object = v.object;
            a.type = m_.pointer_to(m_.object(*v.object).type);
        } else if (v.kind == K::IndexedLoad) {
            a.kind = K::IndexedAddress;
            a.type = type(v.operands[0]);
            a.operands = v.operands;
        } else return v.operands[0];
        return add(std::move(a));
    }

    void chain(ValueId id) {
        auto& v = f_.values[id.value];
        v.effect_input = effect_;
        if (!v.effect_output) {
            ManagedEffect next;
            next.id = {static_cast<std::uint32_t>(f_.effects.size())};
            next.kind = EffectKind::Operation;
            next.location = location_;
            v.effect_output = next.id;
            f_.effects.push_back(std::move(next));
        }
        auto& effect = f_.effects[v.effect_output->value];
        effect.input = effect_;
        effect.operation = id;
        effect_ = effect.id;
    }
    ValueId emit(const InstructionEntry& form, TypeId result,
                 std::initializer_list<ValueId> operands, std::optional<EffectId> effect) override {
        const auto id = make(K::MachineInstruction, result, operands);
        f_.values[id.value].instruction_form = instruction_form_id(target_.target(), form);
        f_.values[id.value].effect_output = effect;
        chain(id);
        return id;
    }
    ValueId instruction(ManagedValue v) override {
        const bool effect = v.effect_output || (v.kind == K::MachineInstruction &&
            !pure_instruction_form(instruction_form(target_.target(), v.instruction_form)));
        const auto id = add(std::move(v));
        if (effect) chain(id);
        return id;
    }
    void bind(ValueId value, unsigned i, ValueId scalar) override {
        if (parts_[value.value].empty()) {
            replacements_.add(value, cast(type(value), scalar));
        } else {
            const auto& part = parts_[value.value][i];
            replacements_.add(part.value, cast(part.type, scalar));
        }
    }
    void keep(ValueId id) {
        current_->push_back(id);
        if (f_.values[id.value].effect_output) chain(id);
    }

    ValueId piece(const ManagedValue& v, ValueId base, TypeId part, unsigned number, unsigned alignment,
                  std::optional<ValueId> store, bool last) override {
        const auto space = m_.type(type(base)).address_space;
        const auto pointee = *m_.type(type(base)).pointee;
        const auto offset = number * (type_bits(m_, part) / 8);
        const auto t = m_.add_qualifiers(part, false, v.is_volatile_access, m_.type(pointee).may_alias);
        const auto ptr = m_.pointer_to(t, space);
        auto at = cast(ptr, base);
        if (offset) {
            const auto index = constant(index_, number);
            at = make(K::IndexedAddress, ptr, {at, index});
        }
        ManagedValue access;
        access.kind = store ? K::PointerStore : K::PointerLoad;
        access.type = store ? v.type : t;
        access.operands = {at};
        if (store) access.operands.push_back(*store);
        access.memory_alignment = alignment;
        access.is_volatile_access = v.is_volatile_access;
        access.access_record = v.access_record;
        access.access_begin = v.access_begin;
        access.access_end = v.access_end;
        if (v.access_offset) access.access_offset = *v.access_offset + offset;
        access.type_classes = v.type_classes;
        if (last) access.effect_output = v.effect_output;
        const auto id = add(std::move(access));
        chain(id);
        return id;
    }

    void transfer(const ManagedValue& v, ValueId vector, bool store) {
        const auto base = address(v);
        const auto pointee = *m_.type(type(base)).pointee;
        const auto alignment = v.memory_alignment ? v.memory_alignment :
            static_cast<unsigned>(hir::natural_alignment(m_, pointee, target_.target()).value_or(1));
        const auto stride = type_bits(m_, *m_.type(type(vector)).element) / 8;
        for (const auto& p : parts_[vector.value]) {
            const auto offset = p.first * stride;
            const auto id = piece(v, base, p.type, p.first / p.count, std::gcd(alignment, offset),
                                  store ? std::optional(p.value) : std::nullopt, &p == &parts_[vector.value].back());
            if (!store) replacements_.add(p.value, cast(p.type, id));
        }
    }

    // Reinterpret equal-size objects by significance within each lane.
    // The lane order itself never reverses, including on big-endian targets.
    TypeId word(unsigned bits) const {
        return *m_.builtin(bits == 8 ? BuiltinType::U8 : bits == 16 ? BuiltinType::U16 :
                           bits == 32 ? BuiltinType::U32 : bits == 64 ? BuiltinType::U64 : BuiltinType::U128);
    }
    ValueId reinterpret_lane(ValueId source, TypeId to, unsigned i) override {
        const auto in = type_bits(m_, *m_.type(type(source)).element);
        const auto out = type_bits(m_, to);
        const bool big = target_.target().data_layout.byte_order == ByteOrder::Big;
        if (in == out) return cast(to, lane(source, i));
        if (in > out) {
            const auto n = in / out;
            auto bits = cast(word(in), lane(source, i / n));
            const auto shift = out * (big ? n - 1 - i % n : i % n);
            if (shift) bits = binary(B::ShiftRightLogical, word(in), bits, constant(word(in), shift));
            return cast(to, cast(word(out), bits, C::Truncate));
        }
        const auto n = out / in;
        ValueId bits{};
        for (unsigned j = 0; j < n; ++j) {
            auto x = cast(word(in), lane(source, i * n + j));
            x = cast(word(out), x, C::ZeroExtend);
            const auto shift = in * (big ? n - 1 - j : j);
            if (shift) x = binary(B::ShiftLeft, word(out), x, constant(word(out), shift));
            bits = j ? binary(B::BitOr, word(out), bits, x) : x;
        }
        return cast(to, bits);
    }

    ValueId match(ValueId index, unsigned i) {
        return binary(B::Equal, bool_, index, constant(type(index), i));
    }
    ValueId extract(const ManagedValue& v) {
        const auto source = v.operands[0], index = v.operands[1];
        const auto count = m_.type(type(source)).lanes;
        const auto& at = f_.values[index.value];
        if (at.kind == K::ConstantInteger && at.integer < count)
            return lane(source, static_cast<unsigned>(at.integer));
        auto result = lane(source, 0);
        for (unsigned i = 1; i < count; ++i) {
            const auto test = match(index, i);
            const auto x = lane(source, i);
            result = make(K::Select, v.type, {test, x, result});
        }
        return result;
    }
    ValueId insert(const ManagedValue& v, const Part& p) {
        const auto source = v.operands[0], index = v.operands[1], x = v.operands[2];
        const auto& at = f_.values[index.value];
        if (at.kind == K::ConstantInteger) {
            const auto original = containing(source, p.first).value;
            if (at.integer < p.first || at.integer - p.first >= p.count) return original;
            if (p.count == 1) return cast(p.type, x);
            const auto local = constant(index_, at.integer - p.first);
            return make(K::InsertElement, p.type, {original, local, x});
        }
        if (target_.target().legalize_vector_arithmetic && p.count > 1 && std::has_single_bit(p.count)) {
            // Only one part changes. Keep the update in vector form
            // until constant propagation can see the unrolled index.
            const auto original = containing(source, p.first).value;
            const auto t = type(index);
            const auto local = binary(B::BitAnd, t, index, constant(t, p.count - 1));
            const auto high = binary(B::ShiftRightLogical, t, index, constant(t, static_cast<unsigned>(std::countr_zero(p.count))));
            const auto active = match(high, p.first / p.count);
            const auto updated = make(K::InsertElement, p.type, {original, local, x});
            return make(K::Select, p.type, {active, updated, original});
        }
        const auto t = *m_.type(v.type).element;
        return pack(p, [&](unsigned i) {
            const auto test = match(index, i);
            const auto old = lane(source, i);
            return make(K::Select, t, {test, cast(t, x), old});
        });
    }

    ValueId scalar(const ManagedValue& v, unsigned i) {
        const auto element = *m_.type(v.type).element;
        if (v.kind == K::Cast && v.cast == C::Reinterpret)
            return reinterpret_lane(v.operands[0], element, i);
        if (is_permutation(v)) {
            const auto n = m_.type(v.type).lanes;
            const auto from = permutation_mask(v)[i];
            return lane(v.operands[from / n], from % n);
        }
        ManagedValue op;
        op.kind = v.kind;
        op.binary = v.binary;
        op.unary = v.unary;
        op.cast = v.cast;
        op.intrinsic = v.intrinsic;
        const bool comparison = (v.kind == K::Binary && is_comparison(v.binary)) ||
                                (v.kind == K::Unary && v.unary == UnaryOperation::IsZero);
        op.type = comparison ? bool_ : element;
        for (auto id : v.operands) {
            auto x = fixed(m_, type(id)) ? lane(id, i) : id;
            if (v.kind == K::Select && !op.operands.empty()) x = cast(element, x);
            op.operands.push_back(x);
        }
        // Combining through a truncation can leave a narrow multiply.
        // Scalarize in the promoted width. The low bits do not depend
        // on the signedness of either extension.
        if (op.kind == K::Binary && op.binary == B::Multiply &&
            !is_floating(m_, element) && type_bits(m_, element) < 32) {
            op.type = word(32);
            for (auto& operand : op.operands) operand = cast(op.type, operand, C::ZeroExtend);
            return cast(element, add(std::move(op)), C::Truncate);
        }
        const auto result = add(std::move(op));
        if (!comparison) return result;
        const auto bit = cast(element, result, C::ZeroExtend);
        return binary(B::Subtract, element, constant(element, 0), bit);
    }

    // Operations on already-native shapes can still need scalar lanes.
    // Leave native transfers, phis and ABI endpoints completely intact.
    bool needs_expansion(const ManagedValue& v) const {
        if (!target_.target().legalize_vector_arithmetic || !fixed(m_, v.type)) return false;
        if (!checked_operation(v)) return false;
        return !packed(v, parts_[v.id.value].front());
    }

    bool packed(const ManagedValue& v, const Part& p) const {
        if (p.count == 1 || is_permutation(v)) return false;
        if (target_.target().legalize_vector_arithmetic && v.kind == K::Unary &&
            v.unary == UnaryOperation::Negate && is_floating(m_, *m_.type(v.type).element) &&
            type_bits(m_, *m_.type(v.type).element) == 64) return false;
        for (auto id : v.operands) {
            if (!fixed(m_, type(id))) continue;
            if (m_.type(type(id)).lanes != m_.type(v.type).lanes) return false;
            const auto& input = containing(id, p.first);
            if (input.first != p.first || input.count != p.count) return false;
        }
        if (channels_ && !target_.target().legalize_vector_arithmetic) return true;
        if (v.kind == K::Cast && target_.target().legalize_vector_arithmetic &&
            v.cast != C::Reinterpret) {
            const auto bits = type_bits(m_, *m_.type(v.type).element);
            const auto from = type_bits(m_, *m_.type(type(v.operands[0])).element);
            using Op = CostedVectorOperation;
            if (bits == from) {
                Op conversion;
                switch (v.cast) {
                case C::SignedIntegerToFloat: conversion = Op::SignedLanesToFloat; break;
                case C::UnsignedIntegerToFloat: conversion = Op::UnsignedLanesToFloat; break;
                case C::FloatToSignedInteger: conversion = Op::SaturatingFloatToSigned; break;
                case C::FloatToUnsignedInteger: conversion = Op::SaturatingFloatToUnsigned; break;
                default: return false;
                }
                const auto code = target_.vector_operation({conversion, bits, bits * p.count, true});
                return code && !code->empty();
            }
            if ((v.cast != C::SignExtend && v.cast != C::ZeroExtend) || bits != 2 * from) return false;
            const auto op = v.cast == C::SignExtend ? Op::SignExtendHalfWidth : Op::ZeroExtendHalfWidth;
            const auto code = target_.vector_operation({op, bits, bits * p.count, false});
            return code && !code->empty();
        }
        // A logical negation compares every lane to zero. Some ISAs
        // support arithmetic in lanes too wide for their comparisons.
        const bool zero = target_.target().legalize_vector_arithmetic && v.kind == K::Unary &&
                          v.unary == UnaryOperation::IsZero;
        if (v.kind != K::Binary && !zero) return true;
        using Op = CostedVectorOperation;
        const auto element = *m_.type(type(v.operands[0])).element;
        const auto bits = type_bits(m_, element);
        VectorOperationCostQuery q{Op::Compare, bits, bits * p.count, is_floating(m_, element)};
        const auto op = zero ? B::Equal : v.binary;
        switch (op) {
        case B::Add: q.operation = Op::Add; break;
        case B::Subtract: q.operation = Op::Subtract; break;
        case B::Multiply: q.operation = Op::Multiply; break;
        case B::SignedDivide: case B::UnsignedDivide: q.operation = Op::Divide; break;
        case B::BitAnd: q.operation = Op::BitAnd; break;
        case B::BitOr: q.operation = Op::BitOr; break;
        case B::BitXor: q.operation = Op::BitXor; break;
        case B::ShiftLeft: q.operation = Op::ShiftLeft; break;
        case B::ShiftRightLogical: q.operation = Op::ShiftRightLogical; break;
        case B::ShiftRightArithmetic: q.operation = Op::ShiftRightArithmetic; break;
        default:
            if (!is_comparison(op)) return false;
            q.unsigned_order = op >= B::UnsignedLess;
            break;
        }
        q.uniform_shift = is_shift(op) && uniform_count(f_, v.operands[1]).has_value();
        const auto instructions = target_.vector_operation(q);
        return instructions && !instructions->empty();
    }

    ValueId compute(const ManagedValue& v, const Part& p) {
        switch (v.kind) {
        case K::Undefined: return make(K::Undefined, p.type, {});
        case K::Splat:
            if (p.count == 1) return cast(p.type, v.operands[0]);
            if (const auto& first = parts_[v.id.value].front(); first.first != p.first && first.type == p.type)
                return first.value;
            return make(K::Splat, p.type, {v.operands[0]});
        case K::InsertElement: return insert(v, p);
        case K::Phi: {
            ManagedValue phi;
            phi.kind = K::Phi;
            phi.type = p.type;
            for (const auto& edge : v.incoming)
                phi.incoming.push_back({edge.predecessor, containing(edge.value, p.first).value});
            return add(std::move(phi));
        }
        default: break;
        }
        if (v.kind == K::Cast && v.cast == C::Reinterpret && fixed(m_, type(v.operands[0])))
            if (const auto* same = same_bits(v.operands[0], v.type, p)) return cast(p.type, same->value);
        if (!packed(v, p)) return pack(p, [&](unsigned i) { return scalar(v, i); });
        auto op = v;
        op.type = p.type;
        for (auto& id : op.operands)
            if (fixed(m_, type(id))) id = containing(id, p.first).value;
        return add(std::move(op));
    }

    // Keep the declared type on both sides of an ABI boundary. The selector
    // only transports a whole object to or from a private cell. Its users
    // and producers in the function still see the ordinary SSA parts.
    SlotId home(TypeId t) {
        ManagedSlot slot;
        slot.id = {static_cast<std::uint32_t>(f_.slots.size())};
        slot.type = t;
        slot.location = location_;
        slot.address_taken = true;
        f_.slots.push_back(std::move(slot));
        return f_.slots.back().id;
    }
    // A split value can cross a memory boundary one native part at a
    // time. Check the actual ABI: a part can span adjacent stack words
    // or a complete group of incoming core words.
    void split_transfers(VectorChannels& transport) {
        const auto& entity = m_.function(f_.source);
        if (entity.naked || hir::manual_interface(entity) || entity.variadic ||
            target_.target().data_layout.byte_order != ByteOrder::Little) return;
        const auto& target = target_.target();
        const auto* abi = find_abi(target, entity.abi);
        if (!abi) return;
        const auto wide = [&](TypeId type) {
            return fixed(m_, type) && type_bits(m_, type) > 128 && type_bits(m_, type) % 128 == 0 &&
                   type_bits(m_, *m_.type(type).element) <= 64;
        };
        if (!wide(f_.result_type) && std::ranges::none_of(entity.parameters, [&](const auto& p) { return wide(p.type); }))
            return;
        std::vector<AbiValue> arguments, results;
        for (const auto& p : entity.parameters) {
            if (p.mode != ParameterMode::In) return;
            arguments.push_back(hir::abi_value_for(m_, p.type, target, *abi));
        }
        if (f_.result_type != *m_.builtin(BuiltinType::Void))
            results.push_back(hir::abi_value_for(m_, f_.result_type, target, *abi));
        const auto layout = classify_signature(*abi, arguments, results, target_.abi_features());
        if (!layout) return;
        transport.bits = 128;
        const auto native = [&](ValueId id) {
            return wide(type(id)) && std::ranges::all_of(parts_[id.value], [&](const Part& p) {
                return fixed(m_, p.type) && type_bits(m_, p.type) == transport.bits;
            });
        };
        const auto& out = layout.layout.results;
        if (wide(f_.result_type) && out.size() == 1 && out.front().indirect &&
            out.front().pieces.size() == 1 && out.front().pieces[0].indirect_value_bits == type_bits(m_, f_.result_type))
            transport.returns = std::ranges::all_of(f_.blocks, [&](const auto& block) {
                const auto& end = block.terminator;
                return end.kind != TerminatorKind::Return || !end.value || native(*end.value);
            });
        for (auto id : f_.parameters) {
            if (!native(id)) continue;
            const auto& v = f_.values[id.value];
            const auto& arg = layout.layout.call.arguments[v.parameter_index];
            if (v.slot || arg.indirect || !arg.shadows.empty()) continue;
            unsigned offset = 0;
            for (const auto& piece : arg.pieces) {
                if (piece.value_bit_offset != offset || piece.value_bits != 32 ||
                    piece.indirect_value_bits) break;
                offset += 32;
            }
            if (offset == type_bits(m_, v.type)) transport.parameters.insert(id.value);
        }
    }

    void receive(ValueId id) {
        if (channels_ && (channels_->parameters.contains(id.value) || channels_->calls.contains(id.value))) {
            auto& root = f_.values[id.value];
            const bool parameter = root.kind == K::Parameter;
            const auto index = root.parameter_index;
            if (parameter) root.parameter_unused = root.parameter_fields = true;
            else root.integer = parts_[id.value].size();
            unsigned number = 0;
            for (const auto& p : parts_[id.value]) {
                ManagedValue part;
                part.type = p.type;
                if (parameter) {
                    part.kind = K::Parameter;
                    part.parameter_index = index;
                    part.parameter_byte_offset = number * (channels_->bits / 8);
                } else {
                    part.kind = K::RecordResultPiece;
                    part.operands = {id};
                    part.integer = number;
                }
                replacements_.add(p.value, add(std::move(part)));
                ++number;
            }
            return;
        }
        ManagedValue store;
        store.kind = K::Store;
        store.type = *m_.builtin(BuiltinType::Void);
        store.slot = home(type(id));
        store.operands = {id};
        ManagedValue load;
        load.kind = K::Load;
        load.slot = store.slot;
        load.type = type(id);
        chain(add(std::move(store)));
        transfer(load, id, false);
    }
    ValueId join(ValueId id) {
        ManagedValue store;
        store.kind = K::Store;
        store.type = *m_.builtin(BuiltinType::Void);
        store.slot = home(type(id));
        transfer(store, id, true);
        ManagedValue load;
        load.kind = K::Load;
        load.slot = store.slot;
        load.type = type(id);
        const auto result = add(std::move(load));
        chain(result);
        return result;
    }
    void lower(ManagedValue v) {
        switch (v.kind) {
        case K::Call: {
            unsigned operand = v.call_signature ? 1 : 0;
            unsigned argument = 0;
            for (auto& arg : v.call_arguments) {
                const auto index = argument++;
                if (arg.native_piece_count) {
                    operand += arg.native_piece_count;
                    continue;
                }
                if (!arg.value) continue;
                if (divided(*arg.value) && channels_ &&
                    channels_->stack_arguments.contains({v.id.value, index})) {
                    const auto& parts = parts_[arg.value->value];
                    arg.value = parts.front().value;
                    arg.native_piece_count = static_cast<unsigned>(parts.size());
                    v.operands.insert(v.operands.begin() + operand, parts.size() - 1, ValueId{});
                    for (const auto& part : parts) v.operands[operand++] = part.value;
                    continue;
                }
                if (divided(*arg.value)) {
                    arg.value = join(*arg.value);
                    v.operands[operand] = *arg.value;
                }
                ++operand;
            }
            const auto id = v.id;
            const bool unpack = divided(id) && !v.must_tail && !v.slot && !v.register_record_result();
            f_.values[id.value] = std::move(v);
            keep(id);
            if (unpack) receive(id);
            return;
        }
        case K::Parameter:
            keep(v.id);
            // An output-only manual endpoint has an ABI position but
            // no incoming value. Never read its uninitialized carrier.
            if (!v.slot && !v.parameter_unused &&
                m_.function(f_.source).parameters[v.parameter_index].mode != ParameterMode::Out)
                receive(v.id);
            return;
        case K::GlobalLoad: case K::Load: case K::PointerLoad: case K::IndexedLoad:
            return transfer(v, v.id, false);
        case K::GlobalStore: case K::Store: case K::PointerStore:
            return transfer(v, v.operands.back(), true);
        case K::ExtractElement:
            replacements_.add(v.id, extract(v));
            return;
        default:
            for (const auto& p : parts_[v.id.value]) replacements_.add(p.value, compute(v, p));
        }
    }

    void split_bindings() {
        std::unordered_map<std::uint32_t, std::vector<DebugVariableId>> fragments;
        for (const auto& binding : f_.debug_bindings) {
            if (!binding.value || !divided(*binding.value)) continue;
            auto& ids = fragments[binding.variable.value];
            if (!ids.empty()) continue;
            unsigned offset = 0;
            for (const auto& p : parts_[binding.value->value]) {
                const auto bytes = type_bits(m_, p.type) / 8;
                ids.push_back(add_debug_fragment(f_, binding.variable, p.type, offset, bytes));
                offset += bytes;
            }
        }
        for (auto& binding : std::exchange(f_.debug_bindings, {})) {
            for (auto& id : binding.after)
                if (const auto at = positions_.find(id.value); at != positions_.end()) id = at->second;
            const auto at = fragments.find(binding.variable.value);
            if (at == fragments.end()) {
                f_.debug_bindings.push_back(std::move(binding));
                continue;
            }
            const auto source = binding.value;
            unsigned i = 0;
            for (const auto fragment : at->second) {
                binding.variable = fragment;
                if (source) binding.value = parts_[source->value][i++].value;
                f_.debug_bindings.push_back(binding);
            }
        }
    }

    const VectorChannels* channels_{};
    ManagedFunction& f_;
    hir::Module& m_;
    const Subtarget& target_;
    TypeId index_, bool_;
    std::vector<Parts> parts_;
    std::vector<ValueId>* current_{};
    EffectId effect_;
    SourceLocation location_;
    std::optional<InlineSiteId> site_;
    ValueReplacements replacements_;
    std::unordered_map<std::uint32_t, ValueId> positions_;
};

// The regular scalar promotion pass does not bind vector assignments.
// Record them before forwarding removes the stores, including on targets
// whose selector keeps the value in multiple registers.
void bind_vector_stores(ManagedFunction& f, const hir::Module& m, const Subtarget& target) {
    std::unordered_map<std::uint32_t, DebugVariableId> cells;
    for (std::uint32_t i = 0; i < f.debug_variables.size(); ++i) {
        const auto& variable = f.debug_variables[i];
        if (!variable.slot || !fixed(m, variable.type) || split(m, target, variable.type)) continue;
        const auto& slot = f.slots[variable.slot->value];
        if (!slot.address_taken && !slot.is_volatile && !slot.physical_location)
            cells.emplace(slot.id.value, DebugVariableId{i});
    }
    if (cells.empty()) return;
    for (const auto& block : f.blocks) {
        for (const auto id : block.values) {
            const auto& v = f.values[id.value];
            if (!v.slot || (v.kind != K::Store && v.kind != K::LifetimeStart)) continue;
            const auto it = cells.find(v.slot->value);
            if (it == cells.end()) continue;
            DebugBinding binding{it->second, {}, block.id, {id}, {}};
            if (v.kind == K::Store) binding.value = v.operands.front();
            f.debug_bindings.push_back(std::move(binding));
        }
    }
    refresh_debug_bindings(f);
}

// Completely overwriting a vector with one scalar needs no read of the
// old value, even when that read used to start an unrolled loop.
bool filled_vector(ManagedFunction& f, const hir::Module& m, ManagedValue& root) {
    const auto lanes = m.type(root.type).lanes;
    if (lanes > 256) return false;
    const auto scalar = root.operands[2];
    std::array<bool, 256> written{};
    auto id = root.id;
    for (unsigned i = 0; i < lanes; ++i) {
        const auto& insert = f.values[id.value];
        if (insert.kind != K::InsertElement || insert.operands[2] != scalar) return false;
        const auto& index = f.values[insert.operands[1].value];
        if (index.kind != K::ConstantInteger || index.integer_high ||
            index.integer >= lanes || written[index.integer]) return false;
        written[index.integer] = true;
        id = insert.operands[0];
    }
    root.kind = K::Splat;
    root.operands = {scalar};
    return true;
}

// An AND and an OR differing by the complement of one operand
// disagree precisely where that operand was clear.
bool complementary_masks(ManagedFunction& f, ManagedValue& root) {
    const auto view = [&](ValueId id) {
        const auto& v = f.values[id.value];
        return v.kind == K::Cast && v.cast == C::Reinterpret ? v.operands.front() : id;
    };
    for (unsigned i = 0; i < 2; ++i) {
        const auto& both = f.values[root.operands[i].value];
        const auto& either = f.values[root.operands[1 - i].value];
        if (both.kind != K::Binary || both.binary != B::BitAnd ||
            either.kind != K::Binary || either.binary != B::BitOr) continue;
        for (unsigned j = 0; j < 2; ++j) {
            const auto& inv = f.values[either.operands[j].value];
            if (inv.kind != K::Unary || inv.unary != UnaryOperation::BitNot) continue;
            for (unsigned k = 0; k < 2; ++k) {
                if (view(both.operands[k]) != view(inv.operands[0]) ||
                    view(both.operands[1 - k]) != view(either.operands[1 - j])) continue;
                root.kind = K::Unary;
                root.unary = UnaryOperation::BitNot;
                root.operands = inv.operands;
                return true;
            }
        }
    }
    return false;
}

// A packed unit without registers of its own puts a vector from another block
// together again. Two doublewords are ready for that, narrower lanes are not,
// so a phi carries the former and its readers see them as the vector.
void carry_doublewords(ManagedFunction& f, hir::Module& m, const Subtarget& target) {
    const auto pair = m.vector_of(*m.builtin(BuiltinType::U64), 2);
    std::vector<BlockId> home(f.values.size());
    for (const auto& block : f.blocks)
        for (const auto id : block.values) home[id.value] = block.id;
    const auto append = [&](ManagedValue v, const ManagedValue& like) {
        v.id = {static_cast<std::uint32_t>(f.values.size())};
        v.location = like.location;
        v.inline_site = like.inline_site;
        f.values.push_back(std::move(v));
        return f.values.back().id;
    };
    for (auto& block : f.blocks) {
        std::vector<ValueId> views;
        // An edge from this block adds to its values.
        for (std::size_t i = 0; i < block.values.size(); ++i) {
            const auto id = block.values[i];
            const auto phi = f.values[id.value];
            if (phi.kind != K::Phi) break;
            if (!split(m, target, phi.type) || type_bits(m, phi.type) != 128) continue;
            const auto lane = *m.type(phi.type).element;
            if (is_floating(m, lane) || type_bits(m, lane) >= 64) continue;
            ManagedValue carried;
            carried.kind = K::Phi;
            carried.type = pair;
            for (const auto& edge : phi.incoming) {
                // Where the value is made, it still is in one register.
                const auto source = append(make_cast(f, m, pair, C::Reinterpret, edge.value), phi);
                f.blocks[home[edge.value.value].value].values.push_back(source);
                carried.incoming.push_back({edge.predecessor, source});
            }
            views.push_back(id);
            const auto words = append(std::move(carried), phi);
            block.values[i] = words;
            auto& view = f.values[id.value];
            view.kind = K::Cast;
            view.cast = C::Reinterpret;
            view.operands = {words};
            view.incoming.clear();
        }
        const auto first = std::ranges::find_if(block.values, [&](ValueId id) { return f.values[id.value].kind != K::Phi; });
        block.values.insert(first, views.begin(), views.end());
    }
}

bool use_scalar_lanes(const ManagedFunction& function, const hir::Module& module,
                      const Subtarget& subtarget, const CompilerOptions& options) {
    if (subtarget.target().legalize_vector_arithmetic) {
        // When all FP operands already live in memory and only scalar
        // arithmetic is permitted, keep the original scalar transfers.
        return !subtarget.vector_float_allowed() &&
            (!fixed(module, function.result_type) || !options.tree_copy_prop ||
             (options.optimize_for != OptimizationGoal::Speed && function.blocks.size() > 1)) &&
            std::ranges::all_of(function.values, [&](const auto& v) {
                return !fixed(module, v.type) ||
                    (is_floating(module, *module.type(v.type).element) && v.kind != K::Parameter &&
                     v.kind != K::Call && v.kind != K::MachineInstruction);
            });
    }
    // Without a vector interface or arithmetic, reading scalar lanes
    // directly avoids a packed load followed by a series of extracts.
    return subtarget.target().narrow_before_vector_split &&
        !fixed(module, function.result_type) &&
        // Constant lane trees can still become packed reductions.
        std::ranges::any_of(function.values, [&](const auto& v) {
            return v.kind == K::ExtractElement &&
                   function.values[v.operands[1].value].kind != K::ConstantInteger;
        }) &&
        std::ranges::all_of(function.values, [&](const auto& v) {
            if (!fixed(module, v.type)) return true;
            const auto& shape = module.type(v.type);
            return (type_bits(module, v.type) <= 64 ||
                    (type_bits(module, *shape.element) >= 32 && shape.lanes <= 8)) &&
                   !v.is_volatile_access &&
                   (v.kind == K::Load || v.kind == K::PointerLoad || v.kind == K::GlobalLoad ||
                    v.kind == K::IndexedLoad || (v.kind == K::Cast && v.cast == C::Reinterpret));
        });
}

} // namespace

bool combine_vector_fills(ManagedFunction& function, const hir::Module& module) {
    bool changed = false;
    ValueReplacements lanes;
    for (auto& v : function.values)
        if (v.kind == K::InsertElement && fixed(module, v.type)) {
            changed |= filled_vector(function, module, v);
        } else if (v.kind == K::Binary && v.binary == B::BitXor && fixed(module, v.type)) {
            changed |= complementary_masks(function, v);
        } else if (v.kind == K::ExtractElement) {
            // Every lane of a splat is its scalar.
            const auto* from = &function.values[v.operands[0].value];
            while (from->kind == K::Cast && from->cast == C::Reinterpret) {
                const auto& input = function.values[from->operands[0].value];
                if (!fixed(module, input.type) ||
                    module.type(input.type).lanes != module.type(from->type).lanes) break;
                from = &input;
            }
            if (from->kind != K::Splat) continue;
            const auto scalar = from->operands[0];
            if (function.values[scalar.value].type == v.type) {
                lanes.add(v.id, scalar);
            } else {
                v.kind = K::Cast;
                v.cast = C::Reinterpret;
                v.operands = {scalar};
                changed = true;
            }
        }
    if (lanes.empty()) return changed;
    lanes.apply(function);
    return true;
}

bool shift_bytes_in_words(ManagedFunction& f, hir::Module& m, const Subtarget& target) {
    const auto unavailable = [&](const ManagedValue& v) -> std::optional<unsigned> {
        if (v.kind != K::Binary || !fixed(m, v.type) || is_floating(m, *m.type(v.type).element) ||
            type_bits(m, *m.type(v.type).element) != 8 ||
            !is_shift(v.binary)) return std::nullopt;
        const auto count = uniform_count(f, v.operands[1]);
        if (!count || !*count || *count > 7) return std::nullopt;
        const auto size = type_bits(m, v.type);
        unsigned width = 0;
        for (const auto& entry : target.vector_widths()) if (entry.bits <= size) width = std::max(width, entry.bits);
        const auto shifts = [&](CostedVectorOperation op, unsigned bits) {
            const auto code = target.vector_operation({op, bits, width, false, true});
            return code && code->size() == 1;
        };
        const auto logical = v.binary == B::ShiftLeft ? CostedVectorOperation::ShiftLeft : CostedVectorOperation::ShiftRightLogical;
        const auto own = v.binary == B::ShiftRightArithmetic ? CostedVectorOperation::ShiftRightArithmetic : logical;
        return width && !shifts(own, 8) && shifts(logical, 16) ? count : std::nullopt;
    };
    if (std::ranges::none_of(f.values, [&](const auto& v) { return unavailable(v).has_value(); })) return false;
    for (auto& block : f.blocks) {
        std::vector<ValueId> values;
        values.reserve(block.values.size());
        for (const auto id : block.values) {
            const auto count = unavailable(f.values[id.value]);
            if (!count) {
                values.push_back(id);
                continue;
            }
            const auto root = f.values[id.value];
            const auto lanes = m.type(root.type).lanes;
            const auto byte = *m.type(root.type).element;
            const auto word = *m.builtin(BuiltinType::U16), words = m.vector_of(word, lanes / 2);
            const auto add = [&](ManagedValue v) {
                v.id = ValueId{static_cast<std::uint32_t>(f.values.size())};
                v.location = root.location;
                v.inline_site = root.inline_site;
                f.values.push_back(std::move(v));
                values.push_back(f.values.back().id);
                return f.values.back().id;
            };
            const auto splat = [&](TypeId vector, TypeId lane, std::uint64_t value) {
                ManagedValue scalar, all;
                scalar.type = lane;
                scalar.integer = value;
                all.kind = K::Splat;
                all.type = vector;
                all.operands = {add(std::move(scalar))};
                return add(std::move(all));
            };
            const auto apply = [&](B op, TypeId type, ValueId a, ValueId b) {
                ManagedValue v;
                v.kind = K::Binary;
                v.type = type;
                v.binary = op;
                v.operands = {a, b};
                return add(std::move(v));
            };
            const auto view = [&](TypeId type, ValueId from) { return add(make_cast(f, m, type, C::Reinterpret, from)); };
            const bool left = root.binary == B::ShiftLeft, sign = root.binary == B::ShiftRightArithmetic;
            const auto wide = view(words, root.operands[0]);
            const auto shifted = apply(left ? B::ShiftLeft : B::ShiftRightLogical, words, wide,
                                       splat(words, word, *count));
            const auto bytes = view(root.type, shifted);
            auto result = apply(B::BitAnd, root.type, bytes,
                                splat(root.type, byte, left ? 255U << *count & 255U : 255U >> *count));
            if (sign) {
                const auto top = splat(root.type, byte, 128U >> *count);
                result = apply(B::Subtract, root.type, apply(B::BitXor, root.type, result, top), top);
            }
            auto& v = f.values[id.value];
            v.kind = K::Cast;
            v.cast = C::Reinterpret;
            v.operands = {result};
            values.push_back(id);
        }
        block.values = std::move(values);
    }
    return true;
}

void split_vector_channels(ManagedFunction& function, hir::Module& module,
                           const Subtarget& target, const VectorChannels& channels) {
    VectorLowering(function, module, target).run(&channels, false, nullptr);
}

void lower_packed_vectors(ManagedFunction& function, hir::Module& module, const Subtarget& target,
                          const CompilerOptions& options) {
    if (!std::ranges::any_of(function.values, [&](const ManagedValue& v) {
            if (v.kind == K::Binary && v.binary == B::Multiply && packed_scalar_product(target)) return true;
            return fixed(module, v.type) && type_bits(module, v.type) == 128 &&
                type_bits(module, *module.type(v.type).element) <= 32 &&
                (v.kind == K::Binary || v.kind == K::Unary ||
                v.kind == K::Splat || v.kind == K::Intrinsic || v.kind == K::InsertElement ||
                v.kind == K::Select || load_kind(v.kind) || !split(module, target, v.type));
        })) return;
    VectorLowering(function, module, target).run(nullptr, true, &options, true);
    if (options.tree_dce) remove_dead_values(function, module, options.floating_environment);
    refresh_debug_bindings(function);
}

void lower_fixed_vectors(ManagedFunction& function, hir::Module& module,
                         const Subtarget& subtarget, const CompilerOptions& options) {
    // A partial load updates the previous register value without a
    // memory round trip. A native unit can also consume widened locals
    // before the split, even with optional optimization off.
    const bool native = packed_vector_unit(subtarget) && std::ranges::any_of(function.values, [&](const auto& v) {
        return fixed(module, v.type) && !split(module, subtarget, v.type);
    });
    if (subtarget.vector_widths().empty() || native) {
        std::vector<SlotId> cells;
        for (const auto& slot : function.slots)
            if (!slot.is_volatile && !slot.address_taken && !slot.physical_location &&
                fixed(module, slot.type) && (native || !split(module, subtarget, slot.type))) cells.push_back(slot.id);
        if (!cells.empty()) promote_scalar_slots(function, module, cells);
    }
    const bool scalar = use_scalar_lanes(function, module, subtarget, options);
    const auto needs_lowering = [&](const ManagedFunction& f) {
        return std::ranges::any_of(f.values, [&](const auto& v) {
            return (scalar && fixed(module, v.type)) || split(module, subtarget, v.type) ||
                   (subtarget.target().legalize_vector_arithmetic && fixed(module, v.type) && checked_operation(v));
        });
    };
    if (options.vector_combine && options.tree_dce && !subtarget.vector_widths().empty() &&
        combine_vector_fills(function, module))
        remove_dead_values(function, module, options.floating_environment);
    if (options.tree_copy_prop && !function.debug_variables.empty())
        bind_vector_stores(function, module, subtarget);
    if (!needs_lowering(function)) return;
    // Narrow promoted lanes here, while their expression is whole. A later
    // pass can give one of its comparisons a second reader.
    const auto minimum = subtarget.target().narrow_before_vector_split;
    if (minimum && options.machine_combine &&
        (!subtarget.target().legalize_vector_arithmetic || !subtarget.vector_widths().empty())) {
        if (auto narrower = narrow_vector_expressions(function, module, minimum)) {
            function = std::move(*narrower);
            if (!needs_lowering(function)) return;
        }
    }
    for (const auto& v : function.values) {
        if (v.kind != K::MachineInstruction) continue;
        if (vector_unit_instruction(instruction_form(subtarget.target(), v.instruction_form))) continue;
        if (split(module, subtarget, v.type) || std::ranges::any_of(v.operands, [&](ValueId id) {
                return split(module, subtarget, function.values[id.value].type);
            })) return;
    }
    // Promote before splitting so loop-carried values have one phi per
    // part, and their source assignments retain individual locations.
    if (options.tree_copy_prop) {
        std::vector<SlotId> cells;
        for (const auto& slot : function.slots)
            if (!slot.is_volatile && !slot.address_taken && !slot.physical_location &&
                split(module, subtarget, slot.type)) cells.push_back(slot.id);
        if (!cells.empty()) promote_scalar_slots(function, module, cells);
        // Readers of one vector under several names then share its parts.
        propagate_trivial_copies(function, module);
    }
    if (options.vector_combine && options.tree_dce && packed_vector_unit(subtarget) &&
        combine_lane_lists(function, module, subtarget, options))
        remove_dead_values(function, module, options.floating_environment);
    if (packed_vector_unit(subtarget) && subtarget.selected_integer_bits() == 64)
        carry_doublewords(function, module, subtarget);
    VectorLowering(function, module, subtarget).run(nullptr, scalar, &options);
}

} // namespace cross::mir
