// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_vector_unit.hpp"
#include "target/mips/features.hpp"

#include <array>
#include <functional>
#include <map>
#include <ranges>
#include <set>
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

bool halfwords(const hir::Module& m, TypeId id) {
    const auto& t = m.type(id);
    return t.kind == hir::Type::Kind::Vector && !t.scalable && t.lanes == 8 &&
           type_bits(m, *t.element) == 16 && !is_floating(m, *t.element);
}

bool big_endian(const TargetInfo& target) { return target.data_layout.byte_order == ByteOrder::Big; }

// The lanes of a vector constant in memory order, and its bits as one
// integer in the target's byte order.
using Lanes = std::array<std::uint16_t, 8>;

UInt128 lane_bits(const Lanes& lanes, bool big) {
    UInt128 result;
    for (unsigned i = 0; i < 8; ++i) {
        const auto n = big ? 7 - i : i;
        (n < 4 ? result.low : result.high) |= std::uint64_t{lanes[i]} << (16 * (n % 4));
    }
    return result;
}

Lanes bit_lanes(UInt128 bits, bool big) {
    Lanes lanes;
    for (unsigned i = 0; i < 8; ++i) {
        const auto n = big ? 7 - i : i;
        lanes[i] = static_cast<std::uint16_t>((n < 4 ? bits.low : bits.high) >> (16 * (n % 4)));
    }
    return lanes;
}

// What a vector holds in every execution. Lanes that nothing wrote are
// zero, and a chain of inserts counts from its last one.
std::optional<Lanes> constant_lanes(const ManagedFunction& f, const hir::Module& m, ValueId id, bool big) {
    if (!halfwords(m, f.values[id.value].type)) return {};
    Lanes lanes{};
    unsigned filled = 0;
    const auto through = [&](ValueId x) -> const ManagedValue& {
        while (f.values[x.value].kind == K::Cast && f.values[x.value].cast == C::Reinterpret)
            x = f.values[x.value].operands.front();
        return f.values[x.value];
    };
    const auto fill = [&](unsigned i, std::uint64_t n) {
        if (!(filled & (1U << i))) lanes[i] = static_cast<std::uint16_t>(n);
        filled |= 1U << i;
    };
    const auto* v = &through(id);
    for (unsigned steps = 0; v->kind == K::InsertElement && steps < 32; ++steps) {
        const auto& lane = through(v->operands[1]);
        const auto& x = through(v->operands[2]);
        if (lane.kind != K::ConstantInteger || lane.integer >= 8 || x.kind != K::ConstantInteger ||
            !halfwords(m, v->type)) return {};
        fill(static_cast<unsigned>(lane.integer), x.integer);
        v = &through(v->operands[0]);
    }
    if (v->kind == K::Undefined && filled) return lanes;
    if (v->kind == K::Splat && halfwords(m, v->type)) {
        const auto& x = through(v->operands.front());
        if (x.kind != K::ConstantInteger) return {};
        for (unsigned i = 0; i < 8; ++i) fill(i, x.integer);
        return lanes;
    }
    if (v->kind != K::ConstantInteger || type_bits(m, v->type) != 128) return {};
    const auto rest = bit_lanes({v->integer, v->integer_high}, big);
    for (unsigned i = 0; i < 8; ++i) fill(i, rest[i]);
    return lanes;
}

bool uniform(const Lanes& lanes) {
    return std::ranges::all_of(lanes, [&](auto n) { return n == lanes[0]; });
}

ValueId add_value(ManagedFunction& f, ManagedBlock& block, ManagedValue v) {
    v.id = {static_cast<std::uint32_t>(f.values.size())};
    block.values.push_back(v.id);
    f.values.push_back(std::move(v));
    return block.values.back();
}

// A constant at the place of `like`: one broadcast number, or all bits.
ValueId add_constant(ManagedFunction& f, hir::Module& m, ManagedBlock& block, const ManagedValue& like,
                     TypeId type, const Lanes& lanes, bool big) {
    const bool splat = uniform(lanes);
    auto bits = like, result = like;
    const auto n = splat ? UInt128{lanes[0]} : lane_bits(lanes, big);
    bits.type = splat ? *m.type(type).element : *m.builtin(BuiltinType::U128);
    bits.integer = n.low;
    bits.integer_high = n.high;
    result.kind = splat ? K::Splat : K::Cast;
    result.type = type;
    result.operands = {add_value(f, block, std::move(bits))};
    return add_value(f, block, std::move(result));
}

