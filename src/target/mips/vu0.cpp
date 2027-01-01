// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/vu0.hpp"
#include "target/mips/features.hpp"

#include "middle/mir_permutation.hpp"

#include <bit>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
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
        for (const auto& block : f.blocks) prepare(block);
        local_.clear();
    }

    bool lower(ManagedValue v) override {
        if (folded_.contains(v.id.value)) return true;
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
        return t.kind == hir::Type::Kind::Vector && !t.scalable && t.lanes >= 2 && t.lanes <= 4 &&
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
        if (v.is_volatile_access || (width(id) != 4 && !(store && converted_.contains(id.value)))) return false;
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

    static unsigned mask(unsigned n) { return 16U - (16U >> n); }

    // A consumed node must have no reader outside the expression. Keep
    // the inputs live until the point that issues the entire sequence.
    struct Product {
        ValueId left, right;
        int lane{-1};
        bool identity{};
    };
    struct Plan {
        std::string op;
        std::vector<Product> terms;
        std::vector<ValueId> covered;
    };

    bool consume(ValueId id) const {
        return uses_[id.value] == 1 && !value(id).effect_output && local_.contains(id.value);
    }

    std::optional<Product> lane(ValueId id) const {
        const auto& v = value(id);
        if (v.kind != K::ExtractElement || !consume(id)) return {};
        const auto source = v.operands[0];
        const auto& index = value(v.operands[1]);
        if (index.kind != K::ConstantInteger || index.integer >= width(source)) return {};
        return Product{source, {}, static_cast<int>(index.integer)};
    }

    Product term(const ManagedValue& v, Plan& plan) const {
        Product p{v.operands[0], v.operands[1]};
        if (v.binary != B::Subtract && value(p.left).kind == K::Splat) std::swap(p.left, p.right);
        const auto& right = value(p.right);
        if (right.kind == K::Splat && consume(p.right)) {
            plan.covered.push_back(p.right);
            const auto scalar = right.operands.front();
            if (auto source = lane(scalar)) {
                plan.covered.push_back(scalar);
                p.right = source->left;
                p.lane = source->lane;
            } else {
                p.right = scalar;
                p.lane = 0;
            }
        }
        return p;
    }

    // Only left-associated chains are contracted. Do not move ACC
    // state across a load, call or another independent chain.
    bool products(const ManagedValue& v, Plan& plan) const {
        auto current = v.id;
        std::vector<ValueId> terms;
        while (value(current).kind == K::Binary && value(current).binary == B::Add &&
               (current == v.id || consume(current))) {
            const auto& add = value(current);
            auto a = add.operands[0], b = add.operands[1];
            const auto mul = [&](ValueId id) {
                return consume(id) && value(id).kind == K::Binary && value(id).binary == B::Multiply;
            };
            if (!mul(b)) std::swap(a, b);
            if (!mul(b)) break;
            if (current != v.id) plan.covered.push_back(current);
            terms.push_back(b);
            current = a;
        }
        if (terms.empty()) return false;
        plan.op = "vmadd";
        if (consume(current) && value(current).kind == K::Binary && value(current).binary == B::Multiply)
            terms.push_back(current);
        else
            plan.terms.push_back({current, {}, 3, true});
        for (auto id : std::views::reverse(terms)) {
            plan.covered.push_back(id);
            plan.terms.push_back(term(value(id), plan));
        }
        return true;
    }

    bool extremum(const ManagedValue& v, Plan& plan) const {
        const auto& cmp = value(v.operands[0]);
        if (!consume(cmp.id) || cmp.kind != K::Binary || !width(cmp.operands[0]) ||
            cmp.binary < B::SignedLess || cmp.binary > B::SignedGreaterEqual) return false;
        auto a = cmp.operands[0], b = cmp.operands[1];
        const bool less = cmp.binary == B::SignedLess || cmp.binary == B::SignedLessEqual;
        const auto yes = v.operands[1], no = v.operands[2];
        if ((yes == a && no == b) || (yes == b && no == a)) {
            plan.op = less == (yes == a) ? "vmini" : "vmax";
            plan.terms.push_back({a, b});
        } else {
            if (!less) std::swap(a, b);
            if (value(a).kind == K::Splat) std::swap(a, b);
            if (!zero(b) || !consume(b)) return false;
            const auto neg = cmp.operands[less ? 0 : 1] == a ? yes : no;
            if ((neg == yes ? no : yes) != a || value(neg).kind != K::Unary ||
                value(neg).unary != UnaryOperation::Negate || value(neg).operands.front() != a ||
                !consume(neg)) return false;
            plan.op = "vabs";
            plan.covered.push_back(neg);
            plan.covered.push_back(b);
            plan.terms.push_back({a, {}});
        }
        plan.covered.push_back(cmp.id);
        return true;
    }

    bool zero(ValueId id) const {
        const auto& v = value(id);
        if (v.kind == K::Splat || v.kind == K::Cast) return zero(v.operands.front());
        return (v.kind == K::ConstantInteger || v.kind == K::ConstantFloating) &&
               !v.integer && !v.integer_high;
    }

    struct Shuffle {
        std::array<ValueId, 4> source;
        std::array<unsigned, 4> from{};
        std::vector<ValueId> parts;
    };

    std::optional<Shuffle> shuffle(ValueId id) const {
        if (width(id) != 4) return {};
        Shuffle s;
        if (is_permutation(value(id))) {
            const auto lanes = permutation_mask(value(id));
            for (unsigned i = 0; i < 4; ++i) {
                s.source[i] = value(id).operands[lanes[i] / 4];
                s.from[i] = lanes[i] % 4;
            }
            return s;
        }
        auto cursor = id;
        unsigned written = 0;
        while (value(cursor).kind == K::InsertElement && (cursor == id || consume(cursor))) {
            const auto& args = value(cursor).operands;
            const auto& index = value(args[1]);
            if (index.kind != K::ConstantInteger || index.integer >= 4 || (written & (1U << index.integer)))
                return {};
            const auto item = lane(args[2]);
            if (!item || width(item->left) != 4) return {};
            s.source[index.integer] = item->left;
            s.from[index.integer] = static_cast<unsigned>(item->lane);
            written |= 1U << index.integer;
            s.parts.push_back(args[2]);
            if (cursor != id) s.parts.push_back(cursor);
            cursor = args[0];
        }
        if (!written) return {};
        // Lane combining can keep the source as a base when some
        // elements (often W) are already in place.
        if (written != 15) {
            if (width(cursor) != 4) return {};
            for (unsigned i = 0; i < 4; ++i) if (!(written & (1U << i))) {
                s.source[i] = cursor;
                s.from[i] = i;
            }
        } else if (consume(cursor) && zero(cursor)) s.parts.push_back(cursor);
        return s;
    }

    bool outer(const ManagedValue& v, Plan& plan) const {
        std::array<ValueId, 2> input;
        for (unsigned i = 0; i < 2; ++i) {
            const auto& product = value(v.operands[i]);
            if (product.kind != K::Binary || product.binary != B::Multiply || !consume(product.id))
                return false;
            plan.covered.push_back(product.id);
            for (unsigned j = 0; j < 2; ++j) {
                const auto id = product.operands[j];
                const auto perm = shuffle(id);
                if (!perm || !consume(id)) return false;
                const auto expected = i == j ? std::array{1U, 2U, 0U, 3U} : std::array{2U, 0U, 1U, 3U};
                const auto source = perm->source[0];
                if (perm->from != expected || (i && source != input[j]) ||
                    !std::ranges::all_of(perm->source, [&](auto part) { return part == source; })) return false;
                input[j] = source;
                plan.covered.push_back(id);
                plan.covered.insert(plan.covered.end(), perm->parts.begin(), perm->parts.end());
            }
        }
        plan.op = "vopmsub";
        plan.terms.push_back({input[0], input[1]});
        return true;
    }

    // A scalar division or square root used as the factor of every
    // lane can stay in Q. A sum of components can use VF0.w as one.
    bool scale(const ManagedValue& v, Plan& plan) const {
        auto a = v.operands[0], b = v.operands[1];
        if (v.binary == B::Multiply && value(a).kind == K::Splat) std::swap(a, b);
        if (value(b).kind != K::Splat || !consume(b)) return false;
        auto scalar = value(b).operands[0];
        plan.covered.push_back(b);
        const auto& x = value(scalar);
        const bool divide = v.binary == B::SignedDivide;
        if (!divide && x.kind == K::Binary && x.binary == B::SignedDivide && consume(scalar)) {
            const auto& one = value(x.operands[0]);
            if (one.kind != K::ConstantFloating || one.integer != 0x3f800000) return false;
            plan.covered.push_back(scalar);
            scalar = x.operands[1];
        } else if (!divide) {
            if (x.kind != K::Intrinsic || x.intrinsic != IntrinsicOperation::Sqrt) return false;
            plan.op = "vsqrt";
        }
        const auto& root = value(scalar);
        if (root.kind == K::Intrinsic && root.intrinsic == IntrinsicOperation::Sqrt && consume(scalar)) {
            if (plan.op.empty()) plan.op = "vrsqrt";
            plan.covered.push_back(scalar);
            scalar = root.operands[0];
        } else if (plan.op.empty()) plan.op = "vdiv";
        else return false;
        plan.terms.push_back({a, {}});
        while (value(scalar).kind == K::Binary && value(scalar).binary == B::Add && consume(scalar)) {
            auto tail = value(scalar).operands[1];
            auto item = lane(tail);
            if (!item || plan.terms.size() > 3) return false;
            plan.terms.push_back(*item);
            plan.covered.push_back(tail);
            plan.covered.push_back(scalar);
            scalar = value(scalar).operands[0];
        }
        auto first = lane(scalar);
        if (!first) return false;
        plan.terms.push_back(*first);
        plan.covered.push_back(scalar);
        return true;
    }

    bool match(const ManagedValue& v, Plan& plan) const {
        if (v.effect_output) return false;
        if (!width(v.id)) {
            const bool div = v.kind == K::Binary && v.binary == B::SignedDivide;
            const bool sqrt = v.kind == K::Intrinsic && v.intrinsic == IntrinsicOperation::Sqrt;
            if (!div && !sqrt) return false;
            for (auto id : v.operands) {
                const auto part = lane(id);
                if (!part) return false;
                plan.terms.push_back(*part);
                plan.covered.push_back(id);
            }
            plan.op = div ? "vdiv" : "vsqrt";
            return true;
        }
        if (v.kind == K::Select) return extremum(v, plan);
        if (v.kind == K::InsertElement || is_permutation(v)) {
            if (const auto s = shuffle(v.id)) {
                plan.op = "shuffle";
                for (unsigned i = 0; i < 4; ++i)
                    plan.terms.push_back({s->source[i], {}, static_cast<int>(s->from[i])});
                plan.covered = s->parts;
                return true;
            }
        }
        if (v.kind != K::Binary) return false;
        if (v.binary == B::Add && products(v, plan)) return true;
        if (v.binary == B::Subtract && outer(v, plan)) return true;
        if ((v.binary == B::Multiply || v.binary == B::SignedDivide) && scale(v, plan)) return true;
        plan = {};
        switch (v.binary) {
        case B::Add: plan.op = "vadd"; break;
        case B::Subtract: plan.op = "vsub"; break;
        case B::Multiply: plan.op = "vmul"; break;
        default: return false;
        }
        plan.terms.push_back(term(v, plan));
        return true;
    }

    void prepare(const ManagedBlock& block) {
        local_.clear();
        // Short vectors need GPR packing at both ends. Estimate two
        // moves/shifts per lane and a quadword join and transfer per
        // end. Keep isolated pairs and triples on the scalar FPU.
        std::unordered_map<unsigned, unsigned> depth;
        for (auto id : block.values) {
            local_.insert(id.value);
            const auto& v = value(id);
            const auto n = width(id);
            if (!n || n == 4 || v.kind != K::Binary ||
                (v.binary != B::Add && v.binary != B::Subtract && v.binary != B::Multiply)) continue;
            const auto left = depth[v.operands[0].value];
            const auto right = depth[v.operands[1].value];
            depth[id.value] = 1 + std::max(left, right);
        }
        for (auto id : std::views::reverse(block.values)) {
            const auto n = width(id);
            if (n && n < 4) {
                if (!short_.contains(id.value) && depth[id.value] * (n - 1) < 2 * (2 * n + 2))
                    continue;
                short_.insert(id.value);
                for (auto arg : value(id).operands)
                    if (width(arg) == n && local_.contains(arg.value)) short_.insert(arg.value);
            }
            if (folded_.contains(id.value)) continue;
            Plan plan;
            if (!match(value(id), plan)) continue;
            for (auto part : plan.covered) folded_.insert(part.value);
            plans_.emplace(id.value, std::move(plan));
        }
    }

    static char component(int n) { return "xyzw"[n]; }

    unsigned scaled(const Plan& plan, unsigned n) {
        const auto& parts = plan.terms;
        unsigned reg, index;
        if (parts.size() == 2) {
            reg = read(parts.back().left);
            index = static_cast<unsigned>(parts.back().lane);
        } else {
            reg = 0;
            index = 3;
            // Sum selected lanes into W. Use the opposite order from
            // the walk down the left spine of the addition tree.
            for (auto i = parts.size(); --i;) {
                const auto& p = parts[i];
                const auto input = read(p.left);
                if (i > 1) {
                    std::string op = i + 1 == parts.size() ? "vmula" : "vmadda";
                    issue(op + component(p.lane), {imm(1), imm(0), imm(input)});
                } else {
                    reg = allocate();
                    issue(std::string("vmadd") + component(p.lane), {imm(1), imm(reg), imm(0), imm(input)});
                }
                pinned_ = 0;
            }
        }
        if (plan.op == "vsqrt") issue("vsqrt", {imm(reg), imm(index)});
        else issue(plan.op, {imm(0), imm(3), imm(reg), imm(index)});
        pinned_ = 0;
        const auto input = read(parts.front().left);
        const auto dest = allocate();
        issue("vwaitq", {});
        issue("vmulq", {imm(mask(n)), imm(dest), imm(input)});
        return dest;
    }

    unsigned execute(const Plan& plan, unsigned n) {
        const auto& op = plan.op;
        const auto& p = plan.terms.front();
        if (!n) {
            const auto a = read(p.left);
            const auto x = static_cast<unsigned>(p.lane);
            if (op == "vsqrt") issue(op, {imm(a), imm(x)});
            else {
                const auto& right = plan.terms.back();
                const auto b = read(right.left);
                issue(op, {imm(a), imm(x), imm(b), imm(static_cast<unsigned>(right.lane))});
            }
            const auto d = allocate();
            issue("vwaitq", {});
            issue("vaddq", {imm(8), imm(d), imm(0)});
            return d;
        }
        if (op == "vdiv" || op == "vsqrt" || op == "vrsqrt") return scaled(plan, n);
        if (op == "shuffle") {
            const auto dest = allocate();
            unsigned done = 0;
            for (unsigned i = 0; i < 4; ++i) {
                if (done & (8U >> i)) continue;
                std::array<unsigned, 4> masks{};
                for (unsigned j = i; j < 4; ++j) {
                    const auto& item = plan.terms[j];
                    if (item.left != plan.terms[i].left) continue;
                    masks[(static_cast<unsigned>(item.lane) + 4 - j) % 4] |= 8U >> j;
                    done |= 8U >> j;
                }
                pinned_ = 1U << dest;
                auto input = read(plan.terms[i].left);
                if (masks[0]) issue("vmove", {imm(masks[0]), imm(dest), imm(input)});
                const unsigned last = masks[3] ? 3 : masks[2] ? 2 : masks[1] ? 1 : 0;
                for (unsigned r = 1; r <= last; ++r) {
                    if (masks[r]) issue("vmr32", {imm(masks[r]), imm(dest), imm(input)});
                    if (r < last) {
                        const auto tmp = r == 1 ? allocate() : input;
                        issue("vmr32", {imm(15), imm(tmp), imm(input)});
                        input = tmp;
                    }
                }
            }
            return dest;
        }
        if (op == "vabs") {
            const auto a = read(p.left);
            const auto d = allocate();
            issue(op, {imm(mask(n)), imm(d), imm(a)});
            return d;
        }
        if (op == "vopmsub") {
            const auto a = read(p.left);
            const auto b = read(p.right);
            const auto d = allocate();
            issue("vopmula", {imm(a), imm(b)});
            issue("vopmsub", {imm(d), imm(b), imm(a)});
            issue("vsub", {imm(1), imm(d), imm(0), imm(0)});
            return d;
        }
        unsigned d = 0;
        for (const auto& t : plan.terms) {
            const auto a = read(t.left);
            const auto b = t.identity ? 0 : t.right == t.left ? a : read(t.right);
            const bool acc = &t != &plan.terms.back();
            std::string name = acc ? (&t == &p ? "vmula" : "vmadda") : op;
            if (t.lane >= 0) name += component(t.lane);
            if (acc) issue(name, {imm(mask(n)), imm(a), imm(b)});
            else {
                d = allocate();
                issue(name, {imm(mask(n)), imm(d), imm(a), imm(b)});
            }
            pinned_ = 0;
        }
        return d;
    }

    bool select(const ManagedValue& v) {
        if (store_kind(v.kind)) return memory(v, v.operands.back(), true);
        if (load_kind(v.kind)) return memory(v, v.id, false);
        if (v.effect_output) return false;
        const auto n = width(v.id);
        if (n && n < 4 && !short_.contains(v.id.value)) return false;
        unsigned d;
        if (const auto it = plans_.find(v.id.value); it != plans_.end()) {
            d = execute(it->second, n);
            for (auto part : it->second.covered)
                for (auto arg : value(part).operands) --uses_[arg.value];
            if (!n) {
                const auto bits = issue("qmfc2", {imm(d)});
                out_.bind(v.id, 0, gprs_.low_word(bits));
                return true;
            }
        } else if (v.kind == K::Cast && (v.cast == CastOperation::FloatToSignedInteger ||
                                        v.cast == CastOperation::SignedIntegerToFloat)) {
            const bool to_int = v.cast == CastOperation::FloatToSignedInteger;
            const auto source = v.operands[0];
            const auto& t = m_.type(to_int ? v.type : value(source).type);
            if (t.kind != hir::Type::Kind::Vector || t.lanes != 4 || type_bits(m_, *t.element) != 32 ||
                (to_int ? width(source) : n) != 4) return false;
            const auto a = read(source);
            d = allocate();
            issue(to_int ? "vftoi0" : "vitof0", {imm(15), imm(d), imm(a)});
            if (to_int) converted_.insert(v.id.value);
        } else if (n && v.kind == K::Unary && v.unary == UnaryOperation::Negate) {
            const auto a = read(v.operands[0]);
            d = allocate();
            issue("vsub", {imm(mask(n)), imm(d), imm(0), imm(0)});
            issue("vsub", {imm(mask(n)), imm(d), imm(d), imm(a)});
        } else if (n && v.kind == K::InsertElement && zero(v.operands[2]) &&
                   value(v.operands[1]).kind == K::ConstantInteger && value(v.operands[1]).integer < n) {
            const auto a = v.operands[0];
            const auto reg = read(a);
            if (uses_[a.value] == 1) d = reg;
            else {
                d = allocate();
                issue("vmove", {imm(mask(n)), imm(d), imm(reg)});
            }
            issue("vsub", {imm(8U >> value(v.operands[1]).integer), imm(d), imm(0), imm(0)});
        } else return false;
        live_.push_back({v.id, d, {}});
        return true;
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
    std::unordered_set<unsigned> folded_, local_, converted_, short_;
    std::unordered_map<unsigned, Plan> plans_;
};
} // namespace

std::unique_ptr<VectorUnit> vu0_unit(VectorEmitter& out, ManagedFunction& f, hir::Module& m,
                                    const Subtarget& cpu, const CompilerOptions& options,
                                    Quadwords& gprs) {
    const auto& target = cpu.target();
    if (!cpu.has_feature(mips::Feature::Vu0) || !cpu.has_feature(mips::Feature::NonIeeeFloat) ||
        !cpu.has_feature("vu0-vectors") || !cpu.vector_float_allowed() || target.data_layout.byte_order != ByteOrder::Little) return {};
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
