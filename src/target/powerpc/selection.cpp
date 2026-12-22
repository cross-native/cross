// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/selection.hpp"

#include "middle/mir_analysis.hpp"
#include "middle/mir_transform.hpp"
#include "target/powerpc/machine.hpp"

#include <algorithm>
#include <bit>

namespace cross::powerpc {
namespace {

using machine::Register;
using native::Address;
using native::block_operand;
using native::immediate_operand;
using native::register_operand;
using B = mir::BinaryOperation;
using V = mir::ManagedValue;

enum Condition : unsigned { Lt, Gt, Eq, So, Ge, Le, Ne };

unsigned condition(B operation) {
    switch (operation) {
    case B::Equal: return Eq;
    case B::NotEqual: return Ne;
    case B::SignedLess: case B::UnsignedLess: return Lt;
    case B::SignedGreater: case B::UnsignedGreater: return Gt;
    case B::SignedLessEqual: case B::UnsignedLessEqual: return Le;
    default: return Ge;
    }
}

class Selector final : public native::FunctionSelector {
public:
    Selector(const hir::Module& module, const Subtarget& subtarget, const CompilerOptions& options, Diagnostics& diagnostics)
        : FunctionSelector(module, subtarget, options, diagnostics, target_facts()) {}

private:
    using FunctionSelector::constant;

    native::RegisterFile register_file(const AbiEntry& abi) const override {
        return allocation_register_file(subtarget_, options_, abi);
    }
    bool lives_in_floating(hir::TypeId) const override { return false; }
    bool lives_in_pair(hir::TypeId type) const override {
        return native::interfaces::is_general_scalar(hir_, type) && type_bits(hir_, type) == 64;
    }
    std::string_view unsupported_type(hir::TypeId type) const override {
        if (is_void(hir_, type) || native::interfaces::is_aggregate(hir_, type) ||
            (native::interfaces::is_general_scalar(hir_, type) && type_bits(hir_, type) <= 64)) return {};
        return "this scalar or vector type";
    }
    void prepare(const hir::Function&) override {
        count_uses();
        find_fused_comparisons();
    }
    bool absorbed(mir::ValueId id) const override { return fused_.contains(id.value); }
    bool compared_type(hir::TypeId type) const override { return !lives_in_pair(type); }
    void move(Register to, Register from) override { copy(to, from); }
    void constant(Register to, std::uint64_t bits) override {
        define(Opcode::MovImmediate, to, {}, {static_cast<std::uint32_t>(bits)});
    }
    void floating_constant(Register, std::uint64_t) override { unsupported(location_, "floating constants"); }
    void join_pair(Register, Register, Register) override { unsupported(location_, "floating register pairs"); }
    void split_pair(Register, Register, Register) override { unsupported(location_, "floating register pairs"); }
    std::optional<Register> vector_piece(Register, const ValuePiece&) override { return {}; }
    void compose_vector(Register, const std::vector<std::pair<Register, const ValuePiece*>>&) override {
        unsupported(location_, "vector values");
    }
    void vector_memory(mir::ValueId, Address, bool, unsigned, bool) override { unsupported(location_, "vector values"); }
    void lower_atomic(const V& item) override { unsupported(item.location, "atomic operations"); }

    // PowerPC numbers the most significant bit zero.
    void rotate(Register to, Register from, unsigned count, unsigned begin, unsigned end) {
        define(Opcode::Rlwinm, to, {from}, {count & 31, begin, end});
    }
    Register low_bits(Register from, unsigned kept, unsigned) override {
        if (kept >= 32) return from;
        const auto to = new_register(32);
        rotate(to, from, 0, 32 - kept, 31);
        return to;
    }
    void shift(B op, Register to, Register from, unsigned n) override {
        n &= 31;
        if (op == B::ShiftLeft) rotate(to, from, n, 0, 31 - n);
        else if (op == B::ShiftRightLogical) rotate(to, from, 32 - n, n, 31);
        else define(Opcode::Srawi, to, {from}, {n}).clobbers = {hard(ca)};
    }
    void bitwise(B op, Register to, Register a, Register b) override {
        define(op == B::BitAnd ? Opcode::And : op == B::BitOr ? Opcode::Or : Opcode::Xor, to, {a, b});
    }
    Register extend(Register from, unsigned bits, bool sign, unsigned width = 32) override {
        if (bits >= width) return from;
        if (!sign) return low_bits(from, bits, width);
        if (bits == 8 || bits == 16) return compute(bits == 8 ? Opcode::Extsb : Opcode::Extsh, width, {from});
        const auto upper = shift_left(from, 32 - bits, 32);
        const auto to = new_register(width);
        shift(B::ShiftRightArithmetic, to, upper, 32 - bits);
        return to;
    }
    Register extend_field(Register from, unsigned bits, bool sign, unsigned width) override {
        return extend(from, bits, sign, width);
    }
    Register promoted(mir::ValueId id, bool sign) { return extend(reg(id), bits_of(id), sign); }

