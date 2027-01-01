// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_vector_unit.hpp"

#include <numeric>
#include <stdexcept>
#include <unordered_map>

namespace cross::mir {
namespace {
using K = ValueKind;
using B = BinaryOperation;
using C = CastOperation;
using hir::TypeId;

// Only instruction results have quadword register homes. At a scalar
// consumer or a control-flow edge, expose the same lanes as the generic
// vector lowering. A call within the block can split a single quadword.
class Mmi final : public VectorUnit {
public:
    Mmi(VectorEmitter& out, const ManagedFunction& f, hir::Module& m, const TargetInfo& target)
        : out_(out), f_(f), m_(m), target_(target), uses_(f.values.size()),
          half_(*m.builtin(BuiltinType::U64)), quad_(m.vector_of(half_, 2)),
          void_(*m.builtin(BuiltinType::Void)) {
        for (const auto& block : f.blocks) {
            for (auto id : block.values) {
                for (auto arg : value(id).operands) ++uses_[arg.value];
                for (const auto& edge : value(id).incoming) ++uses_[edge.value.value];
            }
            if (block.terminator.value) ++uses_[block.terminator.value->value];
        }
    }

    bool lower(ManagedValue v) override {
        const bool handled = select(v);
        for (auto arg : v.operands) {
            if (!handled) unpack(arg);
            if (!--uses_[arg.value]) packed_.erase(arg.value);
        }
        return handled;
    }

    void flush() override {
        for (auto id : order_) unpack(id);
        order_.clear();
        packed_.clear();
    }

private:
    const ManagedValue& value(ValueId id) const { return f_.values[id.value]; }
    unsigned width(ValueId id) const {
        const auto type = value(id).type;
        const auto& t = m_.type(type);
        if (t.kind != hir::Type::Kind::Vector || t.scalable || type_bits(m_, type) != 128) return 0;
        return type_bits(m_, *t.element);
    }

    ValueId issue(const std::string& op, TypeId type, std::initializer_list<ValueId> args,
                  unsigned zeros = 0, std::optional<EffectId> effect = {}) {
        for (const auto* form : find_instruction_forms(target_, "$::_" + op)) {
            if (op == "or" && form->operands.front().value_bits != 64) continue;
            ManagedValue v;
            v.kind = K::MachineInstruction;
            v.type = type;
            v.instruction_form = instruction_form_id(target_, *form);
            v.integer = zeros;
            v.operands = args;
            v.effect_output = effect;
            return out_.instruction(std::move(v));
        }
        throw std::logic_error("missing MMI instruction " + op);
    }

    void bind(ValueId id, ValueId reg) {
        if (!uses_[id.value]) return;
        packed_[id.value] = reg;
        order_.push_back(id);
    }

    ValueId read(ValueId id) {
        if (auto it = packed_.find(id.value); it != packed_.end()) return it->second;
        const auto lo = out_.reinterpret_lane(id, half_, 0);
        const auto hi = out_.reinterpret_lane(id, half_, 1);
        if (target_.data_layout.byte_order == ByteOrder::Big) return issue("pcpyld", quad_, {lo, hi});
        return issue("pcpyld", quad_, {hi, lo});
    }

    // PCPYUD takes its low result from the high doubleword of rs.
    ValueId half(ValueId reg, bool high) {
        if (high) reg = issue("pcpyud", quad_, {reg}, 4);
        return issue("or", half_, {reg}, 4);
    }

    void unpack(ValueId id) {
        auto it = packed_.find(id.value);
        if (it == packed_.end()) return;
        const auto reg = it->second;
        packed_.erase(it);
        const auto bits = width(id);
        const auto n = 64 / bits;
        const auto t = *m_.builtin(bits == 8 ? BuiltinType::U8 : bits == 16 ? BuiltinType::U16 :
                                   bits == 32 ? BuiltinType::U32 : BuiltinType::U64);
        for (unsigned i = 0; i < 2; ++i) {
            const auto big = target_.data_layout.byte_order == ByteOrder::Big;
            const auto part = half(reg, (i != 0) != big);
            for (unsigned j = 0; j < n; ++j) {
                auto lane = part;
                const auto shift = bits * (big ? n - j - 1 : j);
                if (shift) {
                    const auto by = out_.constant(half_, shift);
                    lane = out_.binary(B::ShiftRightLogical, half_, lane, by);
                }
                out_.bind(id, i * n + j, out_.cast(t, lane, C::Truncate));
            }
        }
    }

