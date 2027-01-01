// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/riscv/machine.hpp"
#include "target/riscv/floating.hpp"

#include "backend/native/jump_tables.hpp"
#include "backend/native/symbols.hpp"
#include "backend/native/tls.hpp"

#include <algorithm>
#include <bit>

namespace cross::riscv {
namespace {

using machine::Register;
using native::Address;
using native::block_operand;
using native::immediate_operand;
using native::register_operand;
using B = mir::BinaryOperation;
using K = mir::ValueKind;
using V = mir::ManagedValue;
using Id = mir::ValueId;
using Op = Opcode;

class Selector final : public native::FunctionSelector {
public:
    using FunctionSelector::FunctionSelector;

private:
    using FunctionSelector::constant;

    native::RegisterFile register_file(const AbiEntry& abi) const override {
        return registers(subtarget_, options_, abi);
    }
    bool lives_in_floating(hir::TypeId type) const override {
        return is_floating(hir_, type) && !software_float_width(target_.software_float_expansion(subtarget_, true),
                                                                type_bits(hir_, type));
    }
    bool lives_in_pair(hir::TypeId type) const override {
        return type_bits(hir_, type) == 2 * word_bits_ && !lives_in_floating(type);
    }
    std::string_view unsupported_type(hir::TypeId type) const override {
        if (is_floating(hir_, type) && type_bits(hir_, type) != 80) return {};
        if (is_void(hir_, type) || native::interfaces::is_general_scalar(hir_, type) ||
            native::interfaces::is_aggregate(hir_, type) || wide_integer(type)) return {};
        return "this scalar or vector type";
    }
    void prepare(const hir::Function&) override {
        count_uses();
        find_fused_comparisons(true);
        if (!floating_contraction(options_)) return;
        for (const auto& v : source_->values) {
            if (v.kind != K::Binary || (v.binary != B::Add && v.binary != B::Subtract) ||
                !lives_in_floating(v.type)) continue;
            for (auto id : v.operands) {
                const auto& product = value(id);
                if (product.kind == K::Binary && product.binary == B::Multiply && uses_[id.value] == 1 &&
                    block_of(id) == block_of(v.id)) {
                    fused_.insert(id.value);
                    break;
                }
            }
        }
    }
    bool compared_type(hir::TypeId type) const override { return !is_floating(hir_, type) && type_bits(hir_, type) <= word_bits_; }
    bool absorbed(Id id) const override { return fused_.contains(id.value); }
    Register zero() const { return native::hard_register(0, word_bits_); }
    Register temp() { return new_register(word_bits_); }
    Register calc(Op op, Register a, Register b) { return compute(op, word_bits_, {a, b}); }
    Register unary(Op op, Register a, std::uint64_t n) { return compute(op, word_bits_, {a}, {n}); }
    bool has(std::string_view feature) const { return subtarget_.has_feature(feature); }
    bool word(unsigned bits) const { return bits == 32 && word_bits_ == 64; }
    unsigned incoming_bits(const ValuePiece& piece, unsigned bits) const override {
        return word(bits) && !native::interfaces::supplies_signed_word(piece, bits) ? word_bits_ : bits;
    }
    void copy(Register to, Register from) override {
        if (word(to.mode.bits) && from.mode.bits > 32)
            define(Op::Addiw, to, {from}, {0});
        else FunctionSelector::copy(to, from);
    }
    void move(Register to, Register from) override {
        const auto fp = floating_register(to);
        if (fp == floating_register(from)) return copy(to, from);
        const bool single = (fp ? to : from).mode.bits == 32;
        define(fp ? (single ? Op::FmvWX : Op::FmvDX) : (single ? Op::FmvXW : Op::FmvXD), to, {from});
    }
    void constant(Register to, std::uint64_t n) override {
        if (word_bits_ == 32) n = static_cast<std::uint32_t>(n);
        else if (word(to.mode.bits)) n = static_cast<std::uint64_t>(std::int32_t(n));
        define(Op::Constant, to, {}, {n});
    }
    void floating_constant(Register to, std::uint64_t n) override {
        const bool single = to.mode.bits == 32;
        if (single) n &= UINT32_MAX;
        if (has("zfa")) {
            for (unsigned i = 0; i < fli_values.size(); ++i) {
                const double x = fli_value(i, single ? 's' : 'd');
                const auto bits = single ? std::bit_cast<std::uint32_t>(static_cast<float>(x))
                                         : std::bit_cast<std::uint64_t>(x);
                if (bits != n) continue;
                define(single ? Op::FliS : Op::FliD, to, {}, {i});
                return;
            }
        }
        if (!n && !single && word_bits_ == 32) {
            define(Op::FcvtDW, to, {zero()});
        } else if (single || (word_bits_ == 64 && fits(std::int64_t(n)))) {
            move(to, n ? constant(to.mode.bits, n) : zero());
        } else {
            const auto base = temp();
            define(Op::Address, base, {}).operands.emplace_back(
                machine::LiteralPoolOperand{{n, 0, to.mode, false}, {}, 0, machine::LiteralPoolKind::Floating});
            load_bytes(to, Address::at(base), 8, false, false);
        }
    }
    std::optional<machine::StackSlotId> transfer_;
    Address transfer_slot() {
        if (!transfer_) transfer_ = temporary_slot(8, 8, "$transfer", location_);
        return Address::in_slot(*transfer_);
    }
    void join_pair(Register to, Register low, Register high) override {
        const auto slot = transfer_slot();
        store(low, slot, 4);
        store(high, advanced(slot, 4, 4), 4);
        load_bytes(to, slot, 8, false, false);
    }
    void split_pair(Register low, Register high, Register from) override {
        const auto slot = transfer_slot();
        store(from, slot, 8);
        load_bytes(low, slot, 4, false, false);
        load_bytes(high, advanced(slot, 4, 4), 4, false, false);
    }
    std::optional<Register> vector_piece(Register, const ValuePiece&) override { return {}; }
    void compose_vector(Register, const std::vector<std::pair<Register, const ValuePiece*>>&) override {
        unsupported(location_, "vectors");
    }
    void vector_memory(Id, Address, bool, unsigned, bool) override { unsupported(location_, "vectors"); }
    void lower_atomic(const V& v) override {
        using A = mir::AtomicOperation;
        const bool fence = v.atomic == A::ThreadFence || v.atomic == A::SignalFence;
        const bool ordered = v.memory_order != MemoryOrder::Relaxed;
        if (ordered) emit(target(Op::Fence)).has_side_effects = true;
        if (fence) return;
        const auto type = *hir_.type(value(v.operands[0]).type).pointee;
        const auto bits = std::max(8U, type_bits(hir_, type));
        if (!has("a") || bits > word_bits_) return unsupported(v.location, "this atomic width without A");
        const auto pointer = reg(v.operands[0]);
        if (v.atomic == A::Load) load_bytes(reg(v.id), Address::at(pointer), bits / 8, false, true);
        else if (v.atomic == A::Store) store(reg(v.operands[1]), Address::at(pointer), bits / 8, bits / 8, true);
        else {
            auto i = target(Op::Atomic);
            for (auto id : v.operands) i.uses.push_back(reg(id));
            i.defs = {reg(v.id)};
            i.may_load = i.may_store = i.has_side_effects = true;
            const bool loop = bits < 32 || v.atomic == A::CompareExchange || v.atomic == A::FetchUpdate;
            if (loop) {
                // Allocate every temporary before opening a reservation.
                for (unsigned n = 0; n < 3; ++n) i.defs.push_back(temp());
                if (bits < 32) {
                    const auto lane = unary(Op::Andi, pointer, 3);
                    i.uses.push_back(unary(Op::Slli, lane, 3));
                    i.uses[0] = unary(Op::Andi, pointer, ~std::uint64_t{3});
                }
                if (v.atomic == A::CompareExchange) {
                    const auto expected = temp();
                    load_bytes(expected, Address::at(i.uses[1]), bits / 8, bits >= 32, false);
                    i.uses.push_back(expected);
                } else if (v.atomic == A::FetchUpdate) {
                    const bool sign = v.binary == B::SignedDivide || v.binary == B::SignedRemainder;
                    auto rhs = extend(i.uses[1], bits, sign, word_bits_);
                    if ((v.binary == B::Multiply && !has("zmmul")) ||
                        (v.binary >= B::SignedDivide && v.binary <= B::UnsignedRemainder && !has("m"))) {
                        i.defs.push_back(temp());
                        i.defs.push_back(temp());
                        if (sign) {
                            i.uses.push_back(rhs);
                            const auto mask = unary(Op::Srai, rhs, word_bits_ - 1);
                            rhs = magnitude(rhs, mask);
                        }
                    }
                    i.uses[1] = rhs;
                }
            }
            if (v.atomic == A::FetchSub) i.uses[1] = calc(Op::Sub, zero(), i.uses[1]);
            i.operands = {immediate_operand(static_cast<unsigned>(v.atomic)), immediate_operand(bits),
                          immediate_operand(static_cast<unsigned>(v.binary))};
            emit(std::move(i));
        }
        if (ordered) emit(target(Op::Fence)).has_side_effects = true;
    }