    // Addresses are a base and one low half, displacement or index.
    Register high(const machine::Operand& symbol) {
        auto insn = target(Opcode::Lis);
        const auto base = new_register(32);
        insn.defs = {base};
        insn.operands = {symbol};
        emit(std::move(insn));
        return base;
    }
    void absolute(Register to, const machine::Operand& symbol) {
        const auto base = high(symbol);
        define(Opcode::Addi, to, {base}).operands.push_back(symbol);
    }
    void symbol_address(Register to, machine::SymbolOperand symbol, std::optional<std::uint64_t> fixed) override {
        if (fixed) constant(to, *fixed + static_cast<std::uint64_t>(symbol.addend));
        else absolute(to, symbol);
    }
    void block_address(Register to, std::uint32_t block) override { absolute(to, block_operand(block)); }
    bool calls_through_register(const hir::Function& callee) const override {
        return callee.fixed_address || options_.code_model == CodeModel::Large;
    }
    void thread_local_address(Register, hir::ObjectId) override { unsupported(location_, "thread-local objects"); }
    Address object_address(hir::ObjectId id, std::int64_t offset, unsigned) override {
        const auto& object = hir_.object(id);
        if (object.is_thread_local) unsupported(location_, "thread-local objects");
        if (object.fixed_address) return Address::at(constant(32, *object.fixed_address + static_cast<std::uint64_t>(offset)));
        machine::SymbolOperand symbol{object.link_symbol, offset, false, id};
        return Address::low(high(symbol), symbol);
    }
    Address advanced(const Address& address, std::int64_t delta, unsigned) override {
        if (!delta) return address;
        if (address.kind == Address::Kind::Slot) return Address::in_slot(address.slot, address.offset + delta);
        auto base = address.base;
        if (address.kind == Address::Kind::Base) delta += address.offset;
        else base = address_register(address);
        if (fits(delta)) return Address::at(base, delta);
        return Address::indexed(base, constant(32, static_cast<std::uint32_t>(delta)), 0);
    }
    Register address_register(const Address& a) override {
        if (a.kind == Address::Kind::Slot) return slot_address(a.slot, static_cast<std::int32_t>(a.offset));
        if (a.kind == Address::Kind::Indexed) return compute(Opcode::Add, 32, {a.base, a.index});
        if (a.kind == Address::Kind::Symbol) {
            const auto to = new_register(32);
            define(Opcode::Addi, to, {a.base}).operands.push_back(a.symbol);
            return to;
        }
        if (!a.offset) return a.base;
        if (fits(a.offset)) return compute(Opcode::Addi, 32, {a.base}, {static_cast<std::uint64_t>(a.offset)});
        const auto offset = constant(32, static_cast<std::uint32_t>(a.offset));
        return compute(Opcode::Add, 32, {a.base, offset});
    }
    Address address_of(mir::ValueId id, unsigned bytes) override {
        const auto& item = value(through_casts(id));
        if (item.kind == mir::ValueKind::SlotAddress) return Address::in_slot({item.slot->value});
        if (options_.combine_addresses) {
            if (const auto path = mir::object_offset(*source_, hir_, subtarget_, id, uses_))
                return object_address(path->object, path->bytes, bytes);
            if (item.kind == mir::ValueKind::IndexedAddress)
                return indexed_address(item.operands[0], item.operands[1], element_size(item), bytes);
        }
        return Address::at(reg(id));
    }
    Address indexed_address(mir::ValueId base, mir::ValueId index, std::uint64_t size, unsigned bytes) override {
        if (const auto n = constant_of(index))
            return advanced(Address::at(reg(base)), static_cast<std::int32_t>(*n * size), bytes);
        auto offset = promoted(index, is_signed_integer(hir_, value(index).type));
        if (size != 1) {
            if (std::has_single_bit(size)) offset = shift_left(offset, static_cast<unsigned>(std::countr_zero(size)), 32);
            else {
                const auto scale = constant(32, size);
                offset = compute(Opcode::Mullw, 32, {offset, scale});
            }
        }
        return Address::indexed(reg(base), offset, 0);
    }
    void append_address(Instruction& insn, const Address& a) {
        if (a.kind == Address::Kind::Slot) {
            insn.operands.push_back(machine::StackSlotOperand{a.slot, static_cast<std::int32_t>(a.offset), machine::i32});
            return;
        }
        if (a.kind == Address::Kind::Base && !fits(a.offset)) {
            append_address(insn, Address::indexed(a.base, constant(32, static_cast<std::uint32_t>(a.offset)), 0));
            return;
        }
        insn.uses.push_back(a.base);
        insn.operands.push_back(register_operand(a.base));
        if (a.kind == Address::Kind::Indexed) {
            insn.uses.push_back(a.index);
            insn.operands.push_back(register_operand(a.index));
        } else if (a.kind == Address::Kind::Symbol) insn.operands.push_back(a.symbol);
        else insn.operands.push_back(immediate_operand(static_cast<std::uint64_t>(a.offset), true));
    }
    void load_bytes(Register to, const Address& a, unsigned bytes, bool sign, bool vol) override {
        auto insn = target(sign && bytes == 2 ? Opcode::Lha : access(true, floating_register(to), bytes));
        const auto data = sign && bytes == 1 ? new_register(32) : to;
        insn.defs = {data};
        insn.may_load = true;
        insn.has_side_effects = vol;
        append_address(insn, a);
        emit(std::move(insn));
        if (data != to) define(Opcode::Extsb, to, {data});
    }
    void store(Register data, const Address& a, unsigned bytes, unsigned = 16, bool vol = false) override {
        auto insn = target(access(false, floating_register(data), bytes));
        insn.uses = {data};
        insn.operands = {register_operand(data)};
        insn.may_store = true;
        insn.has_side_effects = vol;
        append_address(insn, a);
        emit(std::move(insn));
    }
    void load(const V& item, Register to, const Address& a, unsigned bytes) override {
        load_bytes(to, a, bytes, false, item.is_volatile_access);
    }
    void store_value(const V& item, mir::ValueId data, const Address& a) override {
        store(reg(data), a, (bits_of(data) + 7) / 8, 1, item.is_volatile_access);
    }
    Instruction word_load(Register to, machine::StackSlotOperand from) const override {
        auto insn = target(Opcode::Lwz);
        insn.defs = {to};
        insn.operands = {from};
        insn.may_load = true;
        return insn;
    }
    std::optional<machine::TargetOpcodeId> variadic_save(std::uint32_t unit, unsigned bits, SourceLocation) override {
        return access(false, floating(unit), bits / 8);
    }
    unsigned copy_unit() const override { return 4; }
    unsigned assumed_alignment(unsigned) const override { return 4; }
    void fill_copy_loop(const Instruction& item, machine::Block& before, machine::Block& loop,
                        machine::BlockId done) override {
        const auto bytes = static_cast<unsigned>(std::get<machine::ImmediateOperand>(item.operands[0]).value);
        const auto count = std::get<machine::ImmediateOperand>(item.operands[1]).value;
        const auto current = new_register(32);
        const auto next = new_register(32);
        block_ = &before;
        const auto first = constant(32, 0);
        const auto end = constant(32, count * bytes);
        jump(loop.id);
        block_ = &loop;
        phi(current, before.id, first, loop.id, next);
        const auto data = new_register(32);
        load_bytes(data, Address::indexed(item.uses[1], current, 0), bytes, false, false);
        store(data, Address::indexed(item.uses[0], current, 0), bytes);
        define(Opcode::Addi, next, {current}, {bytes});
        define(Opcode::Cmpw, cr(), {next, end});
        branch(Ne, loop.id, done);
    }

