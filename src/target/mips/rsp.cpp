// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_vector_unit.hpp"
#include "target/mips/features.hpp"

#include <array>
#include <ranges>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace cross::mir {
namespace {
using K = ValueKind;
using B = BinaryOperation;
using C = CastOperation;
using I = IntrinsicOperation;
using hir::TypeId;

constexpr unsigned High = 1, Middle = 2, Low = 4, Carry = 8; // comparisons: Carry << 1
constexpr unsigned accumulator = High | Middle | Low;

unsigned resources(const std::vector<std::string_view>& names) {
    unsigned result = 0;
    for (auto name : names) {
        auto it = std::ranges::find(mips::rsp_resources, name);
        if (it != mips::rsp_resources.end()) result |= 1U << (it - mips::rsp_resources.begin());
    }
    return result;
}

// The incoming accumulator and flags belong to the explicit instruction
// stream, including a consumer in a successor or the next loop iteration.
class Rsp final : public VectorUnit {
public:
    Rsp(VectorEmitter& out, ManagedFunction& f, hir::Module& m, const Subtarget& target, bool packed)
        : out_(out), packed_(packed), f_(f), m_(m), target_(target.target()), uses_(f), live_(f.values.size()),
          word_(*m.builtin(BuiltinType::U32)), half_(*m.builtin(BuiltinType::U16)),
          vec_(m.vector_of(half_, 8)), void_(*m.builtin(BuiltinType::Void)) {
        if (packed_) for (const auto& block : f.blocks) transfers(block);
        std::vector<unsigned> entry(f.blocks.size());
        bool changed;
        do {
            changed = false;
            for (const auto& block : std::views::reverse(f.blocks)) {
                unsigned live = 0;
                for (auto next : block.terminator.successors) live |= entry[next.value];
                for (auto id : std::views::reverse(block.values)) {
                    const auto& v = value(id);
                    live_[id.value] = live;
                    if (v.kind != K::MachineInstruction) continue;
                    const auto& form = instruction_form(target_, v.instruction_form);
                    auto reads = resources(form.implicit_reads), writes = resources(form.implicit_writes);
                    auto op = form.assembly_mnemonic;
                    if (op == "ctc2" || op == "cfc2" || op == "vsar") {
                        const auto n = value(v.operands.back()).integer;
                        if (op == "vsar") reads = n >= 8 && n <= 10 ? High << (n - 8) : 0;
                        else if (op == "ctc2") writes = Carry << n;
                        else reads = Carry << n;
                    }
                    live = (live & ~writes) | reads;
                }
                auto& before = entry[block.id.value];
                changed |= before != live;
                before = live;
            }
        } while (changed);
    }

    bool native_registers() const override { return true; }

    bool lower(ManagedValue v) override {
        if (auto it = transfers_.find(v.id.value); it != transfers_.end()) {
            transfer(v, it->second);
            return true;
        }
        if (v.kind == K::MachineInstruction) {
            const auto& form = instruction_form(target_, v.instruction_form);
            if (resources(form.implicit_writes) & Carry) {
                const auto op = form.assembly_mnemonic;
                if (op == "ctc2") {
                    if (!value(v.operands.back()).integer) carry_clear_ = constant(v.operands.front()) == 0;
                } else carry_clear_ = op != "vaddc" && op != "vsubc" && op != "vch";
            }
            return false;
        }
        if (v.kind == K::Call) carry_clear_ = false;
        pending_ = live_[v.id.value];
        if (packed_ && v.kind == K::Binary && v.binary == B::Multiply &&
            m_.type(v.type).kind == hir::Type::Kind::Builtin && !is_floating(m_, v.type) &&
            type_bits(m_, v.type) <= 32 && !(pending_ & accumulator)) {
            const auto result = scalar_product(v);
            out_.bind(v.id, 0, result);
            return true;
        }
        if (!vector(v.id)) return false;
        if (packed_ && folded(v)) return true;
        const auto result = packed_ ? select(v) : narrow(v);
        if (!result) return false;
        out_.bind(v.id, 0, *result);
        restore();
        return true;
    }

    void flush() override {
        constants_.clear();
        carry_clear_ = false;
    }

private:
    const ManagedValue& value(ValueId id) const { return f_.values[id.value]; }

    bool vector(ValueId id) const {
        const auto& t = m_.type(value(id).type);
        return t.kind == hir::Type::Kind::Vector && !t.scalable && t.lanes == 8 &&
               type_bits(m_, *t.element) == 16 && !is_floating(m_, *t.element);
    }