    Register extend(Register r, unsigned bits, bool sign, unsigned width) override {
        if (bits >= width) return r;
        if (!sign && bits <= 11) return compute(Op::Andi, width, {r}, {(1U << bits) - 1});
        if (sign && bits == 32) return r.mode.bits == 32 ? r : unary(Op::Addiw, r, 0);
        if (!sign && bits == 32 && has("zba")) return calc(Op::Adduw, r, zero());
        if (has("zbb")) {
            if (bits == 16) return compute(sign ? Op::Sexth : Op::Zexth, width, {r});
            if (sign && bits == 8) return compute(Op::Sextb, width, {r});
        }
        const auto up = unary(Op::Slli, r, word_bits_ - bits);
        return compute(sign ? Op::Srai : Op::Srli, width, {up}, {word_bits_ - bits});
    }
    Register extend_field(Register r, unsigned bits, bool sign, unsigned width) override {
        return extend(r, bits, sign, width);
    }
    Register low_bits(Register r, unsigned kept, unsigned width) override {
        return extend(r, kept, false, width);
    }
    Register promoted(Id id, bool sign) { return extend(reg(id), bits_of(id), sign, word_bits_); }
    // Sign extension preserves unsigned order too.
    Register comparable(Id id, bool sign) { return word(bits_of(id)) ? reg(id) : promoted(id, sign); }
    void bitwise(B op, Register to, Register a, Register b) override {
        define(op == B::BitAnd ? Op::And : op == B::BitOr ? Op::Or : Op::Xor, to, {a,b});
    }
    void shift(B op, Register to, Register r, unsigned n) override {
        const bool w = word(to.mode.bits);
        define(op == B::ShiftLeft ? (w ? Op::Slliw : Op::Slli) :
               op == B::ShiftRightLogical ? (w ? Op::Srliw : Op::Srli) : (w ? Op::Sraiw : Op::Srai),
               to, {r}, {n % (w ? 32 : word_bits_)});
    }