    unsigned compare(const V& item) {
        const auto op = item.binary;
        const bool sign = op == B::SignedLess || op == B::SignedLessEqual ||
                          op == B::SignedGreater || op == B::SignedGreaterEqual;
        const auto a = promoted(item.operands[0], sign);
        if (op == B::Equal || op == B::NotEqual) {
            const auto n = constant_of(item.operands[1]);
            if (n && fits(static_cast<std::int32_t>(*n))) {
                define(Opcode::Cmpwi, cr(), {a}, {static_cast<std::uint64_t>(static_cast<std::int32_t>(*n))});
                return condition(op);
            }
        }
        const auto b = promoted(item.operands[1], sign);
        define(sign ? Opcode::Cmpw : Opcode::Cmplw, cr(), {a, b});
        return condition(op);
    }
    unsigned set_flags(mir::ValueId id) {
        if (fused_.contains(id.value)) return compare(value(id));
        const auto test = promoted(id, false);
        define(Opcode::Cmpwi, cr(), {test}, {0});
        return Ne;
    }
    void branch_on(mir::ValueId id, Instruction& insn) override {
        insn.operands = {immediate_operand(set_flags(id))};
        insn.uses = {cr()};
    }
    void branch_on_label(Register destination, std::uint32_t block, Instruction& insn) override {
        const auto address = new_register(32);
        block_address(address, block);
        define(Opcode::Cmpw, cr(), {destination, address});
        insn.operands = {immediate_operand(Eq)};
        insn.uses = {cr()};
    }
    void is_zero(Register to, Register from, bool invert) {
        const auto zeros = compute(Opcode::Cntlzw, 32, {from});
        const auto result = invert ? new_register(32) : to;
        shift(B::ShiftRightLogical, result, zeros, 5);
        if (invert) define(Opcode::Xori, to, {result}, {1});
    }
    void boolean(Register to, const V& item) {
        const auto op = item.binary;
        if (op == B::Equal || op == B::NotEqual) {
            const auto a = reg(item.operands[0]);
            const auto b = reg(item.operands[1]);
            const auto difference = compute(Opcode::Xor, 32, {a, b});
            is_zero(to, low_bits(difference, bits_of(item.operands[0]), 32), op == B::NotEqual);
            return;
        }
        if (op == B::SignedLess && constant_of(item.operands[1]) == 0) {
            shift(B::ShiftRightLogical, to, promoted(item.operands[0], true), 31);
            return;
        }
        const auto test = compare(item);
        const auto bits = compute(Opcode::Mfcr, 32, {cr()});
        const auto result = test & 4 ? new_register(32) : to;
        rotate(result, bits, (test & 3) + 1, 31, 31);
        if (test & 4) define(Opcode::Xori, to, {result}, {1});
    }
    void lower_binary(const V& item) {
        const auto op = item.binary;
        const auto to = reg(item.id);
        if (mir::is_comparison(op)) return boolean(to, item);
        const auto left = item.operands[0], right = item.operands[1];
        auto a = reg(left);
        auto b = reg(right);
        switch (op) {
        case B::Add: define(Opcode::Add, to, {a, b}); return;
        case B::Subtract: define(Opcode::Sub, to, {a, b}); return;
        case B::Multiply: define(Opcode::Mullw, to, {a, b}); return;
        case B::SignedMultiplyHigh: case B::UnsignedMultiplyHigh:
            define(op == B::SignedMultiplyHigh ? Opcode::Mulhw : Opcode::Mulhwu, to, {a, b});
            return;
        case B::SignedDivide: case B::UnsignedDivide: case B::SignedRemainder: case B::UnsignedRemainder: {
            const bool sign = op == B::SignedDivide || op == B::SignedRemainder;
            const bool rem = op == B::SignedRemainder || op == B::UnsignedRemainder;
            a = promoted(left, sign);
            b = promoted(right, sign);
            const auto q = rem ? new_register(32) : to;
            define(sign ? Opcode::Divw : Opcode::Divwu, q, {a, b});
            if (rem) {
                const auto product = compute(Opcode::Mullw, 32, {q, b});
                define(Opcode::Sub, to, {a, product});
            }
            return;
        }
        case B::BitAnd: case B::BitOr: case B::BitXor: bitwise(op, to, a, b); return;
        case B::ShiftLeft: case B::ShiftRightLogical: case B::ShiftRightArithmetic:
            if (op != B::ShiftLeft) a = promoted(left, op == B::ShiftRightArithmetic);
            if (const auto n = constant_of(right)) shift(op, to, a, static_cast<unsigned>(*n));
            else if (op == B::ShiftRightArithmetic) define(Opcode::Sraw, to, {a, b}).clobbers = {hard(ca)};
            else define(op == B::ShiftLeft ? Opcode::Slw : Opcode::Srw, to, {a, b});
            return;
        case B::RotateLeft: case B::RotateRight:
            if (const auto n = constant_of(right)) rotate(to, a, static_cast<unsigned>(op == B::RotateLeft ? *n : -*n), 0, 31);
            else {
                if (op == B::RotateRight) b = compute(Opcode::Neg, 32, {b});
                define(Opcode::Rlwnm, to, {a, b}, {0, 31});
            }
            return;
        default: unsupported(item.location, "this binary operation");
        }
    }
    void lower_operation(const V& item) override {
        using K = mir::ValueKind;
        using I = mir::IntrinsicOperation;
        using C = mir::CastOperation;
        switch (item.kind) {
        case K::IndexedAddress: {
            const auto address = indexed_address(item.operands[0], item.operands[1], element_size(item), 1);
            copy(reg(item.id), address_register(address));
            return;
        }
        case K::Unary: {
            const auto id = item.operands[0];
            if (item.unary == mir::UnaryOperation::IsZero) is_zero(reg(item.id), promoted(id, false), false);
            else define(item.unary == mir::UnaryOperation::Negate ? Opcode::Neg : Opcode::Not, reg(item.id), {reg(id)});
            return;
        }
        case K::Binary: lower_binary(item); return;
        case K::Cast: {
            const auto id = item.operands[0];
            if (item.cast == C::SignExtend || item.cast == C::ZeroExtend)
                copy(reg(item.id), promoted(id, item.cast == C::SignExtend));
            else move(reg(item.id), reg(id));
            return;
        }
        case K::Select: choose(item.operands[0], {{reg(item.id), reg(item.operands[1]), reg(item.operands[2])}}); return;
        case K::Intrinsic:
            switch (item.intrinsic) {
            case I::Assume: case I::Unreachable: return;
            case I::Expect: copy(reg(item.id), reg(item.operands[0])); return;
            case I::Clz: define(Opcode::Cntlzw, reg(item.id), {reg(item.operands[0])}); return;
            case I::MachineNop: case I::Trap: {
                auto insn = target(item.intrinsic == I::Trap ? Opcode::Trap : Opcode::Nop);
                insn.has_side_effects = true;
                emit(std::move(insn));
                return;
            }
            default: unsupported(item.location, "this intrinsic"); return;
            }
        default: unsupported(item.location, "this operation");
        }
    }

