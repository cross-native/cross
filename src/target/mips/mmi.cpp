// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/vu0.hpp"

#include "middle/mir_permutation.hpp"

#include <numeric>
#include <ranges>
#include <unordered_set>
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
class Mmi final : public VectorUnit, public Quadwords {
public:
    Mmi(VectorEmitter& out, ManagedFunction& f, hir::Module& m, const Subtarget& target,
        const CompilerOptions& options, bool raw)
        : out_(out), f_(f), m_(m), cpu_(target), target_(target.target()), automatic_(!target.vector_widths().empty()), raw_(raw),
          uses_(f.values.size()),
          half_(*m.builtin(BuiltinType::U64)), quad_(m.vector_of(half_, 2)),
          void_(*m.builtin(BuiltinType::Void)) {
        for (const auto& block : f.blocks) {
            for (auto id : block.values) {
                for (auto arg : value(id).operands) ++uses_[arg.value];
                for (const auto& edge : value(id).incoming) ++uses_[edge.value.value];
            }
            if (block.terminator.value) ++uses_[block.terminator.value->value];
        }
        if (automatic_) for (const auto& block : f.blocks) find_sums(block);
        vu_ = vu0_unit(out, f, m, target, options, *this);
    }

    bool lower(ManagedValue v) override {
        // A folded integer reduction can consume a conversion still
        // held in VF. Expose it before skipping the component extracts.
        const bool handled_by_vu = vu_ && vu_->lower(v);
        if (folded_.contains(v.id.value)) return true;
        if (auto it = sums_.find(v.id.value); it != sums_.end()) {
            const auto result = reduce(it->second);
            out_.bind(v.id, 0, result);
            return true;
        }
        const bool handled = handled_by_vu || select(v);
        for (auto arg : v.operands) {
            if (!handled) unpack(arg);
            if (!--uses_[arg.value]) packed_.erase(arg.value);
        }
        return handled;
    }