    // Keep both operands alive up to the branch. A low bit in the
    // predicate selects its complement when the true edge falls through.
    struct Condition { Test test; Register left, right; };
    Condition comparison(const V& v) {
        if (v.kind == K::Unary) return {Eq, comparable(v.operands[0], false), zero()};
        auto op = v.binary;
        auto [a,b] = ordered_operands(v);
        if (op == B::SignedGreater || op == B::UnsignedGreater ||
            op == B::SignedLessEqual || op == B::UnsignedLessEqual) {
            std::swap(a,b);
            op = mir::swapped_comparison(op);
        }
        const bool sign = op == B::SignedLess || op == B::SignedGreaterEqual;
        const auto test = op == B::Equal ? Eq : op == B::NotEqual ? Ne : op == B::SignedLess ? Lt :
                          op == B::UnsignedLess ? Ltu : op == B::SignedGreaterEqual ? Ge : Geu;
        const auto left = comparable(a, sign);
        const auto right = constant_of(b) == 0 ? zero() : comparable(b, sign);
        return {test, left, right};
    }
    Condition condition(Id id) {
        if (absorbed(id)) return comparison(value(id));
        return {Ne, comparable(id, false), zero()};
    }
    void branch(Condition c, Instruction& i) {
        i.operands = {immediate_operand(c.test), register_operand(c.left), register_operand(c.right)};
        i.uses = {c.left};
        if (!is_zero_register(c.right)) i.uses.push_back(c.right);
    }
    void branch_on(Id id, Instruction& i) override {
        const auto& v = value(id);
        if (options_.jump_tables && absorbed(id) && v.kind == K::Binary &&
            (v.binary == B::Equal || v.binary == B::NotEqual)) {
            const auto [a,b] = ordered_operands(v);
            if (const auto n = constant_of(b)) {
                i.uses = {reg(a)};
                i.operands = {immediate_operand(v.binary == B::Equal ? Eq : Ne), register_operand(reg(a)),
                              immediate_operand(*n & (UINT64_MAX >> (64 - bits_of(a))))};
                return;
            }
        }
        branch(condition(id), i);
    }
    static std::optional<native::EqualityBranch> equality(const machine::Block& block) {
        const auto& i = block.instructions.back();
        if (i.kind != machine::InstructionKind::ConditionalBranch ||
            !std::holds_alternative<machine::ImmediateOperand>(i.operands[2])) return {};
        const auto n = std::get<machine::ImmediateOperand>(i.operands[2]).value;
        const bool eq = std::get<machine::ImmediateOperand>(i.operands[0]).value == Eq;
        const auto yes = std::get<machine::BlockOperand>(i.operands[eq ? 3 : 4]).target;
        const auto no = std::get<machine::BlockOperand>(i.operands[eq ? 4 : 3]).target;
        return native::EqualityBranch{i.uses.front(), n, yes, no, {}};
    }
    void dispatch(machine::Block& head, Instruction& i, std::size_t index) {
        auto& f = result_.function;
        const auto& table = f.jump_tables[index];
        auto key = i.uses.front();
        const auto bits = key.mode.bits;
        if (table.base) {
            const auto origin = constant(word_bits_, table.base);
            key = calc(Op::Sub, key, origin);
        }
        key = extend(key, bits, false, word_bits_);
        std::vector<machine::BlockId> destinations;
        for (auto id : table.entries)
            if (std::ranges::find(destinations, id) == destinations.end()) destinations.push_back(id);
        if (table.bounded) {
            const auto limit = constant(word_bits_, table.entries.size());
            Instruction check;
            check.location = location_;
            branch({Geu, key, limit}, check);
            block_ = &native::checked_dispatch(f, head, table, destinations, std::move(check));
        }
        machine::SymbolOperand symbol;
        symbol.name = table_label(hir_, f, index);
        symbol.jump_table = static_cast<unsigned>(index);
        const auto table_base = temp();
        const bool relative = relative_tables(word_bits_, options_);
        // A relative entry still needs the complete table address.
        const bool low = !relative && options_.combine_addresses && options_.code_model == CodeModel::Small;
        if (low) define(Op::High, table_base, {}).operands.push_back(symbol);
        else symbol_address(table_base, symbol, {});
        const auto bytes = relative ? 4 : word_bits_ / 8;
        const auto address = has("zba") ? calc(bytes == 8 ? Op::Sh3add : Op::Sh2add, key, table_base) :
            calc(Op::Add, table_base, unary(Op::Slli, key, bytes == 8 ? 3 : 2));
        const auto value = temp();
        const auto at = low ? Address::low(address, std::move(symbol)) : Address::at(address);
        load_bytes(value, at, bytes, relative, false);
        const auto entry = relative ? calc(Op::Add, table_base, value) : value;
        i.uses = {entry};
        i.operands = {register_operand(entry)};
        for (auto id : destinations) i.operands.push_back(block_operand(id.value));
    }
    void complete() override {
        if (!options_.jump_tables) return;
        auto& f = result_.function;
        native::JumpTablePolicy policy;
        policy.goal = options_.optimize_for;
        policy.costs = table_costs(word_bits_, options_);
        policy.equality_branch = equality;
        if (policy.goal == OptimizationGoal::Speed) {
            policy.max_padded_entries_per_case = 2;
            // The mask can precede the ladder, or feed it through a
            // change of integer mode. Record bounds while still in SSA.
            std::vector<unsigned> bounds(f.virtual_registers.size(), ~0U);
            for (const auto& block : f.blocks) for (const auto& i : block.instructions) {
                if (i.defs.size() != 1 || i.defs.front().kind != machine::RegisterKind::Virtual) continue;
                auto& bound = bounds[i.defs.front().id];
                if (i.opcode == Op::Lbu) bound = 255;
                if (i.opcode == Op::Andi) {
                    const auto mask = std::get<machine::ImmediateOperand>(i.operands.back()).value;
                    if (mask <= 2047) bound = static_cast<unsigned>(mask);
                }
                if ((native::plain_copy(i) || (i.opcode == Op::Addiw &&
                     !std::get<machine::ImmediateOperand>(i.operands.back()).value)) &&
                    i.uses.size() == 1 && i.uses.front().kind == machine::RegisterKind::Virtual)
                    bound = bounds[i.uses.front().id];
            }
            policy.selector_maximum = [bounds = std::move(bounds)](const auto&, auto key) -> std::optional<std::uint64_t> {
                if (key.kind == machine::RegisterKind::Virtual && key.id < bounds.size() && bounds[key.id] != ~0U)
                    return bounds[key.id];
                return {};
            };
        }
        policy.is_phi = [](const auto& i) { return i.opcode == Op::Phi; };
        policy.is_addressable = [&](auto id) {
            return std::ranges::any_of(f.labels, [&](const auto& l) { return l.block == id; });
        };
        if (!hir_.function(source_->source).naked) {
            (void)native::eliminate_dead_definitions(f, {}, true);
            (void)native::form_jump_tables(f, policy);
        }
        const auto count = f.blocks.size();
        for (std::size_t at = 0; at < count; ++at) {
            auto& block = f.blocks[at];
            if (block.instructions.empty()) continue;
            const auto test = equality(block);
            const auto table = native::jump_table_index(block.instructions.back());
            if (!test && !table) continue;
            auto i = std::move(block.instructions.back());
            block.instructions.pop_back();
            block_ = &block;
            location_ = i.location;
            site_ = i.inline_site;
            if (table) dispatch(block, i, *table);
            else {
                const auto a = word(test->bits()) ? test->selector :
                    extend(test->selector, test->bits(), false, word_bits_);
                const auto b = test->value ? constant(word(test->bits()) ? 32 : word_bits_, test->value) : zero();
                i.operands[1] = register_operand(a);
                i.operands[2] = register_operand(b);
                i.uses = {a};
                if (test->value) i.uses.push_back(b);
            }
            emit(std::move(i));
        }
        block_ = nullptr;
    }
    void branch_on_label(Register destination, std::uint32_t block, Instruction& i) override {
        const auto label = temp();
        block_address(label, block);
        branch({Eq, destination, label}, i);
    }
    void boolean(Register to, Condition c) {
        auto [test, a, b] = c;
        if (test == Eq || test == Ne) {
            if (!is_zero_register(b)) a = calc(Op::Xor, a, b);
            if (test == Eq) define(Op::Sltiu, to, {a}, {1});
            else define(Op::Sltu, to, {zero(), a});
        } else {
            const bool invert = test == Ge || test == Geu;
            const auto result = invert ? temp() : to;
            define(test == Lt || test == Ge ? Op::Slt : Op::Sltu, result, {a,b});
            if (invert) define(Op::Xori, to, {result}, {1});
        }
    }
    void choose(Id id, std::initializer_list<Choice> choices) override {
        const auto test = condition(id);
        const bool direct = has("zicond") && (test.test == Eq || test.test == Ne) && is_zero_register(test.right);
        const auto bit = direct ? test.left : temp();
        if (!direct) boolean(bit, test);
        std::optional<Register> mask;
        for (const auto& c : choices) {
            auto yes = c.truth, no = c.falsity;
            if (direct && test.test == Eq) std::swap(yes, no);
            if (floating_register(c.to)) {
                define(Op::FloatSelect, c.to, {bit, yes, no});
                continue;
            }
            if (has("zicond")) {
                if (is_zero_register(no)) define(Op::CzeroEqz, c.to, {yes, bit});
                else if (is_zero_register(yes)) define(Op::CzeroNez, c.to, {no, bit});
                else {
                    const auto a = calc(Op::CzeroEqz, yes, bit);
                    const auto b = calc(Op::CzeroNez, no, bit);
                    define(Op::Or, c.to, {a, b});
                }
                continue;
            }
            if (!mask) mask = calc(Op::Sub, zero(), bit);
            const auto delta = calc(Op::Xor, c.truth, c.falsity);
            const auto selected = calc(Op::And, delta, *mask);
            define(Op::Xor, c.to, {selected, c.falsity});
        }
    }