    ValueId bits(ValueId id) const {
        while (value(id).kind == K::Cast && value(id).cast == C::Reinterpret)
            id = value(id).operands.front();
        return id;
    }

    std::optional<unsigned> constant(ValueId id) const {
        id = bits(id);
        if (value(id).kind == K::Splat) id = bits(value(id).operands.front());
        if (value(id).kind == K::ConstantInteger) return static_cast<unsigned>(value(id).integer);
        if (value(id).kind == K::Unary && value(id).unary == UnaryOperation::Negate) {
            const auto& n = value(bits(value(id).operands[0]));
            if (n.kind == K::ConstantInteger) return 0U - static_cast<unsigned>(n.integer);
        }
        return {};
    }

    struct Transfer {
        ValueId access, reg;
        unsigned lane, count;
        bool store;
    };

    // Fold neighboring lanes only within one chain of inserts or
    // extracts. A load may reach its insert across other reads, but a
    // store can merge only with the very next memory effect.
    void transfers(const ManagedBlock& block) {
        struct Lane {
            ValueId id;
            Transfer t;
            ValueId base;
            unsigned offset;
        };
        std::vector<Lane> run;
        const auto finish = [&] {
            for (std::size_t i = 0; i < run.size();) {
                auto t = run[i].t;
                t.count = run.size() - i >= 4 ? 4 : run.size() - i >= 2 ? 2 : 1;
                const auto last = i + t.count - 1;
                for (; i < last; ++i) transfers_[run[i].id.value] = {};
                transfers_[run[last].id.value] = t;
                ++i;
            }
            run.clear();
        };
        std::unordered_set<unsigned> loads;
        for (auto id : block.values) {
            const auto& v = value(id);
            const bool store = v.kind == K::PointerStore && !v.is_volatile_access;
            if (v.effect_output) {
                if (!load_kind(v.kind) || v.is_volatile_access) loads.clear();
                if (!store && (!load_kind(v.kind) || v.is_volatile_access ||
                               (!run.empty() && run.back().t.store))) finish();
            }
            if (load_kind(v.kind) && !v.is_volatile_access && type_bits(m_, v.type) == 16)
                loads.insert(id.value);
            const bool insert = v.kind == K::InsertElement && vector(id);
            if (!store && !insert) continue;
            const auto scalar = bits(v.operands.back());
            const auto& x = value(scalar);
            if (store ? x.kind != K::ExtractElement || !vector(x.operands[0]) :
                        !loads.contains(scalar.value) || uses_.uses(scalar).size() != 1) {
                finish();
                continue;
            }
            const auto& move = store ? x : v;
            const auto lane = constant(move.operands[1]);
            const auto& access = store ? v : x;
            if (!lane || *lane >= 8 || access.access_offset.value_or(0) || access.bit_field_region) {
                finish();
                continue;
            }
            const auto reg = move.operands[0];
            auto base = access.id;
            unsigned offset = 0;
            if (!access.operands.empty()) {
                if (auto p = constant_address_offset(f_, m_, target_, access.operands[0])) {
                    base = p->first;
                    offset = static_cast<unsigned>(p->second.low);
                    if (access.kind == K::IndexedLoad) {
                        if (auto index = constant(access.operands[1])) offset += *index * 2;
                        else base = access.id;
                    }
                }
            }
            if (!run.empty()) {
                const auto& prev = run.back();
                if (prev.t.store != store || prev.base != base || prev.offset + 2 != offset ||
                    prev.t.lane + 1 != *lane || (store ? prev.t.reg != reg :
                        prev.id != reg || uses_.uses(reg).size() != 1)) finish();
            }
            run.push_back({id, {access.id, reg, *lane, 1, store}, base, offset});
        }
        finish();
    }

    void transfer(const ManagedValue& v, Transfer t) {
        if (!t.count) return;
        const auto access = value(t.access);
        const auto addr = out_.address(access);
        const auto lane = out_.constant(word_, 2 * t.lane);
        const auto* op = t.store ? (t.count == 4 ? "sdv" : t.count == 2 ? "slv" : "ssv")
                                 : (t.count == 4 ? "ldv" : t.count == 2 ? "llv" : "lsv");
        ManagedValue move;
        move.type = v.type;
        move.kind = K::MachineInstruction;
        move.instruction_form = instruction_form_id(target_, instruction(op));
        move.operands = {t.reg, lane, addr};
        if (t.store) move.effect_output = v.effect_output;
        const auto result = out_.instruction(std::move(move));
        if (!t.store) out_.bind(v.id, 0, result);
    }

