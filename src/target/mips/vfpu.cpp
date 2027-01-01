// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_vector_unit.hpp"
#include "target/mips/features.hpp"

#include <bitset>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace cross::mir {
namespace {
using K = ValueKind;
using B = BinaryOperation;
using hir::TypeId;
using Units = std::bitset<128>;

// Column encodings use the high bit for the second possible origin.
// A pair can share its column with another pair, a triple with a scalar.
struct Column {
    unsigned base, size;
    unsigned encoded() const { return (base & 31) | (base >= 32 ? 64 : 0); }
    unsigned lane(unsigned i) const { return base + 32 * i; }
    Units units() const {
        Units bits;
        for (unsigned i = 0; i < size; ++i) bits.set(lane(i));
        return bits;
    }
};

struct Resident {
    ValueId id;
    Column column;
    bool saved;
};

unsigned condition(B op) {
    switch (op) {
    case B::Equal: return 1;
    case B::SignedLess: return 2;
    case B::SignedLessEqual: return 3;
    case B::NotEqual: return 5;
    case B::SignedGreaterEqual: return 6;
    case B::SignedGreater: return 7;
    default: return 0;
    }
}

class Vfpu final : public VectorUnit {
public:
    Vfpu(VectorEmitter& emitter, const ManagedFunction& f, const hir::Module& m,
         const TargetInfo& target, Units available, bool flags)
        : out_(emitter), f_(f), m_(m), target_(target), available_(available),
          flags_(flags), uses_(f.values.size()), word_(*m.builtin(BuiltinType::U32)),
          void_(*m.builtin(BuiltinType::Void)) {
        for (const auto& block : f.blocks) {
            for (auto id : block.values) {
                const auto& v = value(id);
                for (auto arg : v.operands) ++uses_[arg.value];
                for (const auto& edge : v.incoming) ++uses_[edge.value.value];
            }
            if (block.terminator.value) ++uses_[block.terminator.value->value];
        }
        for (const auto& block : f.blocks) {
            std::optional<ValueId> pending;
            for (auto id : block.values) {
                const auto& v = value(id);
                match_dot(v);
                if (v.kind == K::Call || v.kind == K::MachineInstruction) pending.reset();
                if (v.kind == K::Binary && condition(v.binary) && width(v.operands[0])) pending = id;
                if (v.kind == K::Select && width(id) && pending == v.operands[0] &&
                    uses_[pending->value] == 1 && !v.effect_output)
                    flags_only_.insert(pending->value);
            }
        }
    }

    bool lower(ManagedValue v) override {
        if (v.kind == K::Call || v.kind == K::MachineInstruction) flush();
        const bool handled = select(v);
        if (!handled) {
            for (auto arg : v.operands)
                if (auto* r = resident(arg)) save(*r);
        }
        for (auto arg : v.operands) --uses_[arg.value];
        std::erase_if(live_, [&](const auto& r) { return !uses_[r.id.value]; });
        pinned_.reset();
        return handled;
    }

    void flush() override {
        for (auto& r : live_) save(r);
        live_.clear();
        comparison_.reset();
    }

private:
    const ManagedValue& value(ValueId id) const { return f_.values[id.value]; }
    unsigned width(ValueId id) const {
        const auto& t = m_.type(value(id).type);
        if (t.kind != hir::Type::Kind::Vector || t.scalable || t.lanes < 2 || t.lanes > 4 ||
            !hir::is_floating(m_, *t.element) || hir::type_bits(m_, *t.element) != 32) return 0;
        return t.lanes;
    }
    ValueId imm(unsigned n) { return out_.constant(word_, n); }

    ValueId issue(std::string op, unsigned size, std::initializer_list<ValueId> args,
                  bool output = false, std::optional<EffectId> effect = {}) {
        if (size) {
            op += '_';
            op += " sptq"[size];
        }
        for (const auto* form : find_instruction_forms(target_, "$::_" + op))
            if (form->operands.size() == args.size() + output)
                return out_.emit(*form, output ? word_ : void_, args, effect);
        throw std::logic_error("missing VFPU form for " + op);
    }

    Resident* resident(ValueId id) {
        const auto it = std::ranges::find(live_, id, &Resident::id);
        return it == live_.end() ? nullptr : &*it;
    }

    void save(Resident& r) {
        if (r.saved) return;
        for (unsigned i = 0; i < r.column.size; ++i) {
            const auto bits = issue("mfv", 0, {imm(r.column.lane(i))}, true);
            out_.bind(r.id, i, bits);
        }
        r.saved = true;
    }