    void symbol_address(Register to, machine::SymbolOperand symbol, std::optional<std::uint64_t> fixed) override {
        if (fixed) return constant(to, *fixed + static_cast<std::uint64_t>(symbol.addend));
        if (native::reaches_through_got(hir_, options_, symbol) &&
            (!symbol.object || hir_.object(*symbol.object).visibility == hir::SymbolVisibility::Default) &&
            (!symbol.function || hir_.function(*symbol.function).visibility == hir::SymbolVisibility::Default)) {
            const auto offset = symbol.addend;
            symbol.addend = 0;
            const auto base = offset ? temp() : to;
            auto& i = define(Op::GotAddress, base, {});
            i.operands.push_back(std::move(symbol));
            i.may_load = true;
            if (offset) copy(to, address_register(Address::at(base, offset)));
            return;
        }
        define(Op::Address, to, {}).operands.push_back(std::move(symbol));
    }
    void block_address(Register to, std::uint32_t block) override {
        define(Op::Address, to, {}).operands.push_back(block_operand(block));
    }
    bool calls_through_register(const hir::Function& f) const override { return f.fixed_address.has_value(); }
    void thread_local_address(Register to, hir::ObjectId id) override {
        const auto& obj = hir_.object(id);
        const auto model = native::elf_tls_model(obj, options_);
        if (native::uses_tls_descriptor(model)) {
            const auto result = native::hard_register(10, word_bits_);
            auto& i = define(Op::DescriptorTLS, result, {});
            i.operands.push_back(machine::SymbolOperand{obj.link_symbol, 0, false, id});
            i.may_load = i.has_side_effects = true;
            // The resolver links through t0 and returns a TP offset.
            i.clobbers = {native::hard_register(5, word_bits_), native::hard_register(11, word_bits_)};
            define(Op::Add, to, {result, native::hard_register(4, word_bits_)});
            return;
        }
        auto& i = define(model == native::TlsModel::LocalExec ? Op::LocalTLS : Op::InitialTLS, to, {});
        i.uses.push_back(native::hard_register(4, word_bits_));
        i.operands.push_back(machine::SymbolOperand{obj.link_symbol, 0, false, id});
    }
    Address object_address(hir::ObjectId id, std::int64_t offset, unsigned) override {
        const auto& obj = hir_.object(id);
        const auto r = temp();
        if (obj.is_thread_local) {
            thread_local_address(r, id);
            return Address::at(r, offset);
        }
        machine::SymbolOperand symbol{obj.link_symbol, offset, false, id};
        if (!obj.fixed_address && options_.combine_addresses && !options_.position_independent &&
            options_.code_model == CodeModel::Small) {
            define(Op::High, r, {}).operands.push_back(symbol);
            return Address::low(r, std::move(symbol));
        }
        symbol_address(r, std::move(symbol), obj.fixed_address);
        return Address::at(r);
    }
    Register address_register(const Address& a) override {
        if (a.kind == Address::Kind::Slot) return slot_address(a.slot, static_cast<int>(a.offset));
        if (a.kind == Address::Kind::Indexed) return calc(Op::Add, a.base, a.index);
        if (a.kind == Address::Kind::Symbol) {
            const auto r = temp();
            define(Op::Low, r, {a.base}).operands.push_back(a.symbol);
            return r;
        }
        if (!a.offset) return a.base;
        if (fits(a.offset)) return unary(Op::Addi, a.base, static_cast<std::uint64_t>(a.offset));
        const auto n = constant(word_bits_, static_cast<std::uint64_t>(a.offset));
        return calc(Op::Add, a.base, n);
    }
    Address advanced(const Address& a, std::int64_t delta, unsigned) override {
        if (a.kind == Address::Kind::Slot) return Address::in_slot(a.slot, a.offset + delta);
        if (a.kind == Address::Kind::Indexed || a.kind == Address::Kind::Symbol)
            return Address::at(address_register(a), delta);
        return Address::at(a.base, a.offset + delta);
    }
    Address address_of(Id id, unsigned) override {
        const auto& v = value(through_casts(id));
        if (frame_address(v)) return Address::in_slot({v.slot->value});
        return Address::at(reg(id));
    }
    Address indexed_address(Id base_id, Id index, std::uint64_t size, unsigned bytes) override {
        const auto sign = is_signed_integer(hir_, value(index).type);
        if (auto n = constant_of(index)) {
            const auto shift = 64 - bits_of(index);
            const auto offset = sign ? static_cast<std::uint64_t>(std::int64_t(*n << shift) >> shift) : *n;
            const auto displacement = offset * size;
            return field_address(base_id, word_bits_ == 64 ? std::int64_t(displacement) : std::int32_t(displacement),
                                 bytes, 2047);
        }
        const auto address = reg(base_id);
        if (has("zba") && word_bits_ == 64 && std::has_single_bit(size) && size <= 8) {
            const auto& v = value(index);
            const bool widened = v.kind == K::Cast && v.cast == mir::CastOperation::ZeroExtend;
            const auto input = widened ? v.operands.front() : index;
            if ((widened || !sign) && bits_of(input) == 32) {
                const auto op = size == 1 ? Op::Adduw : size == 2 ? Op::Sh1adduw :
                                size == 4 ? Op::Sh2adduw : Op::Sh3adduw;
                return Address::at(calc(op, reg(input), address));
            }
        }
        auto offset = promoted(index, sign);
        if (std::has_single_bit(size)) {
            if (has("zba") && size >= 2 && size <= 8)
                return Address::at(calc(size == 2 ? Op::Sh1add : size == 4 ? Op::Sh2add : Op::Sh3add, offset, address));
            if (size > 1) offset = unary(Op::Slli, offset, static_cast<unsigned>(std::countr_zero(size)));
        } else if (has("zmmul")) {
            const auto scale = constant(word_bits_, size);
            offset = calc(Op::Mul, offset, scale);
        } else {
            auto sum = zero();
            for (; size; size &= size - 1) {
                const auto term = unary(Op::Slli, offset, static_cast<unsigned>(std::countr_zero(size)));
                sum = calc(Op::Add, sum, term);
            }
            offset = sum;
        }
        return Address::at(calc(Op::Add, address, offset));
    }
    void append_address(Instruction& i, Address a) {
        if (a.kind == Address::Kind::Slot) {
            i.operands.emplace_back(machine::StackSlotOperand{a.slot, static_cast<int>(a.offset), {word_bits_}});
            return;
        }
        if (a.kind == Address::Kind::Indexed || !fits(a.offset)) a = Address::at(address_register(a));
        i.uses.push_back(a.base);
        i.operands.push_back(register_operand(a.base));
        if (a.kind == Address::Kind::Symbol) i.operands.push_back(a.symbol);
        else i.operands.push_back(immediate_operand(static_cast<std::uint64_t>(a.offset), true));
    }
    // load_bytes and store split unaligned floating accesses themselves.
    bool floating_piece(const ValuePiece& piece, unsigned) const override {
        return FunctionSelector::floating_piece(piece, 16);
    }
    void load_bytes(Register to, const Address& a, unsigned bytes, bool sign, bool vol, unsigned alignment = 16) override {
        if (alignment < bytes) {
            if (floating_register(to) && bytes * 8 > word_bits_) {
                const auto low = load_piece(a, 32, alignment, vol);
                const auto high = load_piece(advanced(a, 4, 4), 32, alignment, vol);
                return join_pair(to, low, high);
            }
            const auto raw = load_piece(a, bytes * 8, alignment, vol);
            if (floating_register(to)) return move(to, raw);
            if (word(to.mode.bits) && bytes == 4) copy(to, raw);
            else copy(to, extend(raw, bytes * 8, sign, word_bits_));
            return;
        }
        auto i = target(floating_register(to) ? fp_access(true, bytes) :
                        access(true, bytes, sign || bytes == word_bits_ / 8 || (bytes == 4 && word(to.mode.bits))));
        i.defs = {to};
        i.may_load = true;
        i.has_side_effects = vol;
        append_address(i, a);
        emit(std::move(i));
    }
    void store(Register data, const Address& a, unsigned bytes, unsigned alignment = 16, bool vol = false) override {
        if (alignment < bytes) {
            const auto parts = split_bits(data);
            const auto bits = bytes * 8 / static_cast<unsigned>(parts.size());
            for (unsigned i = 0; i < parts.size(); ++i)
                store_piece(parts[i], advanced(a, i * bits / 8, bits / 8), bits, alignment, vol);
            return;
        }
        auto i = target(floating_register(data) ? fp_access(false, bytes) : access(false, bytes));
        i.uses = {data};
        i.operands = {register_operand(data)};
        i.may_store = true;
        i.has_side_effects = vol;
        append_address(i, a);
        emit(std::move(i));
    }
    void load(const V& v, Register to, const Address& a, unsigned bytes) override {
        load_bytes(to, a, bytes, is_signed_integer(hir_, v.type), v.is_volatile_access, access_alignment(v, v.type));
    }
    void store_value(const V& v, Id data, const Address& a) override {
        store(reg(data), a, (bits_of(data) + 7) / 8, access_alignment(v, value(data).type), v.is_volatile_access);
    }
    Instruction word_load(Register to, machine::StackSlotOperand from) const override {
        auto i = target(word_bits_ == 64 ? Op::Ld : Op::Lw);
        i.defs = {to};
        i.operands = {from};
        i.may_load = true;
        return i;
    }
    std::optional<machine::TargetOpcodeId> variadic_save(std::uint32_t, unsigned bits, SourceLocation) override {
        return machine_opcode(access(false, bits / 8));
    }
    unsigned copy_unit() const override { return word_bits_ / 8; }
    unsigned assumed_alignment(unsigned a) const override { return std::max(a, 1U); }
    void fill_copy_loop(const Instruction& i, machine::Block& before, machine::Block& loop, machine::BlockId done) override {
        indexed_copy_loop(i, before, loop, done, Op::Addi, {}, {}, Ne);
    }