    ValueId scale(unsigned n) {
        if (auto it = constants_.find(n); it != constants_.end()) return it->second;
        ManagedValue v;
        v.type = vec_;
        v.kind = K::Splat;
        v.operands = {out_.constant(half_, n)};
        const auto id = out_.instruction(std::move(v));
        constants_.emplace(n, id);
        return id;
    }

    const InstructionEntry& instruction(const std::string& op) const {
        for (const auto* form : find_instruction_forms(target_, "$::_" + op))
            if (form->feature == "rsp") return *form;
        throw std::logic_error("missing RSP instruction " + op);
    }

    ValueId issue(const InstructionEntry& form, TypeId type, std::initializer_list<ValueId> args) {
        ManagedValue v;
        v.type = type;
        v.kind = K::MachineInstruction;
        v.instruction_form = instruction_form_id(target_, form);
        v.operands = args;
        if (!form.operands.front().zero_register.empty() && form.operands.front().role == InstructionOperandRole::Input &&
            constant(v.operands.front()) == 0) {
            v.integer = 1;
            v.operands.erase(v.operands.begin());
        }
        return out_.instruction(std::move(v));
    }

    ValueId slice(unsigned n) { return issue(instruction("vsar"), vec_, {out_.constant(word_, n)}); }

    void save(unsigned writes) {
        if (!(pending_ & writes)) return;
        // The upper pair can only be restored together. VSAR itself
        // leaves all three slices intact.
        if (pending_ & writes & (High | Middle)) {
            high_ = slice(8);
            middle_ = slice(9);
        }
        if (pending_ & writes & Low) low_ = slice(10);
        for (unsigned i = 0; i < 2; ++i)
            if (pending_ & writes & (Carry << i))
                flags_[i] = issue(instruction("cfc2"), word_, {out_.constant(word_, i)});
        pending_ &= ~writes;
    }

    void restore() {
        pending_ = 0;
        if (high_) {
            // VMADH adds a signed product at bit 16. Split 65536 into
            // signed factors, and undo the bias of the unsigned middle.
            const auto top = scale(32767), sign = scale(32768), one = scale(1);
            const auto mid = alu("vxor", *middle_, sign);
            alu("vmudh", *high_, top);
            alu("vmadh", *high_, top);
            alu("vmadh", *high_, scale(2));
            alu("vmadh", mid, one);
            alu("vmadh", sign, scale(65535));
            if (low_) alu("vmadn", *low_, one);
        } else if (low_) alu("vor", *low_, *low_);
        high_.reset();
        middle_.reset();
        low_.reset();
        for (unsigned i = 0; i < 2; ++i) {
            if (!flags_[i]) continue;
            issue(instruction("ctc2"), void_, {*flags_[i], out_.constant(word_, i)});
            if (!i) carry_clear_ = false;
            flags_[i].reset();
        }
    }

    void clear_carry() {
        if (carry_clear_) return;
        save(Carry);
        auto zero = out_.constant(word_, 0);
        issue(instruction("ctc2"), void_, {zero, zero});
        carry_clear_ = true;
    }

    struct Element { ValueId source; unsigned selector; };

    // Walk the completed lane list, ignoring earlier writes to a lane.
    // Element 2/3 selects within pairs, 4..7 within halves, 8..15
    // broadcasts across the whole register.
    std::optional<Element> element(ValueId id) const {
        std::array<unsigned, 8> lanes{};
        std::optional<ValueId> source;
        unsigned filled = 0;
        for (unsigned steps = 0; filled != 255 && steps < 16; ++steps) {
            id = bits(id);
            if (source && id == *source) {
                for (unsigned i = 0; i < 8; ++i)
                    if (!(filled & (1U << i))) lanes[i] = i;
                filled = 255;
                break;
            }
            const auto& v = value(id);
            unsigned mask = 255;
            if (v.kind == K::InsertElement) {
                const auto lane = constant(v.operands[1]);
                if (!lane || *lane >= 8) return {};
                mask = 1U << *lane;
                id = v.operands[0];
                if (filled & mask) continue;
            } else if (v.kind != K::Splat) return {};
            const auto& pick = value(bits(v.operands.back()));
            if (pick.kind != K::ExtractElement || !vector(pick.operands[0])) return {};
            const auto lane = constant(pick.operands[1]);
            if (!lane || *lane >= 8) return {};
            const auto x = bits(pick.operands[0]);
            if (source && *source != x) return {};
            source = x;
            for (unsigned i = 0; i < 8; ++i)
                if (mask & ~filled & (1U << i)) lanes[i] = *lane;
            filled |= mask;
        }
        if (filled != 255) return {};
        for (unsigned width : {8U, 4U, 2U, 1U}) {
            if (lanes[0] >= width) continue;
            unsigned i = 1;
            while (i < 8 && lanes[i] == i / width * width + lanes[0]) ++i;
            if (i == 8) return Element{*source, width == 1 ? 0 : width + lanes[0]};
        }
        return {};
    }