    void jump(machine::BlockId to) {
        Instruction insn;
        insn.kind = machine::InstructionKind::Branch;
        insn.operands = {block_operand(to.value)};
        emit(std::move(insn));
    }
    void branch(unsigned test, machine::BlockId yes, machine::BlockId no) {
        Instruction insn;
        insn.kind = machine::InstructionKind::ConditionalBranch;
        insn.uses = {cr()};
        insn.operands = {immediate_operand(test), block_operand(yes.value), block_operand(no.value)};
        emit(std::move(insn));
    }
    void phi(Register to, machine::BlockId yes, Register a, machine::BlockId no, Register b) {
        auto insn = target(Opcode::Phi);
        insn.defs = {to};
        insn.uses = {a, b};
        insn.operands = {block_operand(yes.value), register_operand(a), block_operand(no.value), register_operand(b)};
        emit(std::move(insn));
    }
    void choose(mir::ValueId id, std::initializer_list<Choice> choices) override {
        auto& code = block_->instructions;
        // Adjacent choices can share a test unless one consumes another's result.
        bool share = !code.empty() && code.back().opcode == Opcode::Select &&
                     std::get<machine::ImmediateOperand>(code.back().operands[1]).value == id.value;
        if (share) for (const auto& part : choices) {
            for (const auto def : code.back().defs) if (def == part.truth || def == part.falsity) share = false;
        }
        if (!share) {
            const auto test = set_flags(id);
            auto insn = target(Opcode::Select);
            insn.operands = {immediate_operand(test), immediate_operand(id.value)};
            insn.uses = {cr()};
            emit(std::move(insn));
        }
        for (const auto& part : choices) {
            code.back().defs.push_back(part.to);
            code.back().uses.push_back(part.truth);
            code.back().uses.push_back(part.falsity);
        }
    }
    void expand_choices() {
        auto& f = result_.function;
        for (std::size_t index = 0; index < f.blocks.size(); ++index) {
            auto& before = f.blocks[index];
            auto& code = before.instructions;
            auto it = std::ranges::find(code, Opcode::Select, &Instruction::opcode);
            if (it == code.end()) continue;
            auto item = std::move(*it);
            location_ = item.location;
            site_ = item.inline_site;
            machine::Block other, done;
            other.id = {static_cast<unsigned>(f.blocks.size())};
            done.id = {other.id.value + 1};
            for (auto* b : {&other, &done}) {
                b->location = location_;
                b->reachable = before.reachable;
                b->origins = before.origins;
            }
            done.successors = std::move(before.successors);
            for (auto id : done.successors) {
                auto& next = f.blocks[id.value];
                std::ranges::replace(next.predecessors, before.id, done.id);
                for (auto& insn : next.instructions) if (insn.opcode == Opcode::Phi) {
                    for (auto& operand : insn.operands) {
                        auto* edge = std::get_if<machine::BlockOperand>(&operand);
                        if (edge && edge->target == before.id) edge->target = done.id;
                    }
                }
            }
            before.successors = {done.id, other.id};
            other.predecessors = {before.id};
            other.successors = {done.id};
            done.predecessors = {before.id, other.id};
            block_ = &done;
            for (std::size_t i = 0; i < item.defs.size(); ++i)
                phi(item.defs[i], before.id, item.uses[1 + i * 2], other.id, item.uses[2 + i * 2]);
            done.instructions.insert(done.instructions.end(), std::make_move_iterator(it + 1),
                                     std::make_move_iterator(code.end()));
            code.erase(it, code.end());
            block_ = &before;
            const auto test = std::get<machine::ImmediateOperand>(item.operands[0]).value;
            branch(static_cast<unsigned>(test), done.id, other.id);
            block_ = &other;
            jump(done.id);
            f.layout.insert(std::ranges::find(f.layout, before.id) + 1, {other.id, done.id});
            f.blocks.push_back(std::move(other));
            f.blocks.push_back(std::move(done));
        }
        block_ = nullptr;
    }
    void complete() override {
        expand_choices();
        using K = machine::InstructionKind;
        for (auto& block : result_.function.blocks) {
            auto& code = block.instructions;
            for (std::size_t i = 0; i < code.size(); ++i) {
                auto& insn = code[i];
                if (insn.kind != K::Call && insn.kind != K::IndirectBranch) continue;
                if (!std::holds_alternative<machine::RegisterOperand>(insn.operands.front())) continue;
                auto set = target(Opcode::Mtctr);
                set.location = insn.location;
                set.defs = {hard(ctr)};
                set.uses = {insn.uses[0]};
                set.operands = {insn.operands[0]};
                insn.uses[0] = hard(ctr);
                insn.operands[0] = register_operand(hard(ctr));
                insn.constraints.clear();
                code.insert(code.begin() + static_cast<std::ptrdiff_t>(i), std::move(set));
                ++i;
            }
        }
    }
};

} // namespace

std::optional<SelectedFunction> select_function(const mir::ManagedFunction& function, const hir::Module& module,
                                                const Subtarget& subtarget, const CompilerOptions& options,
                                                Diagnostics& diagnostics) {
    return Selector(module, subtarget, options, diagnostics).select(function);
}

} // namespace cross::powerpc