    void rotate(Register to, Register a, Register b, unsigned bits, bool left) {
        const bool word = bits == 32 && word_bits_ == 64;
        if (has("zbb") && bits >= 32) {
            define(left ? (word ? Op::Rolw : Op::Rol) : (word ? Op::Rorw : Op::Ror), to, {a,b});
            return;
        }
        if (bits >= 32) {
            const auto neg = calc(Op::Sub, zero(), b);
            const auto up = calc(word ? Op::Sllw : Op::Sll, a, left ? b : neg);
            const auto down = calc(word ? Op::Srlw : Op::Srl, a, left ? neg : b);
            define(Op::Or, to, {up, down});
            return;
        }
        a = extend(a, bits, false, word_bits_);
        const auto neg = calc(Op::Sub, zero(), b);
        const auto l = unary(Op::Andi, left ? b : neg, bits - 1);
        const auto r = unary(Op::Andi, left ? neg : b, bits - 1);
        const auto up = calc(Op::Sll, a, l);
        const auto down = calc(Op::Srl, a, r);
        define(Op::Or, to, {up, down});
    }

    Register magnitude(Register value, Register sign) {
        const auto flipped = calc(Op::Xor, value, sign);
        return calc(Op::Sub, flipped, sign);
    }
    void divide(Register to, Register a, Register b, bool sign, bool remainder) {
        auto mask = zero();
        if (sign) {
            const auto x = unary(Op::Srai, a, word_bits_ - 1);
            const auto y = unary(Op::Srai, b, word_bits_ - 1);
            a = magnitude(a, x);
            b = magnitude(b, y);
            mask = remainder ? x : calc(Op::Xor, x, y);
        }
        const auto q = temp();
        const auto r = temp();
        auto& i = define(Op::SoftDivide, q, {a,b});
        i.defs.push_back(r);
        i.defs.push_back(temp());
        i.defs.push_back(temp());
        const auto result = remainder ? r : q;
        copy(to, sign ? magnitude(result, mask) : result);
    }
    void binary(const V& v) {
        const auto op = v.binary;
        const auto to = reg(v.id);
        if (mir::is_comparison(op)) return boolean(to, comparison(v));
        const auto [left, right] = ordered_operands(v);
        auto a = reg(left);
        auto b = reg(right);
        const auto bits = bits_of(v.id);
        const bool w = word(bits);
        const auto c = constant_of(right);
        if (c) {
            const auto n = op == B::Subtract ? -*c : *c;
            const auto s = bits <= 32 ? std::int32_t(n) : std::int64_t(n);
            if (fits(s)) {
                const auto value = static_cast<std::uint64_t>(s);
                if (op == B::Add || op == B::Subtract) {
                    define(w ? Op::Addiw : Op::Addi, to, {a}, {value});
                    return;
                }
                if (op == B::BitAnd || op == B::BitOr || op == B::BitXor) {
                    define(op == B::BitAnd ? Op::Andi : op == B::BitOr ? Op::Ori : Op::Xori, to, {a}, {value});
                    return;
                }
            }
            if (has("zbs") && (op == B::BitAnd || op == B::BitOr || op == B::BitXor)) {
                const auto mask = (op == B::BitAnd ? ~n : n) & (UINT64_MAX >> (64 - bits));
                if (std::has_single_bit(mask) && !(w && mask == 0x80000000U)) {
                    define(op == B::BitAnd ? Op::Bclri : op == B::BitOr ? Op::Bseti : Op::Binvi, to,
                           {a}, {static_cast<unsigned>(std::countr_zero(mask))});
                    return;
                }
            }
        }
        switch (op) {
        case B::Add: case B::Subtract:
            define(op == B::Add ? (w ? Op::Addw : Op::Add) : (w ? Op::Subw : Op::Sub), to, {a,b}); return;
        case B::BitAnd: case B::BitOr: case B::BitXor: bitwise(op, to, a, b); return;
        case B::Multiply:
            if (has("zmmul")) define(w ? Op::Mulw : Op::Mul, to, {a,b});
            else {
                const auto product = w ? temp() : to;
                auto& i = define(Op::SoftMultiply, product, {a,b});
                for (unsigned j = 0; j < 3; ++j) i.defs.push_back(temp());
                if (w) copy(to, product);
            }
            return;
        case B::SignedMultiplyHigh: case B::UnsignedMultiplyHigh: {
            const bool sign = op == B::SignedMultiplyHigh;
            if (bits == word_bits_) define(sign ? Op::Mulh : Op::Mulhu, to, {a,b});
            else {
                a = promoted(left, sign);
                b = promoted(right, sign);
                const auto product = calc(Op::Mul, a, b);
                define(w ? Op::Srai : Op::Srli, to, {product}, {bits});
            }
            return;
        }
        case B::SignedDivide: case B::SignedRemainder: case B::UnsignedDivide: case B::UnsignedRemainder: {
            const bool sign = op == B::SignedDivide || op == B::SignedRemainder;
            if (w && has("m")) {
                define(op == B::SignedDivide ? Op::Divw : op == B::UnsignedDivide ? Op::Divuw :
                       op == B::SignedRemainder ? Op::Remw : Op::Remuw, to, {a,b});
                return;
            }
            a = promoted(left, sign);
            b = promoted(right, sign);
            if (!has("m")) return divide(to, a, b, sign, op == B::SignedRemainder || op == B::UnsignedRemainder);
            define(op == B::SignedDivide ? Op::Div : op == B::UnsignedDivide ? Op::Divu :
                   op == B::SignedRemainder ? Op::Rem : Op::Remu, to, {a,b});
            return;
        }
        case B::ShiftLeft: case B::ShiftRightLogical: case B::ShiftRightArithmetic: {
            if (op != B::ShiftLeft && !w) a = promoted(left, op == B::ShiftRightArithmetic);
            if (c) return shift(op, to, a, static_cast<unsigned>(*c % bits));
            if (bits < 32) b = unary(Op::Andi, b, bits - 1);
            define(op == B::ShiftLeft ? (w ? Op::Sllw : Op::Sll) :
                   op == B::ShiftRightLogical ? (w ? Op::Srlw : Op::Srl) : (w ? Op::Sraw : Op::Sra), to, {a,b});
            return;
        }
        case B::RotateLeft: case B::RotateRight: return rotate(to, a, b, bits, op == B::RotateLeft);
        default: unsupported(v.location, "this binary operation");
        }
    }