// The incoming accumulator and flags belong to the explicit instruction
// stream, including a consumer in a successor or the next loop iteration.
class Rsp final : public VectorUnit {
public:
    Rsp(VectorEmitter& out, ManagedFunction& f, hir::Module& m, const Subtarget& target, bool packed)
        : out_(out), packed_(packed), f_(f), m_(m), target_(target.target()), uses_(f), live_(f.values.size()),
          word_(*m.builtin(BuiltinType::U32)), half_(*m.builtin(BuiltinType::U16)),
          vec_(m.vector_of(half_, 8)), void_(*m.builtin(BuiltinType::Void)), big_(big_endian(target_)) {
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
        if (packed_ && v.kind == K::InsertElement) {
            if (const auto lanes = constant_lanes(f_, m_, v.id, big_)) {
                // Only the last insert of a chain needs a register.
                if (!std::ranges::all_of(uses_.uses(v.id), [&](auto use) {
                        return use.user && !use.index && value(*use.user).kind == K::InsertElement &&
                               constant_lanes(f_, m_, *use.user, big_);
                    })) out_.bind(v.id, 0, literal(*lanes));
                return true;
            }
        }
        if (half(v)) return true;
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

    bool vector(ValueId id) const { return halfwords(m_, value(id).type); }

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

    // Eight bytes that a copy only moves take the upper half of a register.
    bool half(const ManagedValue& v) {
        const bool store = v.kind == K::PointerStore;
        if ((!store && v.kind != K::PointerLoad) || v.is_volatile_access) return false;
        const auto id = store ? v.operands[1] : v.id;
        const auto& type = m_.type(value(id).type);
        if (type.kind != hir::Type::Kind::Vector || type.scalable || type.lanes != 4 ||
            type_bits(m_, *type.element) != 16) return false;
        if (store) {
            const auto found = halves_.find(id.value);
            if (found == halves_.end()) return false;
            transfer(v, {v.id, found->second, 0, 4, true});
            return true;
        }
        if (!std::ranges::all_of(uses_.uses(id), [&](const ValueUse& use) {
                return use.user && value(*use.user).kind == K::PointerStore && use.index == 1 &&
                       !value(*use.user).is_volatile_access;
            })) return false;
        ManagedValue empty;
        empty.kind = K::Undefined;
        empty.type = vec_;
        const auto base = out_.instruction(std::move(empty));
        const auto lane = out_.constant(word_, 0);
        ManagedValue move;
        move.type = vec_;
        move.kind = K::MachineInstruction;
        move.instruction_form = instruction_form_id(target_, instruction("ldv"));
        move.operands = {base, lane, out_.address(v)};
        move.effect_output = v.effect_output;
        halves_.emplace(id.value, out_.instruction(std::move(move)));
        return true;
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

    ValueId literal(const Lanes& lanes) {
        if (uniform(lanes)) return scale(lanes[0]);
        const auto bits = lane_bits(lanes, big_);
        ManagedValue v;
        v.type = *m_.builtin(BuiltinType::U128);
        v.integer = bits.low;
        v.integer_high = bits.high;
        const auto source = out_.instruction(std::move(v));
        return out_.cast(vec_, source);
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
    std::unordered_map<unsigned, ValueId> halves_;
    TypeId word_, half_, vec_, void_;
    bool big_;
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

// A private object that only whole vectors read becomes literals. Equal
// ones then share their storage, and nothing names the object any more.
void fold_vector_objects(ManagedModule& module, hir::Module& m, const Subtarget& target,
                         const ConstantObjects& objects) {
    const auto rsp = [&](const ManagedFunction& f) { return f.processor(target).has_feature(mips::Feature::Rsp); };
    if (std::ranges::none_of(module.functions, rsp)) return;
    struct Read {
        std::size_t function;
        ValueId load;
        UInt128 bits;
    };
    std::map<std::uint32_t, std::vector<Read>> reads;
    std::unordered_set<std::uint32_t> kept;
    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        const auto& f = module.functions[i];
        const AccessAnalysis analysis(f, m, target.target());
        const UseLists uses(f);
        // Follows an address to its reads.
        const auto whole = [&](const auto& self, hir::ObjectId object, ValueId id) -> bool {
            const auto& v = f.values[id.value];
            if (load_kind(v.kind)) {
                const auto access = analysis.access(v);
                if (!access || !halfwords(m, v.type) || access->address.index ||
                    access->address.base != MemoryAddress::Base::Object) return false;
                const auto bits = objects.read(object, access->address.offset, 16);
                if (bits) reads[object.value].push_back({i, id, *bits});
                return bits.has_value();
            }
            return (v.kind == K::GlobalAddress || v.kind == K::IndexedAddress ||
                    (v.kind == K::Cast && m.type(v.type).kind == hir::Type::Kind::Pointer)) &&
                std::ranges::all_of(uses.uses(id), [&](const auto& use) {
                    return use.kind == UseKind::Operand && use.user && !use.index && self(self, object, *use.user);
                });
        };
        for (const auto& block : f.blocks) for (const auto id : block.values)
            if (const auto object = f.values[id.value].object;
                object && (!rsp(f) || !m.object(*object).managed_only || !whole(whole, *object, id)))
                kept.insert(object->value);
    }
    std::vector<std::unordered_map<std::uint32_t, UInt128>> folded(module.functions.size());
    for (const auto& [object, list] : reads)
        if (!kept.contains(object))
            for (const auto& read : list) folded[read.function].emplace(read.load.value, read.bits);
    for (std::size_t i = 0; i < folded.size(); ++i) {
        if (folded[i].empty()) continue;
        auto& f = module.functions[i];
        ValueReplacements replacements;
        std::unordered_set<std::uint32_t> removed;
        for (auto& block : f.blocks) for (const auto id : std::exchange(block.values, {})) {
            block.values.push_back(id);
            const auto read = folded[i].find(id.value);
            if (read == folded[i].end()) continue;
            ManagedValue v;
            v.location = f.values[id.value].location;
            v.inline_site = f.values[id.value].inline_site;
            const bool big = big_endian(target.target());
            const auto lanes = bit_lanes(read->second, big);
            replacements.add(id, add_constant(f, m, block, v, f.values[id.value].type, lanes, big));
            removed.insert(id.value);
        }
        replacements.apply(f);
        remove_effectful_values(f, removed);
        refresh_debug_bindings(f);
    }
}

namespace {

// The number that every lane of a computation's second source holds.
std::optional<std::uint16_t> broadcast(const ManagedFunction& f, const hir::Module& m, const TargetInfo& target,
                                       const ManagedValue& v) {
    if (v.kind != K::MachineInstruction || v.operands.size() != 3) return {};
    const auto& form = instruction_form(target, v.instruction_form);
    if (form.feature != "rsp" || form.operands.size() != 4 || form.operands[1].register_class != "floating" ||
        form.operands[2].register_class != "floating") return {};
    const auto lanes = constant_lanes(f, m, v.operands[1], big_endian(target));
    return lanes && uniform(*lanes) ? std::optional(lanes->front()) : std::nullopt;
}

// The broadcast numbers of a module other than zero, eight to a vector in
// the order of their first use.
struct Broadcasts {
    std::unordered_map<unsigned, std::size_t> index;
    std::vector<Lanes> vectors;

    void add(std::uint16_t n) {
        const auto at = index.size();
        if (!n || !index.emplace(n, at).second) return;
        if (at % 8 == 0) vectors.push_back({});
        vectors.back()[at % 8] = n;
    }
};

// One definition of a vector constant serves the readers of a block: one
// that lives into it from no further out than its loops, or its own. The
// back end takes a definition out of the loops that leave a register free.
// A call changes the registers, so that the readers behind it get another.
// A phi and an instruction that overwrites part of its input would copy a
// shared one, and get their own. A broadcast second source is one lane of
// a constant at hand, or of the module's vectors of such numbers.
class ConstantPlacement {
public:
    ConstantPlacement(ManagedFunction& f, hir::Module& m, const TargetInfo& target, const Broadcasts& broadcasts)
        : f_(f), m_(m), target_(target), broadcasts_(broadcasts), uses_(f), dominators_(f),
          loops_(f, dominators_), held_(f.blocks.size()) {
        for (const auto& block : f.blocks) for (const auto id : block.values) {
            if (constant(id) && whole(id)) whole_.insert(id.value);
            calls_ |= f.values[id.value].kind == K::Call;
        }
    }

    bool run() {
        const auto live = block_liveness(f_);
        for (auto& block : f_.blocks) {
            block_ = &block;
            const auto& entering = live.live_in[block.id.value];
            for (const auto id : std::set<std::uint32_t>(entering.begin(), entering.end()))
                if (const auto lanes = constant({id}); lanes && !calls_ && !outside({id})) hold(*lanes, {id});
            for (const auto id : std::exchange(block.values, {})) {
                const auto lanes = constant(id);
                at(f_.values[id.value]);
                if (!lanes && f_.values[id.value].kind != K::Phi) read(id);
                block.values.push_back(id);
                if (lanes) hold(*lanes, id);
                if (f_.values[id.value].kind == K::Call) held().clear();
            }
            if (block.terminator.value) *block.terminator.value = settle(*block.terminator.value);
        }
        for (const auto& target : f_.blocks) for (const auto id : target.values) {
            if (f_.values[id.value].kind != K::Phi) break;
            at(f_.values[id.value]);
            for (std::size_t i = 0; i < f_.values[id.value].incoming.size(); ++i) {
                const auto edge = f_.values[id.value].incoming[i];
                block_ = &f_.blocks[edge.predecessor.value];
                const auto value = own(edge.value);
                f_.values[id.value].incoming[i].value = value;
            }
        }
        return changed_;
    }

private:
    std::optional<Lanes> constant(ValueId id) const { return constant_lanes(f_, m_, id, big_endian(target_)); }

    std::map<Lanes, ValueId>& held() { return held_[block_->id.value]; }

    bool whole(ValueId id) const {
        return std::ranges::any_of(uses_.uses(id), [&](const auto& use) {
            if (!use.user) return true;
            const auto& reader = f_.values[use.user->value];
            return constant(reader.id) ? whole(reader.id) : use.index != 1 || !broadcast(f_, m_, target_, reader);
        });
    }

    // A vector that nothing reads but broadcasts needs no register.
    void hold(const Lanes& lanes, ValueId id) {
        if (!lanes[0] || !uniform(lanes) || whole_.contains(id.value)) held().try_emplace(lanes, id);
    }

    void at(const ManagedValue& reader) {
        place_ = {};
        place_.location = reader.location;
        place_.inline_site = reader.inline_site;
    }

    void read(ValueId id) {
        // New values move the old ones, so each access names its place.
        const auto reader = [&]() -> ManagedValue& { return f_.values[id.value]; };
        if (const auto n = broadcast(f_, m_, target_, reader()))
            if (const auto source = lane(*n, f_.values[reader().operands[1].value].type)) {
                auto number = place_;
                number.type = *m_.builtin(BuiltinType::U32);
                number.integer = 8 + source->second;
                const auto element = add_value(f_, *block_, std::move(number));
                reader().operands[1] = source->first;
                reader().operands[2] = element;
            }
        for (std::size_t i = 0; i < reader().operands.size(); ++i) {
            const auto input = reader().operands[i];
            const auto next = overwrites(reader(), i) ? own(input) : settle(input);
            reader().operands[i] = next;
        }
        for (std::size_t i = 0; i < reader().call_arguments.size(); ++i) {
            if (!reader().call_arguments[i].value) continue;
            const auto next = settle(*reader().call_arguments[i].value);
            reader().call_arguments[i].value = next;
        }
    }

    // A vector with the number in one of its lanes. A whole vector of it
    // serves as it is, and zero needs no memory.
    std::optional<std::pair<ValueId, unsigned>> lane(std::uint16_t n, TypeId type) {
        Lanes all;
        all.fill(n);
        if (held().contains(all)) return {};
        for (const auto& [lanes, id] : held())
            if (const auto at = std::ranges::find(lanes, n); at != lanes.end())
                return std::pair{id, static_cast<unsigned>(at - lanes.begin())};
        if (!n) return {};
        const auto at = broadcasts_.index.at(n);
        return std::pair{define(broadcasts_.vectors[at / 8], type), static_cast<unsigned>(at % 8)};
    }

    bool overwrites(const ManagedValue& v, std::size_t input) const {
        if (v.kind == K::InsertElement) return input == 0;
        if (v.kind != K::MachineInstruction) return false;
        const auto& fields = instruction_form(target_, v.instruction_form).operands;
        for (std::size_t i = 0; i < fields.size(); ++i) {
            const auto role = fields[i].role;
            if (role == InstructionOperandRole::Output || v.zero_register_input(i)) continue;
            if (!input--) return fields[i].allow_register && role == InstructionOperandRole::InOut;
        }
        return false;
    }

    // Whether a loop around the current block leaves the definition outside.
    bool outside(ValueId id) const {
        const auto from = id.value < uses_.value_count() ? uses_.definition_block(id) : std::nullopt;
        const auto loop = loops_.innermost_loop(block_->id);
        return from && loop && !loops_.loops()[*loop].blocks.contains(from->value);
    }

    ValueId define(const Lanes& lanes, TypeId type) {
        changed_ = true;
        const auto id = add_constant(f_, m_, *block_, place_, type, lanes, big_endian(target_));
        held().emplace(lanes, id);
        return id;
    }

    ValueId settle(ValueId id) {
        const auto lanes = constant(id);
        if (!lanes) return id;
        const auto found = held().find(*lanes);
        const auto next = found != held().end() ? found->second : define(*lanes, f_.values[id.value].type);
        shared_.insert(next.value);
        if (next == id || f_.values[next.value].type == f_.values[id.value].type) return next;
        auto view = place_;
        view.kind = K::Cast;
        view.type = f_.values[id.value].type;
        view.operands = {next};
        return add_value(f_, *block_, std::move(view));
    }

    // Whether anything else reads the register of a value or of one it views.
    bool shared(ValueId id) const {
        if (id.value >= uses_.value_count() || uses_.uses(id).size() > 1 || shared_.contains(id.value)) return true;
        const auto& v = f_.values[id.value];
        if (v.kind != K::Cast) return false;
        const auto viewed = v.operands.front();
        return halfwords(m_, f_.values[viewed.value].type) && shared(viewed);
    }

    ValueId own(ValueId id) {
        const auto lanes = constant(id);
        if (!lanes) return id;
        if (calls_ || outside(id) || shared(id)) {
            changed_ = true;
            return add_constant(f_, m_, *block_, place_, f_.values[id.value].type, *lanes, big_endian(target_));
        }
        std::erase_if(held(), [&](const auto& entry) { return entry.first == *lanes; });
        return id;
    }

    ManagedFunction& f_;
    hir::Module& m_;
    const TargetInfo& target_;
    const Broadcasts& broadcasts_;
    UseLists uses_;
    DominatorTree dominators_;
    LoopForest loops_;
    std::vector<std::map<Lanes, ValueId>> held_;
    std::unordered_set<std::uint32_t> shared_, whole_;
    ManagedBlock* block_{};
    ManagedValue place_;
    bool calls_{}, changed_{};
};

} // namespace

void place_vector_constants(ManagedModule& module, hir::Module& m, const Subtarget& target,
                            const CompilerOptions& options) {
    if (target.target().architecture != "mips") return;
    const auto rsp = [&](const ManagedFunction& f) { return f.processor(target).has_feature(mips::Feature::Rsp); };
    Broadcasts broadcasts;
    for (const auto& f : module.functions | std::views::filter(rsp))
        for (const auto& block : f.blocks)
            for (const auto id : block.values)
                if (const auto n = broadcast(f, m, target.target(), f.values[id.value])) broadcasts.add(*n);
    for (auto& f : module.functions | std::views::filter(rsp)) {
        if (!ConstantPlacement(f, m, target.target(), broadcasts).run()) continue;
        remove_dead_values(f, m, options.floating_environment);
        refresh_debug_bindings(f);
    }
}
} // namespace cross::mir
