// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/vu0.hpp"
#include "target/mips/features.hpp"

#include <bit>
#include <stdexcept>

namespace cross::mir {
namespace {
using K = ValueKind;
using B = BinaryOperation;
using hir::TypeId;

// Each register holds one vector until its last local use. Calls
// destroy every VF. Keep a clean spill copy through repeated evictions.
struct Live {
    ValueId id;
    unsigned reg;
    std::optional<SlotId> slot;
};

class Vu0 final : public VectorUnit {
public:
    Vu0(VectorEmitter& out, ManagedFunction& f, hir::Module& m, const TargetInfo& target,
        Quadwords& gprs, unsigned available)
        : out_(out), f_(f), m_(m), target_(target), gprs_(gprs), available_(available),
          uses_(f.values.size()), word_(*m.builtin(BuiltinType::U32)), quad_(m.vector_of(word_, 4)),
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
            if (!handled) release(arg);
            --uses_[arg.value];
        }
        std::erase_if(live_, [&](const auto& r) { return !uses_[r.id.value]; });
        pinned_ = 0;
        if (v.kind == K::Call)
            for (auto& r : live_) spill(r);
        return handled;
    }

    void flush() override {
        while (!live_.empty()) release(live_.back().id);
    }

private:
    const ManagedValue& value(ValueId id) const { return f_.values[id.value]; }
    unsigned width(ValueId id) const {
        const auto& t = m_.type(value(id).type);
        return t.kind == hir::Type::Kind::Vector && !t.scalable && t.lanes == 4 &&
               hir::is_floating(m_, *t.element) && type_bits(m_, *t.element) == 32 ? t.lanes : 0;
    }
    ValueId imm(unsigned n) { return out_.constant(word_, n); }

    ValueId issue(const std::string& op, std::initializer_list<ValueId> args,
                  std::optional<EffectId> effect = {}) {
        for (const auto* form : find_instruction_forms(target_, "$::_" + op))
            if (form->feature == "vu0")
                return out_.emit(*form, op == "qmfc2" ? quad_ : void_, args, effect);
        throw std::logic_error("missing VU0 instruction " + op);
    }

    ValueId address(SlotId slot) {
        ManagedValue v;
        v.slot = slot;
        return out_.address(v);
    }

    void spill(Live& r) {
        if (!r.reg) return;
        if (!r.slot) {
            ManagedSlot slot;
            slot.id = {static_cast<unsigned>(f_.slots.size())};
            slot.location = value(r.id).location;
            slot.type = quad_;
            slot.minimum_alignment = 16;
            slot.provides_storage = true;
            f_.slots.push_back(slot);
            r.slot = slot.id;
            issue("sqc2", {imm(r.reg), address(*r.slot)});
        }
        r.reg = 0;
    }

    unsigned allocate() {
        auto free = available_ & ~pinned_;
        for (const auto& r : live_) free &= ~(1U << r.reg);
        if (!free) {
            auto victim = std::ranges::find_if(live_, [&](const auto& r) {
                return r.reg && !(pinned_ & (1U << r.reg));
            });
            if (victim == live_.end()) throw std::logic_error("no VU0 scratch register");
            free = 1U << victim->reg;
            spill(*victim);
        }
        const auto reg = static_cast<unsigned>(std::countr_zero(free));
        pinned_ |= 1U << reg;
        return reg;
    }

    unsigned read(ValueId id) {
        auto it = std::ranges::find(live_, id, &Live::id);
        if (it == live_.end()) {
            const auto reg = allocate();
            const auto bits = gprs_.read(id);
            issue("qmtc2", {bits, imm(reg)});
            return reg;
        }
        if (!it->reg) {
            it->reg = allocate();
            issue("lqc2", {imm(it->reg), address(*it->slot)});
        }
        pinned_ |= 1U << it->reg;
        return it->reg;
    }

    void release(ValueId id) {
        const auto it = std::ranges::find(live_, id, &Live::id);
        if (it == live_.end()) return;
        const auto reg = read(id);
        gprs_.bind(id, issue("qmfc2", {imm(reg)}));
        pinned_ &= ~(1U << reg);
        live_.erase(it);
    }

    bool memory(const ManagedValue& v, ValueId id, bool store) {
        if (v.is_volatile_access || width(id) != 4) return false;
        const auto type = v.slot ? f_.slots[v.slot->value].type :
            v.object ? m_.object(*v.object).type : *m_.type(value(v.operands[0]).type).pointee;
        auto alignment = v.memory_alignment ? v.memory_alignment :
            static_cast<unsigned>(hir::natural_alignment(m_, type, target_).value_or(1));
        if (v.slot) alignment = std::max<unsigned>(alignment, f_.slots[v.slot->value].minimum_alignment);
        if (v.object) alignment = std::max<unsigned>(alignment, m_.object(*v.object).minimum_alignment);
        if (alignment < 16) return false;
        const auto reg = store ? read(id) : allocate();
        const auto pointer = out_.address(v);
        issue(store ? "sqc2" : "lqc2", {imm(reg), pointer}, v.effect_output);
        if (!store) live_.push_back({id, reg, {}});
        return true;
    }

    bool select(const ManagedValue& v) {
        if (store_kind(v.kind)) return memory(v, v.operands.back(), true);
        if (load_kind(v.kind)) return memory(v, v.id, false);
        return false;
    }

    VectorEmitter& out_;
    ManagedFunction& f_;
    hir::Module& m_;
    const TargetInfo& target_;
    Quadwords& gprs_;
    unsigned available_, pinned_{};
    std::vector<unsigned> uses_;
    TypeId word_, quad_, void_;
    std::vector<Live> live_;
};
} // namespace

std::unique_ptr<VectorUnit> vu0_unit(VectorEmitter& out, ManagedFunction& f, hir::Module& m,
                                    const Subtarget& cpu, const CompilerOptions& options,
                                    Quadwords& gprs) {
    const auto& target = cpu.target();
    if (!cpu.has_feature(mips::Feature::Vu0) || !cpu.has_feature(mips::Feature::NonIeeeFloat) || !cpu.has_feature("vu0-vectors") ||
        !cpu.vector_float_allowed() || target.data_layout.byte_order != ByteOrder::Little) return {};
    const auto& function = m.function(f.source);
    const auto* abi = find_abi(target, function.abi);
    if (!abi || !abi->interrupt.empty() || function.naked) return {};
    for (const auto& v : f.values) {
        if (v.kind != K::MachineInstruction) continue;
        const auto& form = instruction_form(target, v.instruction_form);
        if (form.feature == "vu0" || form.assembly_mnemonic == "cop2") return {};
    }
    unsigned available = 0;
    for (unsigned i = 1; i < 32; ++i) {
        const auto name = "vf" + std::to_string(i);
        if (std::ranges::find(abi->call_clobbers, name) != abi->call_clobbers.end() &&
            !register_reserved(target, options, *abi, name)) available |= 1U << i;
    }
    if (std::popcount(available) < 4) return {};
    return std::make_unique<Vu0>(out, f, m, target, gprs, available);
}

} // namespace cross::mir