    Column allocate(unsigned n) {
        for (;;) {
            auto free = available_ & ~pinned_;
            for (const auto& r : live_) free &= ~r.column.units();
            for (unsigned c = 0; c < 32; ++c) {
                for (unsigned row : {0U, 4U - n}) {
                    const Column col{c + row * 32, n};
                    const auto units = col.units();
                    if ((free & units) == units) {
                        pinned_ |= units;
                        return col;
                    }
                }
            }
            auto victim = std::ranges::find_if(live_, [&](const auto& r) {
                return (pinned_ & r.column.units()).none();
            });
            save(*victim);
            live_.erase(victim);
        }
    }

    Column read(ValueId id) {
        if (const auto* r = resident(id)) {
            pinned_ |= r->column.units();
            return r->column;
        }
        const auto col = allocate(width(id));
        for (unsigned i = 0; i < col.size; ++i) {
            const auto bits = out_.cast(word_, out_.lane(id, i));
            issue("mtv", 0, {bits, imm(col.lane(i))});
        }
        live_.push_back({id, col, true});
        return col;
    }

    bool compare(const ManagedValue& v, unsigned n, unsigned cc) {
        const auto a = read(v.operands[0]);
        const auto b = read(v.operands[1]);
        issue("vcmp", n, {imm(cc), imm(a.encoded()), imm(b.encoded())});
        comparison_ = v.id;
        if (flags_only_.contains(v.id.value)) return true;
        const auto bits = issue("mfvc", 0, {imm(3)}, true);
        for (unsigned i = 0; i < n; ++i) {
            const auto shifted = out_.binary(B::ShiftRightLogical, word_, bits, imm(i));
            const auto bit = out_.binary(B::BitAnd, word_, shifted, imm(1));
            const auto mask = out_.binary(B::Subtract, word_, imm(0), bit);
            out_.bind(v.id, i, mask);
        }
        return true;
    }

    // Contract a complete reduction of a vector product. Each partial
    // sum and each lane must belong to this reduction alone.
    void match_dot(const ManagedValue& root) {
        if (root.kind != K::Binary || root.binary != B::Add || root.effect_output) return;
        const auto& last = value(root.operands[1]);
        if (last.kind != K::ExtractElement) return;
        const auto& product = value(last.operands[0]);
        if (product.kind != K::Binary || product.binary != B::Multiply || product.effect_output) return;
        const auto n = width(product.id);
        if (!n || uses_[product.id.value] != n) return;
        std::vector<ValueId> parts;
        auto sum = root.id;
        for (unsigned i = n; i-- > 0;) {
            auto term = sum;
            if (i) {
                const auto& add = value(sum);
                if (add.kind != K::Binary || add.binary != B::Add || add.effect_output ||
                    (sum != root.id && uses_[sum.value] != 1)) return;
                parts.push_back(sum);
                term = add.operands[1];
                sum = add.operands[0];
            }
            const auto& extract = value(term);
            if (extract.kind != K::ExtractElement || extract.operands[0] != product.id ||
                uses_[term.value] != 1) return;
            const auto& index = value(extract.operands[1]);
            if (index.kind != K::ConstantInteger || index.integer != i) return;
            parts.push_back(term);
        }
        dots_[product.id.value] = root.id;
        for (auto part : parts) folded_.insert(part.value);
    }