    void clz(Register to, Register a, unsigned bits) {
        if (has("zbb") && bits >= 32) {
            define(bits < word_bits_ ? Op::Clzw : Op::Clz, to, {a});
            return;
        }
        a = extend(a, bits, false, word_bits_);
        auto n = constant(word_bits_, bits);
        for (unsigned step = bits / 2; step; step /= 2) {
            const auto hi = unary(Op::Srli, a, step);
            const auto nonzero = calc(Op::Sltu, zero(), hi);
            const auto count = unary(Op::Slli, nonzero, static_cast<unsigned>(std::countr_zero(step)));
            n = calc(Op::Sub, n, count);
            a = calc(Op::Srl, a, count);
        }
        define(Op::Sub, to, {n,a});
    }
    void bswap(Register to, Register a, unsigned bits) {
        if (has("zbb")) {
            if (bits == word_bits_) define(Op::Rev8, to, {a});
            else {
                const auto reversed = compute(Op::Rev8, word_bits_, {a});
                define(word(bits) ? Op::Srai : Op::Srli, to, {reversed}, {word_bits_ - bits});
            }
            return;
        }
        auto result = zero();
        for (unsigned i = 0; i < bits; i += 8) {
            const auto low = i ? unary(Op::Srli, a, i) : a;
            auto byte = unary(Op::Andi, low, 255);
            if (i + 8 < bits) byte = unary(Op::Slli, byte, bits - 8 - i);
            result = calc(Op::Or, result, byte);
        }
        copy(to, result);
    }
    void floating_binary(const V& v) {
        const auto left = v.operands[0], right = v.operands[1];
        const auto to = reg(v.id);
        auto a = reg(left), b = reg(right);
        const bool s = a.mode.bits == 32;
        if (mir::is_comparison(v.binary)) {
            auto op = v.binary;
            if (op == B::SignedGreater || op == B::SignedGreaterEqual) {
                std::swap(a, b);
                op = mir::swapped_comparison(op);
            }
            if (op == B::NotEqual) {
                const auto equal = calc(s ? Op::FeqS : Op::FeqD, a, b);
                define(Op::Xori, to, {equal}, {1});
                return;
            }
            define(op == B::Equal ? (s ? Op::FeqS : Op::FeqD) : op == B::SignedLess ?
                   (s ? Op::FltS : Op::FltD) : (s ? Op::FleS : Op::FleD), to, {a, b});
            return;
        }
        for (const auto id : {left, right}) {
            if (!absorbed(id)) continue;
            const auto& product = value(id);
            const auto op = v.binary == B::Add ? (s ? Op::FmaddS : Op::FmaddD) :
                            id == left ? (s ? Op::FmsubS : Op::FmsubD) : (s ? Op::FnmsubS : Op::FnmsubD);
            define(op, to, {reg(product.operands[0]), reg(product.operands[1]), id == left ? b : a});
            return;
        }
        switch (v.binary) {
        case B::Add: define(s ? Op::FaddS : Op::FaddD, to, {a, b}); return;
        case B::Subtract: define(s ? Op::FsubS : Op::FsubD, to, {a, b}); return;
        case B::Multiply: define(s ? Op::FmulS : Op::FmulD, to, {a, b}); return;
        case B::SignedDivide: define(s ? Op::FdivS : Op::FdivD, to, {a, b}); return;
        default: unsupported(v.location, "this floating-point operation");
        }
    }
    void floating_cast(const V& v) {
        using C = mir::CastOperation;
        const auto id = v.operands.front();
        const auto to = reg(v.id), from = reg(id);
        if (v.cast == C::Reinterpret) return move(to, from);
        if (v.cast == C::FloatExtend || v.cast == C::FloatTruncate) {
            define(v.cast == C::FloatExtend ? Op::FcvtDS : Op::FcvtSD, to, {from});
            return;
        }
        if (floating_register(to)) {
            const bool sign = v.cast == C::SignedIntegerToFloat;
            const bool s = to.mode.bits == 32;
            const auto input = extend(from, bits_of(id), sign, 32);
            const auto op = bits_of(id) == 64 ?
                (sign ? (s ? Op::FcvtSL : Op::FcvtDL) : (s ? Op::FcvtSLu : Op::FcvtDLu)) :
                (sign ? (s ? Op::FcvtSW : Op::FcvtDW) : (s ? Op::FcvtSWu : Op::FcvtDWu));
            define(op, to, {input});
        } else {
            const bool sign = v.cast == C::FloatToSignedInteger;
            const bool s = from.mode.bits == 32;
            const auto op = to.mode.bits == 64 ?
                (sign ? (s ? Op::FcvtLS : Op::FcvtLD) : (s ? Op::FcvtLuS : Op::FcvtLuD)) :
                (sign ? (s ? Op::FcvtWS : Op::FcvtWD) : (s ? Op::FcvtWuS : Op::FcvtWuD));
            define(op, to, {from});
        }
    }
    void floating_intrinsic(const V& v) {
        using I = mir::IntrinsicOperation;
        const auto to = reg(v.id), x = reg(v.operands[0]);
        const bool s = to.mode.bits == 32;
        if (v.intrinsic == I::Sqrt) {
            define(s ? Op::FsqrtS : Op::FsqrtD, to, {x});
            return;
        }
        if (v.intrinsic == I::Fabs) {
            define(s ? Op::FsgnjxS : Op::FsgnjxD, to, {x, x});
            return;
        }
        const auto y = reg(v.operands[1]);
        if (v.intrinsic == I::Copysign) {
            define(s ? Op::FsgnjS : Op::FsgnjD, to, {x, y});
            return;
        }
        const bool minimum = v.intrinsic == I::Fmin;
        if (options_.finite_math_only && !options_.signed_zeros) {
            define(minimum ? (s ? Op::FminS : Op::FminD) : (s ? Op::FmaxS : Op::FmaxD), to, {x, y});
            return;
        }
        // Choose y for an unordered x or a strict improvement. Ties
        // (including opposite zeros) keep the first operand's bits.
        const auto kind = compute(s ? Op::FclassS : Op::FclassD, word_bits_, {x});
        const auto nan = unary(Op::Srli, kind, 8);
        const auto better = calc(s ? Op::FltS : Op::FltD, minimum ? y : x, minimum ? x : y);
        const auto take = calc(Op::Or, nan, better);
        define(Op::FloatSelect, to, {take, y, x});
    }
    void lower_operation(const V& v) override {
        using C = mir::CastOperation;
        using I = mir::IntrinsicOperation;
        switch (v.kind) {
        case K::IndexedAddress: {
            const auto a = indexed_address(v.operands[0], v.operands[1], element_size(v), 1);
            copy(reg(v.id), address_register(a));
            return;
        }
        case K::Cast: {
            const auto id = v.operands.front();
            const auto to = reg(v.id);
            if (floating_register(to) || floating_register(reg(id))) return floating_cast(v);
            if (v.cast == C::SignExtend || v.cast == C::ZeroExtend)
                copy(to, extend(reg(id), bits_of(id), v.cast == C::SignExtend, bits_of(v.id)));
            else copy(to, reg(id));
            return;
        }
        case K::Unary: {
            const auto a = reg(v.operands.front());
            const auto to = reg(v.id);
            if (floating_register(a)) {
                const bool s = a.mode.bits == 32;
                if (v.unary == mir::UnaryOperation::Negate) define(s ? Op::FsgnjnS : Op::FsgnjnD, to, {a, a});
                else {
                    const auto z = new_floating(a.mode.bits);
                    floating_constant(z, 0);
                    define(s ? Op::FeqS : Op::FeqD, to, {a, z});
                }
                return;
            }
            if (v.unary == mir::UnaryOperation::Negate) define(word(to.mode.bits) ? Op::Subw : Op::Sub, to, {zero(),a});
            else if (v.unary == mir::UnaryOperation::IsZero) boolean(to, comparison(v));
            else define(Op::Xori, to, {a}, {UINT64_MAX});
            return;
        }
        case K::Binary:
            if (lives_in_floating(value(v.operands.front()).type)) return floating_binary(v);
            return binary(v);
        case K::Select: return choose(v.operands[0], {{reg(v.id), reg(v.operands[1]), reg(v.operands[2])}});
        case K::Intrinsic:
            switch (v.intrinsic) {
            case I::Trap: case I::Unreachable: case I::Assume: return;
            case I::MachineNop: emit(target(Op::Nop)).has_side_effects = true; return;
            case I::Expect: return copy(reg(v.id), reg(v.operands[0]));
            case I::Sqrt: case I::Fabs: case I::Copysign: case I::Fmin: case I::Fmax:
                return floating_intrinsic(v);
            case I::Clz: return clz(reg(v.id), reg(v.operands[0]), bits_of(v.operands[0]));
            case I::Bswap: return bswap(reg(v.id), reg(v.operands[0]), bits_of(v.operands[0]));
            default: return unsupported(v.location, "this intrinsic");
            }
        default: unsupported(v.location, "this operation");
        }
    }
};

} // namespace

std::optional<native::SelectedFunction> select(const mir::ManagedFunction& function, const hir::Module& module,
                                               const Subtarget& cpu, const CompilerOptions& options, Diagnostics& d) {
    return Selector(module, cpu, options, d, facts(module.address_bits, cpu.has_feature("e"))).select(function);
}

} // namespace cross::riscv