    ValueId alu(const std::string& op, ValueId a, ValueId b) {
        const auto& form = instruction(op);
        const auto writes = resources(form.implicit_writes);
        save(writes);
        if (writes & Carry) carry_clear_ = op != "vaddc" && op != "vsubc";
        auto pick = element(b);
        if (!pick && (op == "vaddc" || op == "vadd" || op == "vmudn" || op == "vmudh" ||
                      op == "vmudl" || op == "vmulf" || op == "vand" || op == "vor" || op == "vxor")) {
            pick = element(a);
            if (pick || (!constant(b) && constant(a))) std::swap(a, b);
        }
        if (pick) b = pick->source;
        return issue(form, vec_, {a, b, out_.constant(word_, pick ? pick->selector : 0)});
    }

    // A scalar product uses lane zero. For a word product, VMUDL
    // seeds ACC_LO with the carry from the unsigned low halves.
    // The two cross terms need only their low 16 bits, so either
    // signedness gives the same result. VSAR bypasses saturation.
    ValueId scalar_product(const ManagedValue& v) {
        const auto part = [&](ValueId id) {
            const auto& x = value(bits(id));
            if (x.kind == K::Cast && (x.cast == C::SignExtend || x.cast == C::ZeroExtend) &&
                type_bits(m_, value(x.operands[0]).type) <= 16) return x.cast;
            return C::Reinterpret;
        };
        const auto a = v.operands[0], b = v.operands[1];
        const auto left = part(a), right = part(b);
        const bool pair = left != C::Reinterpret && right != C::Reinterpret;
        const auto width = type_bits(m_, v.type);
        const bool narrow = width <= 16 || std::ranges::all_of(uses_.uses(v.id), [&](auto use) {
            if (!use.user) return false;
            const auto& consumer = value(*use.user);
            return consumer.kind == K::Cast && consumer.cast == C::Truncate && type_bits(m_, consumer.type) <= 16;
        });
        const auto count = out_.constant(word_, 16);
        const auto transfer = [&](ValueId x) {
            ManagedValue empty;
            empty.kind = K::Undefined;
            empty.type = vec_;
            auto reg = out_.instruction(std::move(empty));
            if (type_bits(m_, value(x).type) < 32) x = out_.cast(word_, x, C::ZeroExtend);
            reg = issue(instruction("mtc2"), vec_, {x, reg, out_.constant(word_, 0)});
            if (pair || narrow) return reg;
            const auto high = out_.binary(B::ShiftRightLogical, word_, x, count);
            return issue(instruction("mtc2"), vec_, {high, reg, out_.constant(word_, 2)});
        };
        const auto read = [&](ValueId reg) {
            return issue(instruction("mfc2"), word_, {reg, out_.constant(word_, 0)});
        };
        const auto x = transfer(a);
        const auto y = transfer(b);
        ValueId lo, hi;
        if (narrow) {
            const auto product = alu("vmudn", x, y);
            const auto result = read(product);
            return width < 32 ? out_.cast(v.type, result, C::Truncate) : result;
        }
        if (pair && left == C::SignExtend && right == C::SignExtend) {
            alu("vmudh", x, y);
            lo = slice(9);
            hi = slice(8);
        } else if (pair && left != right) {
            hi = left == C::SignExtend ? alu("vmudm", x, y) : alu("vmudm", y, x);
            lo = slice(10);
        } else {
            lo = alu("vmudn", x, y);
            hi = alu("vmudl", x, y);
            if (!pair) {
                const auto element = out_.constant(word_, 9);
                const auto& add = instruction("vmadn");
                issue(add, vec_, {x, y, element});
                issue(add, vec_, {y, x, element});
                hi = slice(10);
            }
        }
        const auto low = read(lo);
        const auto high = read(hi);
        const auto masked = out_.binary(B::BitAnd, word_, low, out_.constant(word_, 65535));
        const auto shifted = out_.binary(B::ShiftLeft, word_, high, count);
        return out_.binary(B::BitOr, word_, masked, shifted);
    }