    bool select(const ManagedValue& v) {
        if (v.effect_output && !store_kind(v.kind) && !load_kind(v.kind)) return false;
        if (folded_.contains(v.id.value)) return true;
        if (const auto it = dots_.find(v.id.value); it != dots_.end()) {
            const auto a = read(v.operands[0]);
            const auto b = read(v.operands[1]);
            const auto d = allocate(1);
            issue("vdot", a.size, {imm(d.base), imm(a.encoded()), imm(b.encoded())});
            const auto bits = issue("mfv", 0, {imm(d.base)}, true);
            out_.bind(it->second, 0, bits);
            return true;
        }
        if (v.kind == K::Binary && flags_ && condition(v.binary)) {
            if (const auto n = width(v.operands[0]))
                return compare(v, n, condition(v.binary));
        }
        const bool store = store_kind(v.kind);
        const auto id = store ? v.operands.back() : v.id;
        const auto n = width(id);
        if (!n) return false;
        if (store || load_kind(v.kind)) {
            if (v.is_volatile_access || n != 4) return false;
            const auto storage = v.slot ? f_.slots[v.slot->value].type :
                v.object ? m_.object(*v.object).type : *m_.type(value(v.operands[0]).type).pointee;
            const auto alignment = v.memory_alignment ? v.memory_alignment :
                hir::natural_alignment(m_, storage, target_).value_or(1);
            if (alignment < 16) return false;
            const auto col = store ? read(id) : allocate(n);
            const auto ptr = out_.address(v);
            issue(store ? "sv" : "lv", n, {imm(col.encoded()), ptr}, false, v.effect_output);
            if (!store) live_.push_back({id, col, false});
            return true;
        }
        if (v.kind == K::Select && comparison_ == v.operands[0]) {
            const auto yes = read(v.operands[1]);
            const auto no = read(v.operands[2]);
            const auto d = allocate(n);
            issue("vmov", n, {imm(d.encoded()), imm(no.encoded())});
            issue("vcmovt", n, {imm(d.encoded()), imm(yes.encoded()), imm(6)});
            live_.push_back({id, d, false});
            return true;
        }
        if (v.kind == K::Unary && v.unary == UnaryOperation::Negate) {
            const auto a = read(v.operands[0]);
            const auto d = allocate(n);
            issue("vneg", n, {imm(d.encoded()), imm(a.encoded())});
            live_.push_back({id, d, false});
            return true;
        }
        if (v.kind != K::Binary) return false;
        std::string op;
        switch (v.binary) {
        case B::Add: op = "vadd"; break;
        case B::Subtract: op = "vsub"; break;
        case B::Multiply: op = "vmul"; break;
        case B::SignedDivide: op = "vdiv"; break;
        default: return false;
        }
        auto left = v.operands[0], right = v.operands[1];
        if (op == "vmul" && value(left).kind == K::Splat) std::swap(left, right);
        const auto a = read(left);
        unsigned b;
        if (op == "vmul" && value(right).kind == K::Splat) {
            op = "vscl";
            b = allocate(1).base;
            const auto bits = out_.cast(word_, value(right).operands[0]);
            issue("mtv", 0, {bits, imm(b)});
        } else b = read(right).encoded();
        const auto d = allocate(n);
        issue(op, n, {imm(d.encoded()), imm(a.encoded()), imm(b)});
        live_.push_back({id, d, false});
        return true;
    }

    VectorEmitter& out_;
    const ManagedFunction& f_;
    const hir::Module& m_;
    const TargetInfo& target_;
    Units available_, pinned_;
    bool flags_;
    std::vector<unsigned> uses_;
    TypeId word_, void_;
    std::vector<Resident> live_;
    std::unordered_map<unsigned, ValueId> dots_;
    std::unordered_set<unsigned> folded_, flags_only_;
    std::optional<ValueId> comparison_;
};
} // namespace

std::unique_ptr<VectorUnit> vector_unit_for(VectorEmitter& emitter, ManagedFunction& f,
                                            hir::Module& m, const Subtarget& target,
                                            const CompilerOptions& options, bool packed) {
    if (target.target().architecture != "mips") return {};
    if (target.has_feature(mips::Feature::Rsp)) return rsp_unit(emitter, f, m, target, packed);
    if (target.has_feature(mips::Feature::Mmi)) return mmi_unit(emitter, f, m, target, options);
    if (!target.has_feature(mips::Feature::Vfpu) ||
        !target.vector_float_allowed()) return {};
    // A raw prefix or register can stay live across arbitrary source
    // expressions. Leave the unit entirely to such a function.
    for (const auto& v : f.values) {
        if (v.kind == K::MachineInstruction &&
            instruction_form(target.target(), v.instruction_form).feature == "vfpu") return {};
    }
    const auto& abi = target.abi_info();
    const auto clobbered = [&](const std::string& name) {
        return std::ranges::find(abi.call_clobbers, name) != abi.call_clobbers.end() &&
               std::ranges::find(abi.reserved_registers, name) == abi.reserved_registers.end();
    };
    Units available;
    for (unsigned i = 0; i < 128; ++i)
        if (clobbered("vfpu" + std::to_string((i / 4) % 8))) available.set(i);
    if (available.none()) return {};
    return std::make_unique<Vfpu>(emitter, f, m, target.target(), available, clobbered("flags"));
}

} // namespace cross::mir