    bool memory(const ManagedValue& v, ValueId id, bool store) {
        if (v.is_volatile_access) return false;
        const auto type = v.slot ? f_.slots[v.slot->value].type :
            v.object ? m_.object(*v.object).type : *m_.type(value(v.operands[0]).type).pointee;
        auto alignment = v.memory_alignment ? v.memory_alignment :
            static_cast<unsigned>(hir::natural_alignment(m_, type, target_).value_or(1));
        if (v.slot) alignment = std::max<unsigned>(alignment, f_.slots[v.slot->value].minimum_alignment);
        if (v.object) alignment = std::max<unsigned>(alignment, m_.object(*v.object).minimum_alignment);
        const auto address = out_.address(v);
        if (alignment < 16) {
            // The EE ignores bits 3..0 on LQ and SQ. Let the scalar
            // memory selector handle each (possibly unaligned) half.
            const auto big = target_.data_layout.byte_order == ByteOrder::Big;
            const auto second = std::gcd(alignment, 8U);
            if (store) {
                const auto reg = read(id);
                const auto a = half(reg, big);
                const auto b = half(reg, !big);
                out_.piece(v, address, half_, 0, alignment, a, false);
                out_.piece(v, address, half_, 1, second, b, true);
            } else {
                const auto a = out_.piece(v, address, half_, 0, alignment, {}, false);
                const auto b = out_.piece(v, address, half_, 1, second, {}, true);
                bind(id, big ? issue("pcpyld", quad_, {a, b}) : issue("pcpyld", quad_, {b, a}));
            }
        } else if (store) {
            const auto reg = read(id);
            issue("sq", void_, {reg, address}, 0, v.effect_output);
        } else {
            bind(id, issue("lq", quad_, {address}, 0, v.effect_output));
        }
        return true;
    }

    bool select(const ManagedValue& v) {
        if (v.kind == K::MachineInstruction &&
            vector_unit_instruction(instruction_form(target_, v.instruction_form))) {
            auto op = v;
            const auto name = instruction_form(target_, v.instruction_form).assembly_mnemonic;
            if (name == "lq" || (name == "sq" && op.operands.size() == 2)) {
                const bool write = name == "sq";
                op.kind = write ? K::PointerStore : K::PointerLoad;
                if (write) std::swap(op.operands.front(), op.operands.back());
                return memory(op, write ? op.operands.back() : v.id, write);
            }
            for (auto& arg : op.operands)
                if (width(arg)) arg = read(arg);
            if (!width(v.id) && op.operands == v.operands) return false;
            const auto result = out_.instruction(std::move(op));
            if (width(v.id)) bind(v.id, result);
            return true;
        }
        const auto store = store_kind(v.kind);
        const auto id = store ? v.operands.back() : v.id;
        if (!width(id) || width(id) > 64) return false;
        if (store || load_kind(v.kind)) return memory(v, id, store);
        return false;
    }

    VectorEmitter& out_;
    const ManagedFunction& f_;
    hir::Module& m_;
    const TargetInfo& target_;
    std::vector<unsigned> uses_;
    TypeId half_, quad_, void_;
    std::unordered_map<unsigned, ValueId> packed_;
    std::vector<ValueId> order_;
};
} // namespace

bool vector_unit_instruction(const InstructionEntry& form) {
    return form.feature == "mmi";
}

std::unique_ptr<VectorUnit> mmi_unit(VectorEmitter& emitter, const ManagedFunction& function,
                                     hir::Module& module, const Subtarget& target) {
    for (const auto& v : function.values)
        if (v.kind == K::MachineInstruction &&
            vector_unit_instruction(instruction_form(target.target(), v.instruction_form)))
            return std::make_unique<Mmi>(emitter, function, module, target.target());
    return {};
}

} // namespace cross::mir