    ValueId product(I op, ValueId a, ValueId b) {
        if (op == I::UnsignedMultiplyHigh) return alu("vmudl", a, b);
        alu("vmudh", a, b);
        const auto hi = slice(8);
        if (op == I::SignedMultiplyHigh) return hi;
        // This MIR operation truncates and wraps. VMULF rounds and
        // saturates, including at -32768 times -32768.
        const auto lo = slice(9);
        const auto carry = alu("vmudl", lo, scale(2));
        const auto twice = alu("vaddc", hi, hi);
        return alu("vor", twice, carry);
    }

    ValueId shift(B op, ValueId a, ValueId b) {
        const auto by = [&](ValueId x, unsigned count) {
            if (!count) return x;
            if (op == B::ShiftLeft) return alu("vmudn", x, scale(1U << count));
            return alu(op == B::ShiftRightArithmetic ? "vmudm" : "vmudl",
                       x, scale(65536U >> count));
        };
        if (auto n = constant(b)) return by(a, *n & 15);
        clear_carry();
        for (unsigned bit : {1U, 2U, 4U, 8U}) {
            const auto mask = alu("vand", b, scale(bit));
            const auto shifted = by(a, bit);
            alu("veq", mask, scale(0));
            a = alu("vmrg", a, shifted);
        }
        return a;
    }

    // Inspect widened expressions before scalar lowering separates their
    // lanes. Both sides of a clamp must test the value they keep.
    struct Bound { ValueId input, other; };

    std::optional<Bound> bound(ValueId id, B op, unsigned limit) const {
        const auto& choice = value(bits(id));
        if (choice.kind != K::Select) return {};
        const auto& test = value(bits(choice.operands[0]));
        if (test.kind != K::Binary || !is_comparison(test.binary)) return {};
        for (unsigned i : {0U, 1U}) {
            if (constant(choice.operands[1 + i]) != limit) continue;
            auto relation = i ? negated_comparison(test.binary) : test.binary;
            const bool swap = constant(test.operands[0]) == limit;
            if (swap) relation = swapped_comparison(relation);
            if (constant(test.operands[!swap]) != limit) continue;
            if (relation == op || (op == B::SignedGreater && relation == B::SignedGreaterEqual) ||
                (op == B::SignedLess && relation == B::SignedLessEqual))
                return Bound{bits(test.operands[swap]), bits(choice.operands[2 - i])};
        }
        return {};
    }

    std::optional<ValueId> narrow(const ManagedValue& v) {
        if (v.kind != K::Cast || v.cast != C::Truncate) return {};
        auto id = bits(v.operands[0]);
        const auto& shape = m_.type(value(id).type);
        if (shape.kind != hir::Type::Kind::Vector || shape.lanes != 8 ||
            type_bits(m_, *shape.element) != 32) return {};
        bool clamped = false;
        for (bool upper : {true, false}) {
            const auto hi = B::SignedGreater, lo = B::SignedLess;
            const auto first = bound(id, upper ? hi : lo, upper ? 32767 : 0xffff8000);
            if (!first) continue;
            const auto inner = bound(first->other, upper ? lo : hi, upper ? 0xffff8000 : 32767);
            if (!inner || inner->input != inner->other ||
                (first->input != inner->input && first->input != first->other)) continue;
            id = inner->input;
            clamped = true;
            break;
        }
        const auto& root = value(id);
        if (root.kind != K::Binary) return {};
        const auto pair = [&](ValueId node, C extend) -> std::optional<std::array<ValueId, 2>> {
            const auto& bin = value(node);
            if (bin.kind != K::Binary) return {};
            std::array<ValueId, 2> inputs;
            for (unsigned i : {0U, 1U}) {
                const auto& arg = value(bits(bin.operands[i]));
                if (arg.kind != K::Cast || arg.cast != extend || !vector(arg.operands[0])) return {};
                inputs[i] = arg.operands[0];
            }
            return inputs;
        };
        if (clamped && (root.binary == B::Add || root.binary == B::Subtract)) {
            const auto inputs = pair(id, C::SignExtend);
            if (!inputs) return {};
            const bool add = root.binary == B::Add;
            clear_carry();
            return alu(add ? "vadd" : "vsub", inputs->front(), inputs->back());
        }
        if (root.binary != B::ShiftRightArithmetic && root.binary != B::ShiftRightLogical) return {};
        const auto by = constant(root.operands[1]);
        const bool sign = root.binary == B::ShiftRightArithmetic;
        auto term = bits(root.operands[0]);
        if (clamped) {
            const auto& sum = value(term);
            if (!sign || by != 15 || sum.kind != K::Binary || sum.binary != B::Add) return {};
            const bool left = constant(sum.operands[0]) == 16384;
            if (constant(sum.operands[!left]) != 16384) return {};
            term = bits(sum.operands[left]);
        } else if (by != 16 && !(sign && by == 15)) return {};
        const auto inputs = pair(term, sign ? C::SignExtend : C::ZeroExtend);
        if (!inputs || value(term).binary != B::Multiply) return {};
        const auto [a, b] = *inputs;
        if (clamped) return alu("vmulf", a, b);
        return product(by == 15 ? I::SignedFractionalMultiply :
                       sign ? I::SignedMultiplyHigh : I::UnsignedMultiplyHigh, a, b);
    }