    void flush() override {
        if (vu_) vu_->flush();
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

    void bind(ValueId id, ValueId reg) override {
        if (!uses_[id.value]) return;
        packed_[id.value] = reg;
        order_.push_back(id);
    }

    ValueId read(ValueId id) override {
        if (auto it = packed_.find(id.value); it != packed_.end()) return it->second;
        const auto& t = m_.type(value(id).type);
        if (t.kind != hir::Type::Kind::Vector) {
            const auto bits = out_.cast(*m_.builtin(BuiltinType::U32), id);
            const auto lo = out_.cast(half_, bits, C::ZeroExtend);
            return issue("pcpyld", quad_, {lo}, 2);
        }
        if (t.lanes < 4 && type_bits(m_, *t.element) == 32) {
            const bool pair = t.lanes == 2;
            const auto lo = out_.reinterpret_lane(id, half_, 0);
            if (pair) return issue("pcpyld", quad_, {lo}, 2);
            const auto top = out_.reinterpret_lane(id, *m_.builtin(BuiltinType::U32), 2);
            const auto hi = out_.cast(half_, top, C::ZeroExtend);
            return issue("pcpyld", quad_, {hi, lo});
        }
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

    ValueId low_word(ValueId reg) override {
        const auto lo = half(reg, false);
        return out_.cast(*m_.builtin(BuiltinType::U32), lo, C::Truncate);
    }

    void unpack(ValueId id) {
        auto it = packed_.find(id.value);
        if (it == packed_.end()) return;
        const auto reg = it->second;
        packed_.erase(it);
        const auto lanes = m_.type(value(id).type).lanes;
        const auto bits = type_bits(m_, *m_.type(value(id).type).element);
        const auto n = 64 / bits;
        const auto t = *m_.builtin(bits == 8 ? BuiltinType::U8 : bits == 16 ? BuiltinType::U16 :
                                   bits == 32 ? BuiltinType::U32 : BuiltinType::U64);
        for (unsigned i = 0; i < 2 && i * n < lanes; ++i) {
            const auto big = target_.data_layout.byte_order == ByteOrder::Big;
            const auto part = half(reg, (i != 0) != big);
            for (unsigned j = 0; j < n && i * n + j < lanes; ++j) {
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

    static std::string suffix(unsigned bits) {
        return bits == 8 ? "b" : bits == 16 ? "h" : "w";
    }

    ValueId shift(const std::string& op, ValueId a, unsigned count) {
        const auto by = out_.constant(*m_.builtin(BuiltinType::U32), count);
        return issue(op, quad_, {a, by});
    }

    ValueId splat(ValueId scalar, unsigned bits) {
        const auto type = *m_.builtin(bits == 8 ? BuiltinType::U8 : bits == 16 ? BuiltinType::U16 :
                                      bits == 32 ? BuiltinType::U32 : BuiltinType::U64);
        auto part = out_.cast(type, scalar);
        part = out_.cast(half_, part, C::ZeroExtend);
        auto result = issue("pcpyld", quad_, {part, part});
        if (bits == 32) return issue("ppacw", quad_, {result, result});
        if (bits <= 16) result = issue("pcpyh", quad_, {result});
        if (bits == 8) result = issue("ppacb", quad_, {result, result});
        return result;
    }

    // A word multiply or variable shift takes the low word of each
    // doubleword. Form two such pairs, then collect the low results.
    ValueId word_pairs(const std::string& op, ValueId a, ValueId b) {
        const auto pair = [&](const std::string& extend) {
            const auto x = issue(extend, quad_, {a}, 2);
            const auto y = issue(extend, quad_, {b}, 2);
            return issue(op, quad_, {x, y});
        };
        const auto lo = pair("pextlw");
        const auto hi = pair("pextuw");
        return issue("ppacw", quad_, {hi, lo});
    }

    ValueId same_bits(ValueId id) const {
        while (value(id).kind == K::Cast && value(id).cast == C::Reinterpret)
            id = value(id).operands.front();
        return id;
    }

    std::optional<ValueId> binary(const ManagedValue& v, unsigned bits) {
        const auto left = v.operands[0], right = v.operands[1];
        const auto op = v.binary;
        const auto lane = suffix(bits);
        if (bits == 64 && op != B::BitAnd && op != B::BitOr && op != B::BitXor) return {};
        if (op == B::ShiftLeft || op == B::ShiftRightLogical || op == B::ShiftRightArithmetic) {
            const std::string name = op == B::ShiftLeft ? "psll" : op == B::ShiftRightLogical ? "psrl" : "psra";
            const auto counts = same_bits(right);
            if (value(counts).kind == K::Splat) {
                auto amount = value(counts).operands.front();
                while (value(amount).kind == K::Cast) amount = value(amount).operands.front();
                if (value(amount).kind == K::ConstantInteger && value(amount).integer < bits) {
                    const auto n = static_cast<unsigned>(value(amount).integer);
                    const auto a = read(left);
                    if (bits != 8) return shift(name + lane, a, n);
                    const auto expand = [&](const std::string& extend) {
                        const auto h = issue(extend, quad_, {a, a});
                        if (op == B::ShiftLeft) {
                            const auto l = shift("psllh", h, 8 + n);
                            return shift("psrlh", l, 8);
                        }
                        return shift(name + "h", h, 8 + n);
                    };
                    const auto low = expand("pextlb");
                    const auto high = expand("pextub");
                    return issue("ppacb", quad_, {high, low});
                }
            }
            if (bits != 32) return {};
            const auto a = read(left);
            const auto b = read(right);
            return word_pairs(name + "vw", a, b);
        }
        std::string name;
        bool invert = false, swap = false, bias = false;
        switch (op) {
        case B::Add: name = "padd" + lane; break;
        case B::Subtract: name = "psub" + lane; break;
        case B::BitAnd: name = "pand"; break;
        case B::BitOr: name = "por"; break;
        case B::BitXor: name = "pxor"; break;
        case B::Multiply:
            if (bits == 8 || raw_) return {};
            name = bits == 16 ? "pmulth" : "pmultw";
            break;
        case B::Equal: case B::NotEqual:
            name = "pceq" + lane;
            invert = op == B::NotEqual;
            break;
        default:
            if (!is_comparison(op) || hir::is_floating(m_, *m_.type(value(left).type).element)) return {};
            name = "pcgt" + lane;
            swap = op == B::SignedLess || op == B::SignedGreaterEqual ||
                   op == B::UnsignedLess || op == B::UnsignedGreaterEqual;
            invert = op == B::SignedLessEqual || op == B::SignedGreaterEqual ||
                     op == B::UnsignedLessEqual || op == B::UnsignedGreaterEqual;
            bias = op >= B::UnsignedLess;
            break;
        }
        auto a = read(left);
        auto b = read(right);
        if (swap) std::swap(a, b);
        if (bias) {
            const auto ones = issue("pnor", quad_, {}, 6);
            auto sign = shift("psll" + (bits == 8 ? std::string("h") : lane), ones, bits - 1);
            if (bits == 8) sign = issue("ppacb", quad_, {sign, sign});
            a = issue("pxor", quad_, {a, sign});
            b = issue("pxor", quad_, {b, sign});
        }
        if (op == B::Multiply && bits == 32) return word_pairs(name, a, b);
        const auto result = issue(name, quad_, {a, b});
        if (op == B::Multiply) return issue("pmfhl_lh", quad_, {});
        if (invert) return issue("pnor", quad_, {result}, 4);
        return result;
    }

    std::optional<ValueId> choose(const ManagedValue& v, unsigned bits) {
        const auto& test = value(v.operands[0]);
        if (width(test.id) != bits) return {};
        const auto yes = v.operands[1], no = v.operands[2];
        if (test.kind == K::Binary && bits != 8 && bits != 64 &&
            test.binary >= B::SignedLess && test.binary <= B::SignedGreaterEqual &&
            ((same_bits(test.operands[0]) == same_bits(yes) && same_bits(test.operands[1]) == same_bits(no)) ||
             (same_bits(test.operands[0]) == same_bits(no) && same_bits(test.operands[1]) == same_bits(yes)))) {
            const bool less = test.binary == B::SignedLess || test.binary == B::SignedLessEqual;
            const bool minimum = less == (same_bits(test.operands[0]) == same_bits(yes));
            const auto a = read(yes);
            const auto b = read(no);
            return issue((minimum ? "pmin" : "pmax") + suffix(bits), quad_, {a, b});
        }
        if (test.kind != K::Binary || !is_comparison(test.binary)) return {};
        const auto mask = read(test.id);
        const auto a = read(yes);
        const auto b = read(no);
        const auto difference = issue("pxor", quad_, {a, b});
        const auto selected = issue("pand", quad_, {mask, difference});
        return issue("pxor", quad_, {b, selected});
    }

    std::optional<ValueId> shuffle(const ManagedValue& v, unsigned bits) {
        const auto mask = permutation_mask(v);
        const auto recipe = cpu_.lane_permutation({bits, false, {mask.data(), 128 / bits}});
        if (!recipe || (raw_ && recipe->steps.size() > 1)) return {};
        if (recipe->steps.empty()) return read(v.operands.front());
        for (const auto& step : recipe->steps) {
            const std::string name(target_.instruction_costs[step.instruction.value].name);
            if (name == "mtsab") {
                const auto count = out_.constant(*m_.builtin(BuiltinType::I32), step.immediate);
                issue(name, void_, {count}, 1);
                continue;
            }
            const auto a = read(v.operands[step.left]);
            if (name != "pcpyld" && name != "pcpyud" && name != "qfsrv") return issue(name, quad_, {a});
            const auto b = step.right == step.left ? a : read(v.operands[step.right]);
            return issue(name, quad_, {a, b});
        }
        return {};
    }

    std::optional<ValueId> packed(const ManagedValue& v, unsigned bits) {
        if (hir::is_floating(m_, *m_.type(v.type).element) || bits > 64) return {};
        if (is_permutation(v)) return shuffle(v, bits);
        if (v.kind == K::Splat) return splat(v.operands.front(), bits);
        if (v.kind == K::Binary) {
            if (width(v.operands[0]) != bits || width(v.operands[1]) != bits ||
                hir::is_floating(m_, *m_.type(value(v.operands[0]).type).element)) return {};
            return binary(v, bits);
        }
        if (v.kind == K::Select) return choose(v, bits);
        if (v.kind == K::Unary && bits <= 32) {
            const auto a = read(v.operands[0]);
            if (v.unary == UnaryOperation::BitNot) return issue("pnor", quad_, {a}, 4);
            if (v.unary == UnaryOperation::Negate) return issue("psub" + suffix(bits), quad_, {a}, 2);
            return issue("pceq" + suffix(bits), quad_, {a}, 4);
        }
        if (v.kind == K::Cast && v.cast == C::Reinterpret && width(v.operands[0]))
            return read(v.operands[0]);
        if (v.kind == K::Cast && (v.cast == C::ZeroExtend || v.cast == C::SignExtend) &&
            type_bits(m_, value(v.operands[0]).type) == 64) {
            const auto x = out_.reinterpret_lane(v.operands[0], half_, 0);
            const auto a = issue("pcpyld", quad_, {x}, 2);
            const auto lane = suffix(bits / 2);
            if (v.cast == C::ZeroExtend) return issue("pextl" + lane, quad_, {a}, 2);
            const auto sign = issue("pcgt" + lane, quad_, {a}, 2);
            return issue("pextl" + lane, quad_, {sign, a});
        }
        if (v.kind != K::Intrinsic) return {};
        using I = IntrinsicOperation;
        switch (v.intrinsic) {
        case I::UnsignedSaturatingAdd:
        case I::TruncateLanes: {
            const auto a = read(v.operands[0]);
            const auto b = read(v.operands[1]);
            if (v.intrinsic == I::TruncateLanes)
                return issue("ppac" + suffix(bits), quad_, {b, a});
            return issue("paddu" + suffix(bits), quad_, {a, b});
        }
        case I::SignExtendLow: case I::SignExtendHigh:
        case I::ZeroExtendLow: case I::ZeroExtendHigh: {
            const auto a = read(v.operands[0]);
            const auto lane = suffix(bits / 2);
            const bool upper = v.intrinsic == I::SignExtendHigh || v.intrinsic == I::ZeroExtendHigh;
            const auto op = (upper ? "pextu" : "pextl") + lane;
            if (v.intrinsic == I::ZeroExtendLow || v.intrinsic == I::ZeroExtendHigh)
                return issue(op, quad_, {a}, 2);
            const auto sign = issue("pcgt" + lane, quad_, {a}, 2);
            return issue(op, quad_, {sign, a});
        }
        default: return {};
        }
    }

    // Match a complete tree of single-use lane additions, including the
    // integer promotions of small elements. All sums here wrap at 32 bits.
    struct Sum {
        ValueId input;
        bool sign;
    };

    void find_sums(const auto& block) {
        for (auto root : std::views::reverse(block.values)) {
            const auto& v = value(root);
            if (v.kind != K::Binary || v.binary != B::Add || folded_.contains(root.value) ||
                hir::is_floating(m_, v.type) || type_bits(m_, v.type) != 32) continue;
            std::vector<ValueId> nodes;
            std::optional<Sum> sum;
            unsigned mask = 0;
            const auto visit = [&](auto&& self, ValueId id) -> bool {
                if (nodes.size() > 64 || (id != root && uses_[id.value] != 1)) return false;
                const auto& add = value(id);
                if (add.effect_output) return false;
                nodes.push_back(id);
                if (add.kind == K::Binary && add.binary == B::Add)
                    return self(self, add.operands[0]) && self(self, add.operands[1]);
                if (add.kind == K::Cast && add.cast == C::Reinterpret)
                    return self(self, add.operands[0]);
                bool sign = false;
                if (add.kind == K::Cast && (add.cast == C::SignExtend || add.cast == C::ZeroExtend)) {
                    sign = add.cast == C::SignExtend;
                    id = add.operands[0];
                    if (uses_[id.value] != 1) return false;
                    nodes.push_back(id);
                }
                const auto& extract = value(id);
                if (extract.kind != K::ExtractElement) return false;
                const auto input = extract.operands[0];
                const auto bits = width(input);
                if (!bits || bits > 32 || hir::is_floating(m_, extract.type)) return false;
                if (!sum) sum = Sum{input, sign};
                const auto& index = value(extract.operands[1]);
                if (sum->input != input || sum->sign != sign || index.kind != K::ConstantInteger ||
                    index.integer >= 128 / bits || (mask & (1U << index.integer))) return false;
                mask |= 1U << index.integer;
                return true;
            };
            if (visit(visit, root) && sum && mask + 1 == (1U << (128 / width(sum->input)))) {
                sums_.emplace(root.value, *sum);
                for (auto id : nodes) if (id != root) folded_.insert(id.value);
            }
        }
    }

    ValueId reduce(Sum sum) {
        auto a = read(sum.input);
        for (unsigned bits = width(sum.input); bits < 32; bits *= 2) {
            const auto name = suffix(bits);
            std::optional<ValueId> sign;
            if (sum.sign) sign = issue("pcgt" + name, quad_, {a}, 2);
            const auto extend = [&](const std::string& op) {
                return sign ? issue(op + name, quad_, {*sign, a}) : issue(op + name, quad_, {a}, 2);
            };
            const auto low = extend("pextl");
            const auto high = extend("pextu");
            a = issue("padd" + suffix(2 * bits), quad_, {low, high});
        }
        const auto high = issue("pcpyud", quad_, {a}, 4);
        const auto pairs = issue("paddw", quad_, {a, high});
        const auto next = issue("prot3w", quad_, {pairs});
        const auto words = issue("paddw", quad_, {pairs, next});
        const auto result = half(words, false);
        return out_.cast(*m_.builtin(BuiltinType::U32), result, C::Truncate);
    }

    bool narrow(const ManagedValue& v) {
        if (v.kind != K::Cast || v.cast != C::Truncate || v.effect_output ||
            m_.type(v.type).kind != hir::Type::Kind::Vector || type_bits(m_, v.type) != 64)
            return false;
        const auto input = v.operands.front();
        const auto bits = width(input) / 2;
        if (bits != 8 && bits != 16 && bits != 32) return false;
        const auto reg = read(input);
        const auto packed = issue("ppac" + suffix(bits), quad_, {reg}, 2);
        const auto lo = half(packed, false);
        const auto element = *m_.type(v.type).element;
        for (unsigned i = 0; i < 64 / bits; ++i) {
            auto value = lo;
            if (i) {
                const auto by = out_.constant(half_, i * bits);
                value = out_.binary(B::ShiftRightLogical, half_, lo, by);
            }
            const auto lane = out_.cast(element, value, C::Truncate);
            out_.bind(v.id, i, lane);
        }
        return true;
    }

    bool select(const ManagedValue& v) {
        if (automatic_ && narrow(v)) return true;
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
        const auto bits = width(id);
        if (!bits || bits > 64) return false;
        if (store || load_kind(v.kind)) {
            if ((!raw_ || vu_) && hir::is_floating(m_, *m_.type(value(id).type).element)) return false;
            return memory(v, id, store);
        }
        if (automatic_ && !v.effect_output) {
            if (const auto result = packed(v, bits)) {
                bind(id, *result);
                return true;
            }
        }
        return false;
    }

    VectorEmitter& out_;
    const ManagedFunction& f_;
    hir::Module& m_;
    const Subtarget& cpu_;
    const TargetInfo& target_;
    bool automatic_, raw_;
    std::unordered_set<unsigned> folded_;
    std::unordered_map<unsigned, Sum> sums_;
    std::vector<unsigned> uses_;
    TypeId half_, quad_, void_;
    std::unordered_map<unsigned, ValueId> packed_;
    std::vector<ValueId> order_;
    std::unique_ptr<VectorUnit> vu_;
};
} // namespace

bool packed_vector_unit(const Subtarget& target) {
    return target.target().architecture == "mips" && !target.vector_widths().empty();
}

bool vector_unit_instruction(const InstructionEntry& form) {
    return form.feature == "mmi" || form.feature == "vu0";
}

std::unique_ptr<VectorUnit> mmi_unit(VectorEmitter& emitter, ManagedFunction& function,
                                     hir::Module& module, const Subtarget& target,
                                     const CompilerOptions& options) {
    bool raw = false, explicit_mmi = false;
    for (const auto& v : function.values) {
        if (v.kind != K::MachineInstruction) continue;
        const auto& form = instruction_form(target.target(), v.instruction_form);
        explicit_mmi |= vector_unit_instruction(form);
        raw |= explicit_mmi || !form.implicit_reads.empty() || !form.implicit_writes.empty();
    }
    if (!explicit_mmi && target.vector_widths().empty() && !target.has_feature("vu0-vectors")) return {};
    return std::make_unique<Mmi>(emitter, function, module, target, options, raw);
}

} // namespace cross::mir