    std::optional<ValueId> absolute(const ManagedValue& test, ValueId yes, ValueId no) const {
        auto op = test.binary;
        auto x = test.operands[0], y = test.operands[1];
        if (constant(x) == 0) {
            std::swap(x, y);
            op = swapped_comparison(op);
        }
        if (constant(y) != 0 || op < B::SignedLess || op > B::SignedGreaterEqual) return {};
        if (op == B::SignedGreater || op == B::SignedGreaterEqual) std::swap(yes, no);
        const auto& neg = value(bits(yes));
        if (bits(x) == bits(no) && neg.kind == K::Unary && neg.unary == UnaryOperation::Negate &&
            bits(neg.operands.front()) == bits(x)) return x;
        return {};
    }

    std::optional<ValueId> saturated(const ManagedValue& choice) const {
        const auto& test = value(choice.operands[0]);
        if (test.kind != K::Binary || test.binary < B::UnsignedLess) return {};
        auto x = test.operands[0], y = test.operands[1];
        auto op = test.binary;
        if (op == B::UnsignedGreater || op == B::UnsignedLessEqual) {
            std::swap(x, y);
            op = swapped_comparison(op);
        }
        const bool less = op == B::UnsignedLess;
        const auto limit = constant(choice.operands[less ? 1 : 2]);
        const auto& result = value(choice.operands[less ? 2 : 1]);
        if (result.kind != K::Binary) return {};
        if (limit == 0 && result.binary == B::Subtract &&
            x == result.operands[0] && y == result.operands[1]) return result.id;
        if (limit == 65535 && result.binary == B::Add && x == result.id &&
            (y == result.operands[0] || y == result.operands[1])) return result.id;
        return {};
    }

    bool folded(const ManagedValue& v) const {
        const auto users = uses_.uses(v.id);
        if (v.kind == K::Binary && (v.binary == B::Add || v.binary == B::Subtract) &&
            users.size() == (v.binary == B::Add ? 2 : 1)) {
            for (auto use : users) {
                if (!use.user) continue;
                const auto& choice = value(*use.user);
                if (choice.kind != K::Select || saturated(choice) != v.id) continue;
                if (uses_.uses(choice.operands[0]).size() == 1) return true;
            }
        }
        if (users.size() != 1 || !users[0].user) return false;
        const auto& choice = value(*users[0].user);
        if (choice.kind != K::Select || !vector(choice.id)) return false;
        if (users[0].index == 0) return v.kind == K::Binary && is_comparison(v.binary);
        const auto& test = value(choice.operands[0]);
        return v.kind == K::Unary && test.kind == K::Binary &&
               absolute(test, choice.operands[1], choice.operands[2]).has_value();
    }

    ValueId choose(B op, ValueId x, ValueId y, ValueId yes, ValueId no) {
        if (op == B::SignedGreater || op == B::SignedLessEqual ||
            op == B::UnsignedGreater || op == B::UnsignedLessEqual) {
            std::swap(x, y);
            op = swapped_comparison(op);
        }
        const bool less = op == B::SignedLess || op == B::UnsignedLess;
        const bool order = op != B::Equal && op != B::NotEqual;
        const bool direct = bits(yes) == bits(x) && bits(no) == bits(y);
        const bool reversed = bits(yes) == bits(y) && bits(no) == bits(x);
        clear_carry();
        if (op >= B::UnsignedLess) {
            const auto sign = scale(32768);
            x = alu("vxor", x, sign);
            y = alu("vxor", y, sign);
        } else if (order && (direct || reversed)) {
            return alu(less == direct ? "vlt" : "vge", x, y);
        }
        alu(op == B::Equal ? "veq" : op == B::NotEqual ? "vne" : less ? "vlt" : "vge", x, y);
        return alu("vmrg", yes, no);
    }

    ValueId choice(const ManagedValue& v) {
        const auto yes = v.operands[1], no = v.operands[2];
        const auto test = value(v.operands[0]);
        if (test.kind == K::Binary && is_comparison(test.binary)) {
            if (auto sum = saturated(v)) {
                const auto& bin = value(*sum);
                return saturate(bin.operands[0], bin.operands[1], bin.binary == B::Subtract);
            }
            if (auto x = absolute(test, yes, no)) {
                alu("vabs", *x, *x);
                return slice(10);
            }
            return choose(test.binary, test.operands[0], test.operands[1], yes, no);
        }
        return choose(B::NotEqual, test.id, scale(0), yes, no);
    }

    ValueId saturate(ValueId x, ValueId y, bool subtract) {
        const auto sum = alu(subtract ? "vsubc" : "vaddc", x, y);
        const auto zero = scale(0);
        const auto borrow = alu("vsub", zero, zero);
        if (!subtract) return alu("vor", sum, borrow);
        const auto keep = alu("vnor", borrow, borrow);
        return alu("vand", sum, keep);
    }

    std::optional<ValueId> select(const ManagedValue& v) {
        if (v.kind == K::Splat && !(pending_ & Low) && !constant(v.id) && !element(v.id)) {
            // Broadcast one transfer. VOR writes ACC_LO, so leave a
            // live sum to the preserving expansion after allocation.
            ManagedValue empty;
            empty.kind = K::Undefined;
            empty.type = vec_;
            const auto base = out_.instruction(std::move(empty));
            const auto x = out_.cast(word_, v.operands.front(), C::ZeroExtend);
            const auto lane = issue(instruction("mtc2"), vec_, {x, base, out_.constant(word_, 0)});
            const auto zero = scale(0);
            return issue(instruction("vor"), vec_, {zero, lane, out_.constant(word_, 8)});
        }
        if (v.kind == K::Select) return choice(v);
        if (v.kind == K::Unary) {
            const auto x = v.operands.front();
            if (v.unary == UnaryOperation::BitNot) return alu("vnor", x, x);
            const auto z = scale(0);
            if (v.unary == UnaryOperation::Negate) return alu("vsubc", z, x);
            return choose(B::Equal, x, z, scale(65535), z);
        }
        if (v.kind != K::Binary && v.kind != K::Intrinsic) return {};
        if (v.operands.size() != 2 || !vector(v.operands[0]) || !vector(v.operands[1])) return {};
        const auto a = v.operands[0], b = v.operands[1];
        if (v.kind == K::Intrinsic) {
            switch (v.intrinsic) {
            case I::SignedMultiplyHigh: case I::UnsignedMultiplyHigh: case I::SignedFractionalMultiply:
                return product(v.intrinsic, a, b);
            case I::UnsignedSaturatingAdd: return saturate(a, b, false);
            default: return {};
            }
        }
        switch (v.binary) {
        case B::Add: return alu("vaddc", a, b);
        case B::Subtract: return alu("vsubc", a, b);
        case B::Multiply: return alu("vmudn", a, b);
        case B::BitAnd: return alu("vand", a, b);
        case B::BitOr: return alu("vor", a, b);
        case B::BitXor: return alu("vxor", a, b);
        case B::ShiftLeft: case B::ShiftRightArithmetic: case B::ShiftRightLogical:
            return shift(v.binary, a, b);
        case B::SignedMultiplyHigh: return product(I::SignedMultiplyHigh, a, b);
        case B::UnsignedMultiplyHigh: return product(I::UnsignedMultiplyHigh, a, b);
        default:
            if (!is_comparison(v.binary)) return {};
            const auto ones = scale(65535);
            return choose(v.binary, a, b, ones, scale(0));
        }
    }

    VectorEmitter& out_;
    bool packed_;
    const ManagedFunction& f_;
    hir::Module& m_;
    const TargetInfo& target_;
    UseLists uses_;
    std::vector<unsigned> live_;
    std::unordered_map<unsigned, Transfer> transfers_;
    TypeId word_, half_, vec_, void_;
    std::unordered_map<unsigned, ValueId> constants_;
    unsigned pending_{};
    std::optional<ValueId> high_, middle_, low_;
    std::array<std::optional<ValueId>, 2> flags_;
    bool carry_clear_{};
};
} // namespace

bool packed_scalar_product(const Subtarget& target) {
    return target.has_feature(mips::Feature::Rsp);
}

std::unique_ptr<VectorUnit> rsp_unit(VectorEmitter& emitter, ManagedFunction& function,
                                     hir::Module& module, const Subtarget& target, bool packed) {
    return std::make_unique<Rsp>(emitter, function, module, target, packed);
}

// Bundle broadcast constants in first-use order. Each block loads only
// the bundles it needs. Register selection sees ordinary constant vectors.
void pack_vector_constants(ManagedModule& module, hir::Module& m, const Subtarget& target,
                           const CompilerOptions& options) {
    if (target.target().architecture != "mips") return;
    const auto scale = [&](const ManagedFunction& f, const ManagedValue& v) -> unsigned {
        if (v.kind != K::MachineInstruction || v.operands.size() != 3) return 0;
        const auto& form = instruction_form(target.target(), v.instruction_form);
        if (form.feature != "rsp" || form.operands.size() != 4 ||
            form.operands[1].register_class != "floating" ||
            form.operands[2].register_class != "floating") return 0;
        const auto& b = f.values[v.operands[1].value];
        if (b.kind != K::Splat) return 0;
        const auto& x = f.values[b.operands[0].value];
        return x.kind == K::ConstantInteger ? x.integer & 65535 : 0;
    };
    std::unordered_map<unsigned, unsigned> index;
    std::vector<unsigned> scales;
    for (const auto& f : module.functions) {
        if (!f.processor(target).has_feature(mips::Feature::Rsp)) continue;
        for (const auto& block : f.blocks)
            for (auto id : block.values)
                if (auto n = scale(f, f.values[id.value]); n &&
                    index.emplace(n, static_cast<unsigned>(scales.size())).second) scales.push_back(n);
    }
    if (scales.empty()) return;
    const auto quad = *m.builtin(BuiltinType::U128), word = *m.builtin(BuiltinType::U32);
    const auto vec = m.vector_of(*m.builtin(BuiltinType::U16), 8);
    const bool big = target.target().data_layout.byte_order == ByteOrder::Big;
    for (auto& f : module.functions) {
        if (!f.processor(target).has_feature(mips::Feature::Rsp)) continue;
        bool changed = false;
        for (auto& block : f.blocks) {
            std::unordered_map<unsigned, ValueId> loads;
            for (auto id : std::exchange(block.values, {})) {
                const auto n = scale(f, f.values[id.value]);
                if (!n) {
                    block.values.push_back(id);
                    continue;
                }
                const auto add = [&](K kind, TypeId type, unsigned number, std::initializer_list<ValueId> args) {
                    ManagedValue v;
                    v.kind = kind;
                    v.type = type;
                    v.integer = number;
                    v.operands = args;
                    v.location = f.values[id.value].location;
                    v.inline_site = f.values[id.value].inline_site;
                    v.id = {static_cast<std::uint32_t>(f.values.size())};
                    block.values.push_back(v.id);
                    f.values.push_back(std::move(v));
                    return block.values.back();
                };
                const auto lane = index.at(n), base = lane & ~7U;
                if (!loads.contains(base)) {
                    const auto x = add(K::ConstantInteger, quad, 0, {});
                    auto& literal = f.values[x.value];
                    for (unsigned i = 0; i < 8 && base + i < scales.size(); ++i) {
                        const auto lane_index = big ? 7 - i : i;
                        auto& part = lane_index < 4 ? literal.integer : literal.integer_high;
                        part |= std::uint64_t{scales[base + i]} << (16 * (lane_index % 4));
                    }
                    const auto reg = add(K::Cast, vec, 0, {x});
                    f.values[reg.value].cast = C::Reinterpret;
                    loads.emplace(base, reg);
                }
                const auto e = add(K::ConstantInteger, word, 8 + lane % 8, {});
                auto& op = f.values[id.value];
                op.operands[1] = loads.at(base);
                op.operands[2] = e;
                block.values.push_back(id);
                changed = true;
            }
        }
        if (changed) {
            remove_dead_values(f, m, options.floating_environment);
            refresh_debug_bindings(f);
        }
    }
}
} // namespace cross::mir
