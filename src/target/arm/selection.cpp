// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/machine.hpp"
#include "target/operand_encoders.hpp"
#include "middle/mir_permutation.hpp"
#include "backend/native/symbols.hpp"
#include "middle/mir_carry.hpp"
#include "backend/native/tls.hpp"

#include <algorithm>
#include <bit>
#include <map>

namespace cross::arm {
namespace {

using native::Address;
using native::immediate_operand;
using native::register_operand;
using machine::Register;
using B = mir::BinaryOperation;
using V = mir::ManagedValue;

unsigned condition(B op) {
    switch (op) {
    case B::Equal: return Eq;
    case B::NotEqual: return Ne;
    case B::SignedLess: return Lt;
    case B::SignedLessEqual: return Le;
    case B::SignedGreater: return Gt;
    case B::SignedGreaterEqual: return Ge;
    case B::UnsignedLess: return Cc;
    case B::UnsignedLessEqual: return Ls;
    case B::UnsignedGreater: return Hi;
    default: return Cs;
    }
}

class Selector final : public native::FunctionSelector {
public:
    Selector(const hir::Module& module, const Subtarget& cpu, const CompilerOptions& options, Diagnostics& diagnostics)
        : FunctionSelector(module, cpu, options, diagnostics, facts()) {}

private:
    const Encoding encoding{subtarget_};
    bool compact_thumb() const {
        return encoding.thumb &&
            (options_.optimize_for == OptimizationGoal::Size || options_.optimize_for == OptimizationGoal::MinimumSize);
    }
    using FunctionSelector::constant;
    // T16 stores only low registers. A spill of the incoming link must
    // store a moved copy, so that move cannot be folded into the store.
    void complete() override {
        if (!encoding.t16) return;
        for (auto& capture : captures_) {
            const auto from = capture.uses.front();
            if (from.id < 8) continue;
            capture.kind = machine::InstructionKind::Target;
            capture.opcode = Op::Mov;
            capture.operands = {native::register_operand(from)};
        }
    }
    native::RegisterFile register_file(const AbiEntry& abi) const override {
        return arm::register_file(subtarget_, options_, abi);
    }
    bool lives_in_floating(hir::TypeId type) const override {
        return encoding.vfp(subtarget_) && is_floating(hir_, type);
    }
    bool lives_in_pair(hir::TypeId type) const override {
        return type_bits(hir_, type) == 64 && (native::interfaces::is_general_scalar(hir_, type) ||
               (is_floating(hir_, type) && !lives_in_floating(type)));
    }
    std::string_view unsupported_type(hir::TypeId type) const override {
        if (is_void(hir_, type) || vector(type) || native::interfaces::is_aggregate(hir_, type) ||
            native::interfaces::is_general_scalar(hir_, type) || wide_integer(type) ||
            (is_floating(hir_, type) && (type_bits(hir_, type) == 32 || type_bits(hir_, type) == 64))) return {};
        return "this scalar or vector type";
    }
    bool arm_products{};
    void prepare(const hir::Function& entity) override {
        arm_products = encoding.interwork_product(subtarget_) && !entity.naked &&
            !register_reserved(subtarget_.target(), options_, subtarget_.abi_info(), "r12");
        count_uses();
        if (!entity.naked && options_.machine_combine && options_.optimize_for == OptimizationGoal::Speed)
            carry_steps_ = mir::recognize_carry_steps(*source_, hir_, subtarget_,
                [](const Subtarget&, unsigned width, bool) { return width == 32; },
                [](const auto&, const auto&, const auto&) { return false; });
        if (!vector_parts_.empty() && options_.machine_combine) {
            find_long_products();
            if (accesses_) find_structures();
        }
        find_fused_comparisons(true);
        if (!entity.naked) find_extending_loads();
    }
    bool absorbed(mir::ValueId id) const override { return fused_.contains(id.value) || structure_members_.contains(id.value); }
    bool compared_type(hir::TypeId type) const override { return !vector(type); }

    void constant(Register to, std::uint64_t n) override {
        const auto bits = static_cast<std::uint32_t>(n);
        if (encoding.modified(bits)) define(Op::Mov, to, {}, {bits});
        else if (!encoding.t16 && encoding.modified(~bits)) define(Op::Mvn, to, {}, {~bits});
        else define(Op::Literal, to, {}, {bits});
    }
    void move(Register to, Register from) override {
        if (floating_register(to) != floating_register(from)) define(Op::Vmov, to, {from});
        else copy(to, from);
    }
    void floating_constant(Register to, std::uint64_t bits) override {
        const bool speed = options_.optimize_for == OptimizationGoal::Speed;
        if (!encoding.t16 && floating_register(to) && (to.mode.bits == 32 || !Encoding::single_only(subtarget_))) {
            // A VFP immediate uses no core register or literal word.
            const double n = to.mode.bits == 32 ? std::bit_cast<float>(static_cast<unsigned>(bits)) :
                                                  std::bit_cast<double>(bits);
            if (subtarget_.has_feature("vfpv3-d16") && encoders::fp8(n)) {
                define(Op::Vcopy, to, {}, {bits});
                return;
            }
        }
        // Keep constants out of the core register bank. A single VLDR
        // reaches both words of a double and needs no VMOV across the banks.
        if (!encoding.t16 && floating_register(to) && bits &&
            (speed || (compact_thumb() && (to.mode.bits == 32 ? !encoding.modified(static_cast<unsigned>(bits))
                                                              : !Encoding::single_only(subtarget_))))) {
            define(Op::Vliteral, to, {}, {bits});
            return;
        }
        const auto lo = constant(32, bits);
        if (to.mode.bits == 32) move(to, lo);
        else join_pair(to, lo, constant(32, bits >> 32));
    }
    void join_pair(Register to, Register lo, Register hi) override { define(Op::Vmov, to, {lo, hi}); }
    void split_pair(Register lo, Register hi, Register from) override {
        define(Op::Vmov, lo, {from}).defs.push_back(hi);
    }
    std::optional<Register> vector_piece(Register from, const ValuePiece& piece) override {
        if (piece.value_bits != 32 || piece.value_bit_offset >= 64) return {};
        return split_bits(from)[piece.value_bit_offset / 32];
    }
    bool vector_core_words() const override { return true; }
    std::vector<Register> split_vector_words(Register from) override {
        std::vector<Register> words;
        for (unsigned i = 0; i < from.mode.bits; i += 32) words.push_back(new_register(32));
        auto& inst = define(Op::Vmov, words[0], {from});
        for (unsigned i = 1; i < words.size(); ++i) inst.defs.push_back(words[i]);
        return words;
    }
    void compose_vector(Register to, const std::vector<std::pair<Register, const ValuePiece*>>& pieces) override {
        if (pieces.size() == 1 && pieces.front().second->value_bits == 64) move(to, pieces.front().first);
        else if (pieces.size() == 2 && to.mode.bits == 64)
            join_pair(to, pieces[0].first, pieces[1].first);
        else if (pieces.size() == 4 && to.mode.bits == 128)
            define(Op::Vmov, to, {pieces[0].first, pieces[1].first, pieces[2].first, pieces[3].first});
        else unsupported(location_, "vector arguments");
    }
    bool vector(hir::TypeId type) const { return native::interfaces::is_vector(hir_, type); }
    bool create_special_registers(const V& item) override {
        if (!vector(item.type)) return false;
        vector_parts_[item.id.value] = {new_floating(bits_of(item.id))};
        return true;
    }
    Register simd(mir::ValueId id) const { return vector_parts_.at(id.value).front(); }
    void simd_memory(Register data, const Address& a, bool read, unsigned alignment, bool vol) {
        // A structure load with 8-bit elements has no alignment requirement.
        // The ordinary D transfer can absorb an aligned displacement.
        if (data.mode.bits == 64 && alignment >= 4 && a.kind != Address::Kind::Indexed &&
            encoding.displacement(Op::Vldr, a.offset)) {
            if (read) load_bytes(data, a, 8, false, vol, alignment);
            else store(data, a, 8, alignment, vol);
            return;
        }
        const auto base = address_register(a);
        auto i = target(read ? Op::Nload : Op::Nstore);
        if (read) i.defs.push_back(data);
        else i.uses.push_back(data);
        i.uses.push_back(base);
        i.operands = {register_operand(base)};
        i.may_load = read;
        i.may_store = !read;
        i.has_side_effects = vol;
        i.may_be_unaligned = alignment < data.mode.bits / 8U;
        emit(std::move(i));
    }
    void vector_memory(mir::ValueId id, Address a, bool read, unsigned alignment, bool vol) override {
        simd_memory(simd(id), a, read, alignment, vol);
    }
    void insert_lane(Register to, Register from, Register scalar, unsigned bits, unsigned lane) {
        auto& op = define(Op::Ninsert, to, {from, scalar}, {bits, lane});
        op.ties.push_back({0, 0});
        // The upper bank has no S names. The scalar copy may need IP.
        if (bits == 32 && floating_register(scalar)) op.clobbers = {hard(ip)};
    }
    void vector_lane(const V& item, bool insert) {
        const auto id = item.operands[0], index = item.operands[1];
        const auto input = simd(id);
        const auto element = *hir_.type(value(id).type).element;
        const auto bits = type_bits(hir_, element);
        const auto x = insert ? item.operands[2] : item.id;
        const auto lane = constant_of(index);
        if (!lane) {
            // NEON only encodes a constant lane. A variable index visits
            // exactly one scalar in a private copy, in memory order.
            const auto slot = temporary_slot(input.mode.bits / 8, 8, "$lane", item.location);
            const auto base = slot_address(slot, 0);
            simd_memory(input, Address::at(base), false, 8, false);
            auto at = Address::indexed(base, promoted(index, false), unsigned(std::countr_zero(bits / 8U)));
            if (is_floating(hir_, element)) at = Address::at(address_register(at));
            if (bits == 64 && !is_floating(hir_, element)) {
                const auto word = address_register(at);
                const auto [lo, hi] = wide_.at(x.value);
                if (insert) {
                    store(lo, Address::at(word), 4, 4, false);
                    store(hi, Address::at(word, 4), 4, 4, false);
                } else {
                    load_bytes(lo, Address::at(word), 4, false, false);
                    load_bytes(hi, Address::at(word, 4), 4, false, false);
                }
            } else if (insert) store(reg(x), at, bits / 8, bits / 8, false);
            else load_bytes(reg(x), at, bits / 8, is_signed_integer(hir_, element), false);
            if (insert) simd_memory(simd(item.id), Address::at(base), true, 8, false);
            return;
        }
        const auto n = unsigned(*lane % hir_.type(value(id).type).lanes);
        if (bits == 64 && !is_floating(hir_, element)) {
            const auto [lo, hi] = wide_.at(x.value);
            if (insert) {
                const auto tmp = new_floating(128);
                insert_lane(tmp, input, lo, 32, 2 * n);
                insert_lane(simd(item.id), tmp, hi, 32, 2 * n + 1);
            } else {
                define(Op::Nextract, lo, {input}, {32, 2 * n, 0});
                define(Op::Nextract, hi, {input}, {32, 2 * n + 1, 0});
            }
        } else if (insert) insert_lane(simd(item.id), input, reg(x), bits, n);
        else {
            auto& op = define(Op::Nextract, reg(x), {input}, {bits, n, is_signed_integer(hir_, element)});
            if (bits == 32 && is_floating(hir_, element)) op.clobbers = {hard(ip)};
        }
    }
    Register byte_pairs(const V& item) {
        using I = mir::IntrinsicOperation;
        auto data = simd(item.operands[0]);
        if (item.intrinsic == I::ByteDistanceSum)
            data = compute_floating(Op::Nudiff, 128, {data, simd(item.operands[1])}, {8});
        if (item.intrinsic == I::EqualByteCount) {
            data = compute_floating(Op::Neq, 128, {data, simd(item.operands[1])}, {8});
            data = compute_floating(Op::Nneg, 128, {data}, {8});
        }
        return compute_floating(Op::Npaddl, 128, {data}, {8});
    }
    // A widening multiply consumes one D of each operand. A splat of
    // a small constant can be made directly at the narrow width, at
    // its original definition (usually outside the loop).
    struct LongProduct {
        Register left, right;
        bool sign, high;
    };
    std::map<unsigned, LongProduct> products_;
    std::map<unsigned, Register> narrow_splats_;

    void find_long_products() {
        using K = mir::ValueKind;
        using I = mir::IntrinsicOperation;
        for (const auto& item : source_->values) {
            if (item.kind != K::Binary || item.binary != B::Multiply ||
                !vector_parts_.contains(item.id.value) || simd(item.id).mode.bits != 128) continue;
            const auto bits = type_bits(hir_, *hir_.type(item.type).element);
            if (bits < 16 || bits > 64) continue;
            for (unsigned n : {0U, 1U}) {
                const auto& x = value(item.operands[n]);
                const auto& y = value(item.operands[1 - n]);
                const bool cast = x.kind == K::Cast && (x.cast == mir::CastOperation::SignExtend ||
                                                       x.cast == mir::CastOperation::ZeroExtend);
                const bool split = x.kind == K::Intrinsic &&
                    (x.intrinsic == I::SignExtendLow || x.intrinsic == I::SignExtendHigh ||
                     x.intrinsic == I::ZeroExtendLow || x.intrinsic == I::ZeroExtendHigh);
                if (!cast && !split) continue;
                const bool sign = cast ? x.cast == mir::CastOperation::SignExtend :
                    x.intrinsic == I::SignExtendLow || x.intrinsic == I::SignExtendHigh;
                const bool high = split && (x.intrinsic == I::SignExtendHigh || x.intrinsic == I::ZeroExtendHigh);
                const auto src = x.operands.front();
                if (!vector_parts_.contains(src.value) ||
                    type_bits(hir_, *hir_.type(value(src).type).element) * 2 != bits) continue;
                Register rhs;
                if (y.kind == x.kind && (cast ? x.cast == y.cast : x.intrinsic == y.intrinsic)) {
                    if (!vector_parts_.contains(y.operands[0].value) ||
                        value(y.operands[0]).type != value(src).type) continue;
                    rhs = simd(y.operands[0]);
                } else if (y.kind == K::Splat && bits <= 32) {
                    const auto c = constant_of(y.operands[0]);
                    if (!c || *c >= (1U << (bits / 2 - sign))) continue;
                    auto& d = narrow_splats_[y.id.value];
                    if (!d.mode.bits) d = new_floating(64);
                    rhs = d;
                } else continue;
                products_.emplace(item.id.value, LongProduct{simd(src), rhs, sign, high});
                break;
            }
        }
    }
    void popcount(Register to, Register input, unsigned bits) {
        for (unsigned n = 8; n <= bits; n *= 2) {
            const auto dst = n == bits ? to : new_floating(to.mode.bits);
            if (n == 8) define(Op::Npop, dst, {input});
            else define(Op::Npaddl, dst, {input}, {n / 2});
            input = dst;
        }
    }
    void simd_binary(const V& item, Register to) {
        using K = mir::ValueKind;
        auto left = item.operands[0], right = item.operands[1];
        const auto element = *hir_.type(value(left).type).element;
        const auto bits = type_bits(hir_, element);
        const bool fp = is_floating(hir_, element);
        auto op = item.binary;
        if (op == B::SignedLess || op == B::UnsignedLess ||
            op == B::SignedLessEqual || op == B::UnsignedLessEqual) {
            std::swap(left, right);
            op = mir::swapped_comparison(op);
        }
        const auto a = simd(left);
        if (op == B::ShiftLeft || op == B::ShiftRightLogical || op == B::ShiftRightArithmetic) {
            const auto& count = value(right);
            const bool shl = op == B::ShiftLeft, sign = op == B::ShiftRightArithmetic;
            const auto amount = count.kind == K::Splat ? constant_of(count.operands[0]) : constant_of(right);
            if (amount && *amount < bits) {
                if (!*amount) copy(to, a);
                else define(shl ? Op::Nshl : sign ? Op::Nasr : Op::Nshr, to, {a}, {bits, *amount});
                return;
            }
            auto shift = vector(count.type) ? simd(right) :
                compute_floating(Op::Ndup, to.mode.bits, {reg(right)}, {bits});
            if (!shl) {
                if (bits == 64) {
                    auto zero = compute_floating(Op::Nzero, to.mode.bits, {}, {0});
                    shift = compute_floating(Op::Nsub, to.mode.bits, {zero, shift}, {64});
                } else shift = compute_floating(Op::Nneg, to.mode.bits, {shift}, {bits});
            }
            define(sign ? Op::Nashift : Op::Nshift, to, {a, shift}, {bits});
            return;
        }
        const auto b = simd(right);
        using I = mir::IntrinsicOperation;
        if (auto it = products_.find(item.id.value); it != products_.end()) {
            const auto& p = it->second;
            define(p.sign ? Op::Nsmull : Op::Numull, to, {p.left, p.right}, {bits / 2, p.high});
            return;
        }
        if (options_.machine_combine && !fp && op == B::Add) {
            for (unsigned i : {0U, 1U}) {
                const auto& sum = value(item.operands[i]);
                if (sum.kind != K::Intrinsic || uses_[sum.id.value] != 1 || block_of(sum.id) != block_of(item.id))
                    continue;
                // Stop a population count one widening short. VPADAL
                // can do the last pairwise sum and the accumulation.
                const bool count = sum.intrinsic == I::LanePopcount && bits >= 16;
                const bool sign = sum.intrinsic == I::SignedPairSum;
                const bool pair = sign || sum.intrinsic == I::UnsignedPairSum;
                if (!count && !pair && sum.intrinsic != I::ByteSum && sum.intrinsic != I::ByteDistanceSum &&
                    sum.intrinsic != I::EqualByteCount) continue;
                Register pairs;
                if (count) {
                    pairs = new_floating(to.mode.bits);
                    popcount(pairs, simd(sum.operands[0]), bits / 2);
                } else pairs = pair ? simd(sum.operands[0]) : byte_pairs(sum);
                define(sign ? Op::Nspadal : Op::Npadal, to, {i ? a : b, pairs}, {bits / 2})
                    .ties.push_back({0, 0});
                return;
            }
        }
        if (options_.machine_combine && bits <= 32 && (op == B::Add || (!fp && op == B::Subtract))) {
            for (unsigned i = op == B::Subtract ? 1U : 0U; i < 2; ++i) {
                const auto product = item.operands[i];
                const auto& mul = value(product);
                if (mul.kind != K::Binary || mul.binary != B::Multiply || uses_[product.value] != 1 ||
                    block_of(product) != block_of(item.id)) continue;
                if (auto it = products_.find(product.value); op == B::Add && it != products_.end()) {
                    const auto& p = it->second;
                    define(p.sign ? Op::Nsmlal : Op::Numlal, to, {i ? a : b, p.left, p.right}, {bits / 2, p.high})
                        .ties.push_back({0, 0});
                    return;
                }
                auto code = op == B::Subtract ? Op::Nmls : Op::Nmla;
                if (fp) code = subtarget_.has_feature("neon-vfpv4") && floating_contraction(options_) ?
                                    Op::Nfma : Op::Nfmla;
                define(code, to, {i ? a : b, simd(mul.operands[0]), simd(mul.operands[1])}, {bits})
                    .ties.push_back({0, 0});
                return;
            }
        }
        Op code{};
        switch (op) {
        case B::Add: code = fp ? Op::Nfadd : Op::Nadd; break;
        case B::Subtract: code = fp ? Op::Nfsub : Op::Nsub; break;
        case B::Multiply: code = fp ? Op::Nfmul : Op::Nmul; break;
        case B::BitAnd: define(Op::Nand, to, {a, b}); return;
        case B::BitOr: define(Op::Nor, to, {a, b}); return;
        case B::BitXor: define(Op::Nxor, to, {a, b}); return;
        case B::Equal: case B::NotEqual: code = fp ? Op::Nfeq : Op::Neq; break;
        case B::SignedGreater: code = fp ? Op::Nfgt : Op::Ngt; break;
        case B::SignedGreaterEqual: code = fp ? Op::Nfge : Op::Nge; break;
        case B::UnsignedGreater: code = Op::Nugt; break;
        case B::UnsignedGreaterEqual: code = Op::Nuge; break;
        default: return unsupported(item.location, "this packed binary operation");
        }
        if (op == B::NotEqual)
            define(Op::Nnot, to, {compute_floating(code, to.mode.bits, {a, b}, {bits})});
        else define(code, to, {a, b}, {bits});
    }
    // Both results of VZIP, VUZP and VTRN are available to later
    // permutations of the same two values in this block.
    using Transpose = std::tuple<unsigned, Op, unsigned, unsigned, unsigned>;
    std::map<Transpose, std::array<Register, 2>> transposes;
    void permutation(const V& item, Register to, unsigned bits) {
        const auto mask = mir::permutation_mask(item);
        const auto lanes = hir_.type(item.type).lanes;
        const auto plan = subtarget_.lane_permutation(
            {bits, is_floating(hir_, *hir_.type(item.type).element), {mask.data(), lanes}});
        if (!plan) return unsupported(item.location, "this vector permutation");
        const auto first = simd(item.operands[0]);
        std::vector<Register> values{first, item.operands.size() == 2 ? simd(item.operands[1]) : first};
        for (const auto& step : plan->steps) {
            const auto a = values[step.left], b = values[step.right];
            const auto op = target_.instruction_costs[step.instruction.value].name;
            const auto dst = &step == &plan->steps.back() ? to : new_floating(to.mode.bits);
            if (op.starts_with("vdup")) define(Op::Nlane, dst, {a}, {bits, step.immediate});
            else if (op.starts_with("vext")) define(Op::Next, dst, {a, b}, {step.immediate});
            else if (op.starts_with("vrev"))
                define(op.starts_with("vrev16") ? Op::Nrev16 : op.starts_with("vrev32") ? Op::Nrev32 : Op::Nrev64,
                       dst, {a}, {step.element_bits});
            else {
                const auto code = op.starts_with("vzip") ? Op::Nzip : op.starts_with("vuzp") ? Op::Nuzp : Op::Ntrn;
                const Transpose key{block_->id.value, code, a.id, b.id, step.element_bits};
                if (auto found = transposes.find(key); found != transposes.end()) {
                    copy(dst, found->second[step.immediate]);
                    values.push_back(dst);
                    continue;
                }
                const auto other = new_floating(to.mode.bits);
                auto& i = define(code, step.immediate ? other : dst, {a, b}, {step.element_bits});
                i.defs.push_back(step.immediate ? dst : other);
                i.ties = {{0, 0}, {1, 1}};
                transposes.emplace(key, std::array{i.defs[0], i.defs[1]});
            }
            values.push_back(dst);
        }
        if (plan->steps.empty()) copy(to, first);
    }
    struct Structure {
        mir::ValueId pointer;
        unsigned start, bits, element;
        bool store;
        std::vector<mir::ValueId> columns;
    };
    std::map<unsigned, Structure> structures_;
    std::unordered_set<unsigned> structure_members_;

    void find_structures() {
        using K = mir::ValueKind;
        std::optional<native::RegisterFile> file;
        std::vector<unsigned> palette[2];
        unsigned cursor[2]{};
        for (const auto& block : source_->blocks) {
            // Discover stores before matching the loads which feed
            // them. The load columns remain usable by a store.
            for (auto i = block.values.size(); i-- != 0;) {
                const auto& first = value(block.values[i]);
                const auto n = unsigned(first.rare->interleave);
                const bool store = first.kind == K::PointerStore;
                if (n < 2 || n > 4 || (!store && first.kind != K::PointerLoad)) continue;
                const auto id = store ? first.operands[1] : first.id;
                if (!vector_parts_.contains(id.value)) continue;
                const auto bits = bits_of(id);
                const auto lanes = unsigned(hir_.type(value(id).type).lanes);
                if ((bits != 64 && bits != 128) || !lanes || bits / lanes > 32) continue;
                auto group = match_interleave(std::span(block.values).subspan(i), lanes, bits / 8);
                if (!group) continue;
                // Constrain just the transfer. Copies coalesce when the
                // surrounding operations can use the same tuple.
                if (!file) file = register_file(*abi_);
                const unsigned q = bits == 128;
                if (palette[q].empty()) palette[q] = file->tuple_candidates(2 + q);
                const unsigned start = next_tuple(palette[q], cursor[q], n, bits / 32);
                if (!start) continue;
                const auto at = store ? group->rows.back() : group->rows.front();
                for (auto v : group->inner) structure_members_.insert(v.value);
                for (auto row : group->rows) if (row != at) structure_members_.insert(row.value);
                structures_.emplace(at.value, Structure{first.operands[0], start, bits, bits / lanes, store,
                                                         std::move(group->columns)});
            }
        }
    }

    void lower_structure(const Structure& group) {
        const auto base = address_register(address_of(group.pointer, group.bits / 8));
        const auto n = unsigned(group.columns.size());
        auto i = target(group.store ? Op::NstFields : Op::NldFields);
        i.operands = {register_operand(base), immediate_operand(group.element), immediate_operand(n)};
        i.may_store = group.store;
        i.may_load = !group.store;
        i.has_side_effects = true;
        i.uses = {base};
        const auto fixed = [&](unsigned k) { return native::hard_register(group.start + k * (group.bits / 32), group.bits); };
        for (unsigned k = 0; k < n; ++k) {
            if (group.store) {
                copy(fixed(k), simd(group.columns[k]));
                i.uses.push_back(fixed(k));
            } else i.defs.push_back(fixed(k));
        }
        if (n > 2 && group.bits == 128) {
            i.ties.push_back({static_cast<std::uint16_t>(i.defs.size()), 0});
            i.defs.push_back(new_register(32));
        }
        emit(std::move(i));
        if (!group.store)
            for (unsigned k = 0; k < n; ++k)
                if (group.columns[k] != mir::ValueId{}) copy(simd(group.columns[k]), fixed(k));
    }

    void lower_vector_parts(const V& item) override {
        if (auto it = structures_.find(item.id.value); it != structures_.end()) return lower_structure(it->second);
        using K = mir::ValueKind;
        if (lower_vector_transfer(item)) return;
        if (item.kind == K::ExtractElement || item.kind == K::InsertElement)
            return vector_lane(item, item.kind == K::InsertElement);
        using I = mir::IntrinsicOperation;
        if (item.kind == K::Intrinsic && item.intrinsic == I::PackMask) {
            // Keep four bits of each boolean byte, in memory order.
            const auto mask = compute_floating(Op::Nshrn, 64, {simd(item.operands[0])}, {4});
            const auto [lo, hi] = wide_.at(item.id.value);
            split_pair(lo, hi, mask);
            return;
        }
        if (!vector(item.type)) return unsupported(item.location, "this operation on vector lanes");
        const auto to = simd(item.id);
        const auto element = *hir_.type(item.type).element;
        const auto bits = type_bits(hir_, element);
        const auto input = [&](unsigned i) { return simd(item.operands[i]); };
        switch (item.kind) {
        case K::Undefined: emit(machine::implicit_def(to, item.location)); return;
        case K::Cast:
            if (item.cast == mir::CastOperation::ZeroExtend || item.cast == mir::CastOperation::SignExtend)
                define(item.cast == mir::CastOperation::SignExtend ? Op::Nsxtl : Op::Nuxtl, to, {input(0)}, {bits / 2, 0});
            else if (item.cast == mir::CastOperation::SignedIntegerToFloat) define(Op::Nsigned, to, {input(0)});
            else if (item.cast == mir::CastOperation::UnsignedIntegerToFloat) define(Op::Nunsigned, to, {input(0)});
            else if (item.cast == mir::CastOperation::FloatToSignedInteger) define(Op::NtoSigned, to, {input(0)});
            else if (item.cast == mir::CastOperation::FloatToUnsignedInteger) define(Op::NtoUnsigned, to, {input(0)});
            else copy(to, input(0));
            return;
        case K::Binary: return simd_binary(item, to);
        case K::Splat: {
            const auto arg = item.operands.front();
            if (auto it = narrow_splats_.find(item.id.value); it != narrow_splats_.end())
                define(Op::Ndup, it->second, {general(reg(arg))}, {bits / 2});
            if (constant_of(arg) == 0) define(Op::Nzero, to, {}, {0});
            else if (bits == 64 && is_floating(hir_, element)) {
                const auto blank = new_floating(128);
                emit(machine::implicit_def(blank, item.location));
                const auto first = new_floating(128);
                insert_lane(first, blank, reg(arg), 64, 0);
                insert_lane(to, first, reg(arg), 64, 1);
            } else if (bits == 64) {
                const auto [lo, hi] = wide_.at(arg.value);
                auto low = compute_floating(Op::Ndup, 128, {lo}, {32});
                const auto first = new_floating(128);
                insert_lane(first, low, hi, 32, 1);
                insert_lane(to, first, hi, 32, 3);
            } else define(Op::Ndup, to, {general(reg(arg))}, {bits});
            return;
        }
        case K::Unary: {
            const auto a = input(0);
            const auto fp = is_floating(hir_, *hir_.type(value(item.operands[0]).type).element);
            if (item.unary == mir::UnaryOperation::BitNot) define(Op::Nnot, to, {a});
            else if (item.unary == mir::UnaryOperation::IsZero)
                define(fp ? Op::Nfeq : Op::Neq, to, {a}, {bits, 0});
            else if (bits == 64) define(Op::Nsub, to, {compute_floating(Op::Nzero, 128, {}, {0}), a}, {64});
            else define(fp ? Op::Nfneg : Op::Nneg, to, {a}, {bits});
            return;
        }
        case K::Select: {
            const auto cond = item.operands[0];
            const auto& compare = value(cond);
            // VMIN and VMAX return a NaN of either input and order the zeros.
            const bool extremum = !is_floating(hir_, element) || (options_.finite_math_only && !options_.signed_zeros);
            if (vector(compare.type) && compare.kind == K::Binary && compare.binary >= B::SignedLess &&
                bits < 64 && extremum) {
                const auto x = compare.operands[0], y = compare.operands[1];
                const bool forward = x == item.operands[1] && y == item.operands[2];
                if (forward || (y == item.operands[1] && x == item.operands[2])) {
                    const auto op = forward ? compare.binary : mir::swapped_comparison(compare.binary);
                    const bool less = op == B::SignedLess || op == B::SignedLessEqual ||
                                      op == B::UnsignedLess || op == B::UnsignedLessEqual;
                    const auto code = is_floating(hir_, element) ? (less ? Op::Nfmin : Op::Nfmax) :
                                      op >= B::UnsignedLess ? (less ? Op::Numin : Op::Numax) :
                                                              (less ? Op::Nmin : Op::Nmax);
                    define(code, to, {input(1), input(2)}, {bits});
                    return;
                }
            }
            Register mask;
            if (vector(compare.type)) mask = input(0);
            else {
                auto test = new_register(32);
                boolean(test, flags(cond));
                auto all = compute(Op::Rsb, 32, {test}, {0});
                mask = compute_floating(Op::Ndup, to.mode.bits, {all}, {32});
            }
            define(Op::Nselect, to, {mask, input(1), input(2)}).ties.push_back({0, 0});
            return;
        }
        case K::Intrinsic:
            switch (item.intrinsic) {
            case I::Fabs: define(Op::Nabs, to, {input(0)}, {32}); return;
            case I::PermuteLanes: return permutation(item, to, bits);
            case I::LaneClz: define(Op::Nclz, to, {input(0)}, {bits}); return;
            case I::SignedFractionalMultiply: case I::SignedMultiplyHigh: case I::UnsignedMultiplyHigh: {
                // The fractional product wraps for MIN * MIN. VQDMULH
                // would saturate it. Keep both long products instead.
                const auto mul = item.intrinsic == I::UnsignedMultiplyHigh ? Op::Numull : Op::Nsmull;
                const auto shift = bits - (item.intrinsic == I::SignedFractionalMultiply);
                const auto low = compute_floating(mul, 128, {input(0), input(1)}, {bits, 0});
                const auto high = compute_floating(mul, 128, {input(0), input(1)}, {bits, 1});
                define(Op::NshiftNarrow, to, {low, high}, {2 * bits, shift});
                return;
            }
            case I::LanePopcount: return popcount(to, input(0), bits);
            case I::SignExtendLow: case I::SignExtendHigh: case I::ZeroExtendLow: case I::ZeroExtendHigh: {
                const bool sign = item.intrinsic == I::SignExtendLow || item.intrinsic == I::SignExtendHigh;
                const bool high = item.intrinsic == I::SignExtendHigh || item.intrinsic == I::ZeroExtendHigh;
                define(sign ? Op::Nsxtl : Op::Nuxtl, to, {input(0)}, {bits / 2, high});
                return;
            }
            case I::SignedPairSum: case I::UnsignedPairSum:
                define(item.intrinsic == I::SignedPairSum ? Op::Nspaddl : Op::Npaddl, to, {input(0)}, {bits / 2});
                return;
            case I::TruncateLanes: case I::SaturateSigned: case I::SaturateUnsigned: case I::SaturateSignedToUnsigned: {
                const auto op = item.intrinsic == I::TruncateLanes ? Op::Nxtn :
                                item.intrinsic == I::SaturateSigned ? Op::Nsqxtn :
                                item.intrinsic == I::SaturateUnsigned ? Op::Nuqxtn : Op::Nsqxtun;
                define(op, to, {input(0), input(1)}, {2 * bits});
                return;
            }
            case I::ShiftNarrow: case I::RoundShiftNarrow:
                define(item.intrinsic == I::ShiftNarrow ? Op::NshiftNarrow : Op::NroundNarrow,
                       to, {input(0), input(1)}, {2 * bits, item.integer});
                return;
            case I::LaneBswap:
                define(bits == 16 ? Op::Nrev16 : bits == 32 ? Op::Nrev32 : Op::Nrev64, to, {input(0)}, {8});
                return;
            case I::ByteSum: case I::ByteDistanceSum: case I::EqualByteCount: {
                const auto pairs = byte_pairs(item);
                define(Op::Npaddl, to, {pairs}, {16});
                return;
            }
            case I::UnsignedRoundedAverage: define(Op::Nround, to, {input(0), input(1)}, {bits}); return;
            case I::UnsignedSaturatingAdd: define(Op::Nsat, to, {input(0), input(1)}, {bits}); return;
            case I::SignedAbsoluteDifference: define(Op::Ndiff, to, {input(0), input(1)}, {bits}); return;
            case I::UnsignedAbsoluteDifference: define(Op::Nudiff, to, {input(0), input(1)}, {bits}); return;
            default: break;
            }
            break;
        default: break;
        }
        unsupported(item.location, "this packed operation");
    }
    void atomic_pair(const V& item) {
        using A = mir::AtomicOperation;
        const auto op = item.atomic;
        const bool cas = op == A::CompareExchange;
        const bool load = op == A::Load;
        const bool replace = op == A::Store || op == A::Exchange || cas;
        if (op == A::FetchUpdate) return unsupported(item.location, "this compound doubleword atomic update");
        const auto file = register_file(*abi_);
        std::vector<Register> pairs;
        for (unsigned r = 0; r < ip && pairs.size() < 4; r += 2) {
            if (!file.available({static_cast<std::uint16_t>(r), 2}) ||
                (result_.function.frame.dynamic_stack && r + 1 == fp)) continue;
            pairs.push_back(hard(r));
            pairs.push_back(hard(r + 1));
        }
        if (pairs.size() < (load ? 2U : 4U))
            return unsupported(item.location, "doubleword atomics without free core register pairs");
        auto i = target(Op::AtomicPair);
        i.defs = {pairs[0], pairs[1]};
        i.uses = {reg(item.operands[0])};
        if (cas) i.uses.push_back(reg(item.operands[1]));
        if (!load) {
            const auto id = item.operands.back();
            Register lo, hi;
            if (wide_.contains(id.value)) {
                lo = wide_.at(id.value).first;
                hi = wide_.at(id.value).second;
            } else {
                lo = new_register(32);
                hi = new_register(32);
                split_pair(lo, hi, reg(id));
            }
            if (replace) {
                copy(pairs[2], lo);
                copy(pairs[3], hi);
                i.uses.push_back(pairs[2]);
                i.uses.push_back(pairs[3]);
            } else {
                i.defs.push_back(pairs[2]);
                i.defs.push_back(pairs[3]);
                i.uses.push_back(lo);
                i.uses.push_back(hi);
            }
        }
        i.clobbers = {hard(ip), hard(apsr)};
        i.operands = {immediate_operand(static_cast<unsigned>(op))};
        i.has_side_effects = i.may_load = true;
        i.may_store = !load;
        emit(std::move(i));
        if (op == A::Store) return;
        if (cas) copy(reg(item.id), pairs[0]);
        else if (wide_.contains(item.id.value)) {
            const auto [lo, hi] = wide_.at(item.id.value);
            copy(lo, pairs[0]);
            copy(hi, pairs[1]);
        } else join_pair(reg(item.id), pairs[0], pairs[1]);
    }
    void lower_atomic(const V& item) override {
        using A = mir::AtomicOperation;
        if (item.atomic == A::SignalFence) {
            // A signal handler observes this thread. Keep the compiler
            // barrier through allocation, without requiring a CPU fence.
            auto i = target(Op::SignalFence);
            i.has_side_effects = i.may_load = i.may_store = true;
            emit(std::move(i));
            return;
        }
        if (encoding.t16) return unsupported(item.location, "atomic operations in Thumb-1 state");
        if (!subtarget_.has_feature("v6k") && !subtarget_.has_feature("v7-m"))
            return unsupported(item.location, "atomics before ARMv6K");
        const auto barrier = [&] {
            if (item.memory_order == MemoryOrder::Relaxed) return;
            auto i = target(Op::Barrier);
            i.has_side_effects = i.may_load = i.may_store = true;
            emit(std::move(i));
        };
        barrier();
        if (item.atomic == A::ThreadFence) return;
        const auto type = *hir_.type(value(item.operands[0]).type).pointee;
        const auto bits = std::max(8U, type_bits(hir_, type));
        const auto address = reg(item.operands[0]);
        if (bits == 64) {
            if (!subtarget_.has_feature("v6k")) return unsupported(item.location, "64-bit atomic operations");
            atomic_pair(item);
            barrier();
            return;
        }
        if (bits > 32) return unsupported(item.location, "this atomic width");
        if (item.atomic == A::Load) {
            const auto to = reg(item.id);
            if (floating_register(to)) {
                const auto raw = new_register(32);
                load_bytes(raw, Address::at(address), 4, false, true);
                move(to, raw);
            } else load_bytes(to, Address::at(address), bits / 8, false, true);
        } else if (item.atomic == A::Store) {
            store(general(reg(item.operands[1])), Address::at(address), bits / 8, bits / 8, true);
        } else {
            auto i = target(Op::Atomic);
            const auto result = reg(item.id);
            const auto old = floating_register(result) ? new_register(32) : result;
            const auto next = new_register(32);
            i.defs = {old, next};
            i.uses = {address};
            const auto op = item.binary;
            for (std::size_t n = 1; n < item.operands.size(); ++n) {
                auto x = general(reg(item.operands[n]));
                if (item.atomic == A::FetchUpdate && bits < 32)
                    x = extend(x, bits, op == B::SignedDivide || op == B::SignedRemainder);
                i.uses.push_back(x);
            }
            if (!encoding.idiv && item.atomic == A::FetchUpdate &&
                (op == B::SignedDivide || op == B::SignedRemainder ||
                 op == B::UnsignedDivide || op == B::UnsignedRemainder)) {
                i.defs.push_back(new_register(32));
                i.defs.push_back(new_register(32));
                if (op == B::SignedDivide || op == B::SignedRemainder)
                    i.defs.push_back(new_register(32));
            }
            i.operands = {immediate_operand(static_cast<unsigned>(item.atomic)), immediate_operand(bits),
                          immediate_operand(static_cast<unsigned>(op))};
            i.clobbers = {hard(ip), hard(apsr)};
            i.may_load = i.may_store = i.has_side_effects = true;
            emit(std::move(i));
            if (old != result) move(result, old);
        }
        barrier();
    }

    Register extend(Register from, unsigned bits, bool sign, unsigned = 32) override {
        if (bits >= 32) return from;
        if (encoding.low_move && (bits == 8 || bits == 16))
            return compute(sign ? (bits == 8 ? Op::Sxtb : Op::Sxth) : (bits == 8 ? Op::Uxtb : Op::Uxth), 32, {from});
        if (!encoding.t16 && !sign && bits <= 8) return compute(Op::And, 32, {from}, {(1U << bits) - 1U});
        const auto high = compute(Op::Lsl, 32, {from}, {32 - bits});
        return compute(sign ? Op::Asr : Op::Lsr, 32, {high}, {32 - bits});
    }
    Register extend_field(Register from, unsigned bits, bool sign, unsigned width) override {
        return extend(from, bits, sign, width);
    }
    Register low_bits(Register from, unsigned kept, unsigned bits) override { return extend(from, kept, false, bits); }
    Register promoted(mir::ValueId id, bool sign) {
        // Boolean writes a complete zero or one even for a narrow MIR result.
        const auto& v = value(id);
        if (!sign && ((v.kind == mir::ValueKind::Binary && mir::is_comparison(v.binary)) ||
                      (v.kind == mir::ValueKind::Unary && v.unary == mir::UnaryOperation::IsZero)))
            return reg(id);
        return extend(reg(id), bits_of(id), sign);
    }
    void bitwise(B op, Register to, Register a, Register b) override {
        define(op == B::BitAnd ? Op::And : op == B::BitOr ? Op::Orr : Op::Eor, to, {a, b});
    }
    static Op shift_op(B op) {
        return op == B::ShiftLeft ? Op::Lsl : op == B::ShiftRightArithmetic ? Op::Asr : Op::Lsr;
    }
    void shift(B op, Register to, Register from, unsigned amount) override {
        if (amount == 0) copy(to, from);
        else define(shift_op(op), to, {from}, {amount});
    }

    void symbol_address(Register to, machine::SymbolOperand symbol, std::optional<std::uint64_t> fixed) override {
        if (fixed) return constant(to, *fixed + static_cast<std::uint64_t>(symbol.addend));
        const bool got = native::reaches_through_got(hir_, options_, symbol);
        const auto offset = got ? symbol.addend : 0;
        if (got) symbol.addend = 0;
        const auto base = offset ? new_register(32) : to;
        auto& load = define(got ? Op::GotAddress : options_.position_independent ? Op::Relative : Op::Literal, base, {});
        load.operands.emplace_back(std::move(symbol));
        load.may_load = got;
        if (offset) copy(to, address_register(Address::at(base, offset)));
    }
    void block_address(Register to, std::uint32_t block) override {
        define(options_.position_independent ? Op::Relative : Op::Literal, to, {}).operands.push_back(
            native::block_operand(block));
    }
    bool prefer_sibling_call() const override {
        // T16 has no long jump to a symbol. A sibling transfer needs a
        // literal, a move and BX, and prevents POP into PC at other exits.
        return !encoding.t16 || (options_.optimize_for != OptimizationGoal::Size &&
                                 options_.optimize_for != OptimizationGoal::MinimumSize);
    }
    bool calls_through_register(const hir::Function& callee) const override {
        return options_.position_independent && encoding.t16 && native::preemptible(callee, options_);
    }
    void thread_local_address(Register to, hir::ObjectId id) override {
        const auto& object = hir_.object(id);
        const auto model = native::elf_tls_model(object, options_);
        const auto tp = new_register(32);
        auto& read = define(Op::ThreadPointer, tp, {});
        if (encoding.t16) read.clobbers = {hard(ip)};
        const bool desc = native::uses_tls_descriptor(model);
        const auto delta = desc ? hard(0) : new_register(32);
        auto& offset = define(desc ? Op::TlsDescriptor :
            model == native::TlsModel::LocalExec ? Op::TlsOffset : Op::TlsGot, delta, {});
        offset.operands.emplace_back(machine::SymbolOperand{object.link_symbol, 0, false, id});
        offset.may_load = true;
        if (desc) {
            offset.clobbers = {hard(1), hard(lr), hard(ip), hard(apsr)};
            offset.has_side_effects = true;
        }
        define(Op::Add, to, {tp, delta});
    }
    Address object_address(hir::ObjectId id, std::int64_t offset, unsigned) override {
        const auto& object = hir_.object(id);
        const auto base = new_register(32);
        if (object.is_thread_local) {
            thread_local_address(base, id);
            return Address::at(base, offset);
        }
        symbol_address(base, {object.link_symbol, offset, false, id}, object.fixed_address);
        return Address::at(base);
    }
    Address advanced(const Address& a, std::int64_t delta, unsigned) override {
        if (!delta) return a;
        if (a.kind == Address::Kind::Slot) return Address::in_slot(a.slot, a.offset + delta);
        if (a.kind == Address::Kind::Base) return Address::at(a.base, a.offset + delta);
        return Address::at(address_register(a), delta);
    }
    Register address_register(const Address& a) override {
        if (a.kind == Address::Kind::Slot) return slot_address(a.slot, static_cast<std::int32_t>(a.offset));
        if (a.kind == Address::Kind::Indexed) {
            if (encoding.t16 && a.shift) {
                const auto offset = compute(Op::Lsl, 32, {a.index}, {a.shift});
                return compute(Op::Add, 32, {a.base, offset});
            }
            if (a.shift) return compute(Op::AddLsl, 32, {a.base, a.index}, {a.shift});
            return compute(Op::Add, 32, {a.base, a.index});
        }
        if (!a.offset) return a.base;
        const auto n = static_cast<std::uint32_t>(a.offset);
        if (encoding.immediate(Op::Add, n)) return compute(Op::Add, 32, {a.base}, {n});
        if (encoding.immediate(Op::Sub, -n)) return compute(Op::Sub, 32, {a.base}, {static_cast<std::uint64_t>(-n)});
        const auto off = constant(32, n);
        return compute(Op::Add, 32, {a.base, off});
    }
    Address address_of(mir::ValueId id, unsigned bytes) override {
        const auto& item = value(through_casts(id));
        if (frame_address(item)) return Address::in_slot({item.slot->value});
        if (options_.combine_addresses && item.kind == mir::ValueKind::IndexedAddress)
            return indexed_address(item.operands[0], item.operands[1], element_size(item), bytes);
        return Address::at(reg(id));
    }
    Address indexed_address(mir::ValueId base, mir::ValueId index, std::uint64_t size, unsigned bytes) override {
        if (const auto n = constant_of(index)) {
            // Half words and pairs reach less far than words and bytes.
            const auto reach = encoding.t16 ? (bytes == 4 ? 1020 : 0) : encoding.thumb && bytes == 8 ? 1020
                : encoding.thumb || bytes == 1 || bytes == 4 ? 4095 : 255;
            return field_address(base, static_cast<std::int32_t>(*n * size), bytes, reach);
        }
        auto offset = promoted(index, is_signed_integer(hir_, value(index).type));
        if (std::has_single_bit(size))
            return Address::indexed(reg(base), offset, static_cast<unsigned>(std::countr_zero(size)));
        const auto scale = constant(32, size);
        offset = compute(Op::Mul, 32, {offset, scale});
        return Address::indexed(reg(base), offset, 0);
    }
    void address(Instruction& i, const Address& a) {
        if (a.kind == Address::Kind::Slot) {
            i.operands.emplace_back(machine::StackSlotOperand{a.slot, static_cast<std::int32_t>(a.offset), machine::i32});
            return;
        }
        const auto op = opcode(i.opcode);
        if ((!encoding.t16 || compact_thumb()) && options_.combine_addresses && a.kind == Address::Kind::Base &&
            !encoding.displacement(op, a.offset)) {
            // Use the low bits in the transfer itself. The upper part can
            // often be added as an immediate. Short transfers are narrow in
            // Thumb state; a long reach lets more fields share the sum.
            constexpr std::array masks{31, 63, 127, 255, 511, 1023, 4095};
            for (std::size_t n = 0; n < masks.size(); ++n) {
                const auto tail = a.offset & (compact_thumb() ? masks[n] : masks[masks.size() - 1 - n]);
                const auto head = static_cast<std::uint32_t>(a.offset - tail);
                if (!tail || !encoding.displacement(op, tail) ||
                    !(encoding.immediate(Op::Add, head) || encoding.immediate(Op::Sub, -head))) continue;
                address(i, Address::at(address_register(Address::at(a.base, a.offset - tail)), tail));
                return;
            }
        }
        if (!encoding.displacement(op, a.offset) ||
            (a.kind == Address::Kind::Indexed && !encoding.index(op, a.shift))) {
            address(i, Address::at(address_register(a)));
            return;
        }
        i.uses.push_back(a.base);
        i.operands.push_back(register_operand(a.base));
        if (a.kind == Address::Kind::Indexed) {
            i.uses.push_back(a.index);
            i.operands.push_back(register_operand(a.index));
            if (a.shift) i.operands.push_back(immediate_operand(a.shift));
        } else i.operands.push_back(immediate_operand(static_cast<std::uint64_t>(a.offset), true));
    }
    void load_bytes(Register to, const Address& a, unsigned bytes, bool sign, bool vol, unsigned align = 16) override {
        if (bytes == 16) return simd_memory(to, a, true, align, vol);
        if (sign && bytes < 4 && (encoding.t16 || (align < bytes && subtarget_.has_feature("v7-m")))) {
            auto raw = new_register(32);
            load_bytes(raw, a, bytes, false, vol, align);
            copy(to, extend(raw, bytes * 8, true));
            return;
        }
        auto i = target(floating_register(to) ? Op::Vldr : access(true, bytes, sign));
        i.defs = {to};
        i.may_load = true;
        i.has_side_effects = vol;
        i.may_be_unaligned = align < bytes;
        address(i, a);
        emit(std::move(i));
    }
    void store(Register from, const Address& a, unsigned bytes, unsigned align, bool vol) override {
        if (bytes == 16) return simd_memory(from, a, false, align, vol);
        auto i = target(floating_register(from) ? Op::Vstr : access(false, bytes));
        i.uses = {from};
        i.operands = {register_operand(from)};
        i.may_store = true;
        i.has_side_effects = vol;
        i.may_be_unaligned = align < bytes;
        address(i, a);
        emit(std::move(i));
    }
    void load(const V& item, Register to, const Address& a, unsigned bytes) override {
        const auto align = access_alignment(item, item.type);
        if (floating_register(to) && align < 4 && bytes == 8) {
            const auto lo = load_piece(a, 32, align, item.is_volatile_access);
            const auto hi = load_piece(advanced(a, 4, 4), 32, align, item.is_volatile_access);
            join_pair(to, lo, hi);
        } else if (align < std::min(bytes, 4U)) move(to, load_piece(a, bytes * 8, align, item.is_volatile_access));
        else load_bytes(to, a, bytes, false, item.is_volatile_access);
    }
    void store_value(const V& item, mir::ValueId data, const Address& a) override {
        const auto bytes = (bits_of(data) + 7) / 8;
        const auto align = access_alignment(item, value(data).type);
        if (align < std::min(bytes, 4U)) {
            unsigned offset = 0;
            for (auto part : split_bits(reg(data))) {
                store_piece(part, advanced(a, offset, 4), std::min(bytes, 4U) * 8, align, item.is_volatile_access);
                offset += 4;
            }
        } else store(reg(data), a, bytes, align, item.is_volatile_access);
    }
    Instruction word_load(Register to, machine::StackSlotOperand from) const override {
        auto i = target(Op::Ldr);
        i.defs = {to};
        i.operands = {from};
        i.may_load = true;
        return i;
    }
    std::optional<machine::TargetOpcodeId> variadic_save(std::uint32_t, unsigned bits, SourceLocation) override {
        return access(false, bits / 8);
    }
    unsigned word_copy_limit() const override { return encoding.t16 ? 0 : 32; }
    machine::TargetOpcodeId word_copy_opcode() const override { return Op::WordCopy; }
    unsigned copy_unit() const override { return 4; }
    unsigned assumed_alignment(unsigned a) const override {
        return subtarget_.has_feature("unaligned-access") ? 4U : a;
    }
    void fill_copy_loop(const Instruction& i, machine::Block& before, machine::Block& loop, machine::BlockId done) override {
        indexed_copy_loop(i, before, loop, done, Op::Add, Op::Cmp, hard(apsr), Ne);
    }

    void compare_float(Register left, Register right) {
        define(Op::Vcmp, hard(fpscr), {left, right});
        define(Op::Vmrs, hard(apsr), {hard(fpscr)});
    }
    unsigned compare(const V& item) {
        const auto left = item.operands[0], right = item.operands[1];
        auto test = condition(item.binary);
        if (is_floating(hir_, value(left).type)) {
            if (value(right).kind == mir::ValueKind::ConstantFloating && !value(right).integer &&
                !value(right).rare->patch_sink) {
                define(Op::Vcmp, hard(fpscr), {reg(left)}, {0});
                define(Op::Vmrs, hard(apsr), {hard(fpscr)});
            } else compare_float(reg(left), reg(right));
            // Unordered sets C and V and clears N and Z.
            if (test == Lt || test == Cc) return Mi;
            if (test == Le) return Ls;
            if (test == Hi) return Gt;
            if (test == Cs) return Ge;
            return test;
        }
        const bool sign = test >= Ge;
        if (wide_.contains(left.value)) {
            auto [lo, hi] = wide_.at(left.value);
            auto [low, high] = wide_.at(right.value);
            const bool borrow = encoding.t16 && compact_thumb() && test != Eq && test != Ne;
            if ((sign || borrow) && options_.machine_combine) {
                // A low CMP supplies the borrow. SBC sets N and V for
                // the whole difference, but Z only for its high word.
                // Swap GT and LE so the branch never needs that Z, or test
                // for the next constant, which stays an immediate.
                const auto n = test == Gt || test == Le ? constant_of(right) : std::nullopt;
                if (n && *n != INT64_MAX) {
                    low = constant(32, static_cast<std::uint32_t>(*n + 1U));
                    high = constant(32, (*n + 1U) >> 32U);
                    test = test == Gt ? Ge : Lt;
                } else if (test == Gt || test == Le || test == Hi || test == Ls) {
                    std::swap(lo, low);
                    std::swap(hi, high);
                    test = test == Hi ? Cc : test == Ls ? Cs : test == Gt ? Lt : Ge;
                }
                define(Op::Cmp, hard(apsr), {lo, low});
                auto& sub = define(Op::Sbcs, new_register(32), {hi, high});
                sub.uses.push_back(hard(apsr));
                sub.defs.push_back(hard(apsr));
                return test;
            }
            if (sign) {
                if (encoding.t16) {
                    const auto bit = constant(32, 1U << 31);
                    hi = compute(Op::Eor, 32, {hi, bit});
                    high = compute(Op::Eor, 32, {high, bit});
                } else {
                    hi = compute(Op::Eor, 32, {hi}, {1U << 31});
                    high = compute(Op::Eor, 32, {high}, {1U << 31});
                }
                test = test == Ge ? Cs : test == Lt ? Cc : test == Gt ? Hi : Ls;
            }
            define(Op::Cmp, hard(apsr), {hi, high});
            define(Op::CmpEq, hard(apsr), {lo, low}).uses.push_back(hard(apsr));
            return test;
        }
        const auto a = promoted(left, sign);
        std::optional<unsigned> n;
        if (const auto literal = constant_of(right)) {
            // The constant of a narrow comparison is extended like its input.
            const auto unused = 32 - std::min(32U, bits_of(right));
            const auto top = static_cast<unsigned>(*literal) << unused;
            n = sign ? static_cast<unsigned>(static_cast<std::int32_t>(top) >> unused) : top >> unused;
        }
        if (n) {
            const auto immediate = [&](unsigned bound) {
                if (encoding.modified(bound)) define(Op::Cmp, hard(apsr), {a}, {bound});
                else if (!encoding.t16 && encoding.modified(-bound)) define(Op::Cmn, hard(apsr), {a}, {0U - bound});
                else return false;
                return true;
            };
            if (immediate(*n)) return test;
            // An adjacent inclusive or exclusive bound can save a literal
            // and its register. Never wrap past the end of the input range.
            if (options_.machine_combine && test != Eq && test != Ne) {
                const bool up = test == Gt || test == Le || test == Hi || test == Ls;
                const auto max = sign ? 0x7fffffffU : 0xffffffffU;
                if (*n != (up ? max : ~max) && immediate(up ? *n + 1 : *n - 1)) {
                    if (up) return sign ? (test == Gt ? Ge : Lt) : (test == Hi ? Cs : Cc);
                    return sign ? (test == Ge ? Gt : Le) : (test == Cs ? Hi : Ls);
                }
            }
        }
        const auto b = promoted(right, sign);
        define(Op::Cmp, hard(apsr), {a, b});
        return test;
    }
    unsigned flags(mir::ValueId id) {
        const bool fused = fused_.contains(id.value);
        if (fused && value(id).kind == mir::ValueKind::Binary) return compare(value(id));
        const auto from = promoted(fused ? value(id).operands[0] : id, false);
        // Several selects can read one condition, including the two
        // words of a pair. A32 and T32 can keep the flags between them.
        if (!encoding.t16 && options_.compare_select_fusion && from.kind == machine::RegisterKind::Virtual) {
            const auto& code = block_->instructions;
            for (auto n = code.size(); n && code.size() - n < 16; --n) {
                const auto& i = code[n - 1];
                if (i.opcode == Op::Boolean && i.defs.front() == from)
                    return static_cast<unsigned>(std::get<machine::ImmediateOperand>(i.operands.back()).value) ^ fused;
                if (i.kind == machine::InstructionKind::Call || i.opcode == Op::Builtin ||
                    !i.clobbers.empty() || std::ranges::find(i.defs, hard(apsr)) != i.defs.end()) break;
            }
        }
        define(Op::Tst, hard(apsr), {from, from});
        return fused ? Eq : Ne;
    }
    void branch_on(mir::ValueId id, Instruction& i) override {
        if (encoding.t16 && options_.machine_combine &&
            (options_.optimize_for == OptimizationGoal::Speed || compact_thumb())) {
            auto input = id;
            unsigned cc = Ne;
            if (fused_.contains(id.value)) {
                const auto& test = value(id);
                if (test.kind == mir::ValueKind::Unary) {
                    input = test.operands[0];
                    cc = Eq;
                } else if (test.kind == mir::ValueKind::Binary &&
                           (test.binary == B::NotEqual || test.binary == B::Equal) &&
                           constant_of(test.operands[1]) == 0) {
                    input = test.operands[0];
                    cc = condition(test.binary);
                }
            }
            const auto& field = value(input);
            if (field.kind == mir::ValueKind::Binary && field.binary == B::BitAnd && bits_of(input) == 32) {
                const auto [x, mask] = ordered_operands(field);
                const auto n = static_cast<unsigned>(constant_of(mask).value_or(0));
                if (std::has_single_bit(n) && n < 0x80000000U) {
                    const auto shift = static_cast<unsigned>(std::countl_zero(n));
                    const auto from = reg(x);
                    define(Op::Lsl, new_register(32), {from}, {shift}).defs.push_back(hard(apsr));
                    i.operands = {immediate_operand(cc == Eq ? Pl : Mi)};
                    i.uses = {hard(apsr)};
                    return;
                }
            }
        }
        i.operands = {immediate_operand(flags(id))};
        i.uses = {hard(apsr)};
    }
    void branch_on_label(Register dest, std::uint32_t block, Instruction& i) override {
        const auto addr = new_register(32);
        block_address(addr, block);
        define(Op::Cmp, hard(apsr), {dest, addr});
        i.operands = {immediate_operand(Eq)};
        i.uses = {hard(apsr)};
    }
    void boolean(Register to, unsigned test) {
        define(Op::Boolean, to, {}, {test}).uses.push_back(hard(apsr));
    }
    void choose(mir::ValueId id, std::initializer_list<Choice> choices) override {
        const auto test = flags(id);
        for (const auto& c : choices)
            define(Op::Select, c.to, {c.truth, c.falsity}, {test}).uses.push_back(hard(apsr));
    }
    void from_integer(Register to, Register x, bool sign) {
        const auto bits = compute_floating(Op::Vmov, 32, {x});
        define(sign ? Op::Vsigned : Op::Vunsigned, to, {bits});
    }
    mir::CarrySelection carry_steps_;
    bool lower_carry(mir::ValueId id) override {
        if (carry_steps_.steps.empty()) return false;
        if (carry_steps_.suppressed.contains(id.value)) return true;
        const auto found = carry_steps_.steps.find(id.value);
        if (found == carry_steps_.steps.end()) return false;
        const auto& step = found->second;
        const auto status = hard(apsr);
        std::optional<Register> zero_word;
        if (step.tail && encoding.t16) {
            zero_word = new_register(32);
            constant(*zero_word, 0);
        }
        if (!step.input_in_flags) {
            const auto& bit = value(step.input);
            if (step.subtract) {
                const auto zero = new_register(32);
                constant(zero, 0);
                define(Op::Cmp, status, {zero, reg(step.input)});
            } else if (step.tail && bit.kind == mir::ValueKind::Binary && bit.binary == B::BitAnd &&
                       constant_of(bit.operands[1]) == 1) {
                // Shift the low bit directly into C.
                define(Op::Lsrs, new_register(32), {reg(bit.operands[0])}, {1}).defs.push_back(status);
            } else {
                define(Op::Cmp, status, {reg(step.input)}, {1});
            }
        }
        // ADC x, k and SBC x, ~k have the same sum and carry.
        const auto k = step.tail ? constant_of(step.right) : std::nullopt;
        const auto inverse = ~static_cast<std::uint32_t>(k.value_or(0));
        auto& op = k && !step.subtract && encoding.immediate(Op::Sbc, inverse)
            ? define(Op::Sbcs, reg(id), {reg(step.left)}, {inverse})
            : define(step.subtract ? Op::Sbcs : Op::Adcs, reg(id), {reg(step.left), reg(step.right)});
        op.uses.push_back(status);
        op.defs.push_back(status);
        if (step.tail) {
            const auto& tail = *step.tail;
            const auto sum = [&](Op opcode, Register dest, Register x, std::optional<Register> y) {
                auto& word = y ? define(opcode, dest, {x, *y}) : define(opcode, dest, {x}, {0});
                word.uses.push_back(status);
                if (opcode == Op::Adcs) word.defs.push_back(status);
            };
            const auto addend = tail.addend ? reg(*tail.addend) : zero_word;
            if (tail.low) {
                const auto [lo, hi] = wide_.at(tail.result.value);
                sum(Op::Adcs, lo, reg(*tail.low), zero_word);
                sum(Op::Adc, hi, reg(tail.high), addend);
            } else {
                sum(Op::Adc, reg(tail.result), reg(tail.high), addend);
            }
        } else if (!step.output_in_flags) {
            boolean(reg(step.output), step.subtract ? Cc : Cs);
        }
        return true;
    }

    bool lower_pair_arithmetic(const V& item) override {
        using C = mir::CastOperation;
        if (item.kind == mir::ValueKind::Cast &&
            (item.cast == C::SignedIntegerToFloat || item.cast == C::UnsignedIntegerToFloat)) {
            const auto [lo, hi] = wide_.at(item.operands[0].value);
            const auto low = new_floating(64), high = new_floating(64), scale = new_floating(64);
            from_integer(low, lo, false);
            from_integer(high, hi, item.cast == C::SignedIntegerToFloat);
            floating_constant(scale, std::bit_cast<std::uint64_t>(0x1p32));
            const auto top = compute_floating(Op::Vmul, 64, {high, scale});
            define(Op::Vadd, reg(item.id), {top, low});
            return true;
        }
        const bool negated = item.kind == mir::ValueKind::Unary && item.unary == mir::UnaryOperation::Negate;
        if (item.kind != mir::ValueKind::Binary && !negated) return false;
        if (!negated && mir::is_comparison(item.binary)) {
            boolean(reg(item.id), compare(item));
            return true;
        }
        const bool add = !negated && item.binary == B::Add;
        if (!add && !negated && item.binary != B::Subtract) return false;
        const auto [x, xh] = wide_.at(item.operands[0].value);
        const auto [y, yh] = wide_.at(item.operands.back().value);
        const auto [lo, hi] = wide_.at(item.id.value);
        const auto from = negated ? std::optional<std::uint64_t>{0} : add ? std::nullopt : constant_of(item.operands[0]);
        const auto low = static_cast<std::uint32_t>(from.value_or(0)), high = static_cast<std::uint32_t>(from.value_or(0) >> 32);
        if (from && (encoding.t16 ? !low : encoding.modified(low))) {
            const bool reverse = encoding.reverse_carry() && encoding.modified(high);
            // SBC of a word and its double negates the word.
            const bool twice = !reverse && encoding.shift_operand(false) && !high;
            const auto word = reverse || twice ? yh : new_register(32);
            if (word != yh) constant(word, high);
            define(Op::Rsbs, lo, {y}, {low}).defs.push_back(hard(apsr));
            auto& upper = reverse ? define(Op::Rsc, hi, {yh}, {high})
                : twice ? define(Op::Sbc, hi, {yh, yh}, {static_cast<std::uint64_t>(Op::Lsl), 1})
                        : define(Op::Sbc, hi, {word, yh});
            upper.uses.push_back(hard(apsr));
            return true;
        }
        define(add ? Op::Adds : Op::Subs, lo, {x, y}).defs.push_back(hard(apsr));
        define(add ? Op::Adc : Op::Sbc, hi, {xh, yh}).uses.push_back(hard(apsr));
        return true;
    }

    Register magnitude(Register x, Register mask) {
        const auto bits = compute(Op::Eor, 32, {x, mask});
        return compute(Op::Sub, 32, {bits, mask});
    }
    // Both / and % can be the first use. Share within the block so
    // neither the quotient nor the promoted operands need new phis.
    struct Division {
        mir::ValueId left, right;
        bool sign;
        // Hardware division needs the operands for MLS. The software
        // loop produces both results, and needs only the sign masks.
        Register a, b, quotient, remainder;
    };
    std::vector<Division> divisions;
    std::optional<machine::BlockId> division_block;

    void divide(Register to, const V& item) {
        const bool sign = item.binary == B::SignedDivide || item.binary == B::SignedRemainder;
        const bool rem = item.binary == B::SignedRemainder || item.binary == B::UnsignedRemainder;
        if (block_->id != division_block) {
            divisions.clear();
            division_block = block_->id;
        }
        const auto left = item.operands[0], right = item.operands[1];
        const auto match = std::ranges::find_if(divisions, [&](const Division& d) {
            return d.left == left && d.right == right && d.sign == sign;
        });
        if (match != divisions.end()) {
            if (encoding.idiv) {
                if (rem) define(Op::Mls, to, {match->quotient, match->b, match->a});
                else copy(to, match->quotient);
            } else {
                auto result = rem ? match->remainder : match->quotient;
                if (sign) {
                    const auto mask = rem ? match->a : compute(Op::Eor, 32, {match->a, match->b});
                    result = magnitude(result, mask);
                }
                copy(to, result);
            }
            return;
        }
        auto a = promoted(left, sign);
        auto b = promoted(right, sign);
        if (encoding.idiv) {
            const auto q = rem ? new_register(32) : to;
            define(sign ? Op::Sdiv : Op::Udiv, q, {a, b});
            divisions.push_back({left, right, sign, a, b, q, {}});
            if (rem) define(Op::Mls, to, {q, b, a});
            return;
        }
        Register x{}, y{}, mask{};
        if (sign) {
            x = compute(Op::Asr, 32, {a}, {31});
            y = compute(Op::Asr, 32, {b}, {31});
            a = magnitude(a, x);
            b = magnitude(b, y);
            mask = rem ? x : compute(Op::Eor, 32, {x, y});
        }
        const auto q = new_register(32);
        const auto r = new_register(32);
        const auto count = new_register(32);
        auto& div = define(Op::Divide, q, {a, b});
        div.defs.push_back(r);
        div.defs.push_back(count);
        div.clobbers.push_back(hard(apsr));
        divisions.push_back({left, right, sign, x, y, q, r});
        const auto result = rem ? r : q;
        copy(to, sign ? magnitude(result, mask) : result);
    }
    void high_product(Register to, Register x, Register y, bool sign) {
        // Add one cross product to the upper half of the low product,
        // then the other to the low half of that sum. Neither can wrap.
        const auto xl = extend(x, 16, false);
        const auto yl = extend(y, 16, false);
        // On M0, take the upper halves with their sign. Each cross
        // product lies between -32768*65535 and 32767*65535, so adding
        // an unsigned half still fits a signed word. Only ll is unsigned.
        const bool signed_halves = sign && subtarget_.has_feature("v6-m");
        const auto high = [&](Register v) { return compute(signed_halves ? Op::Asr : Op::Lsr, 32, {v}, {16}); };
        const auto xh = high(x), yh = high(y);
        const auto ll = compute(Op::Mul, 32, {xl, yl});
        const auto hl = compute(Op::Mul, 32, {xh, yl});
        const auto carry = compute(Op::Lsr, 32, {ll}, {16});
        const auto mid = compute(Op::Add, 32, {hl, carry});
        const auto lh = compute(Op::Mul, 32, {xl, yh});
        const auto sum = compute(Op::Add, 32, {lh, extend(mid, 16, false)});
        const auto hh = compute(Op::Mul, 32, {xh, yh});
        const auto top = compute(Op::Add, 32, {hh, high(mid)});
        auto result = compute(Op::Add, 32, {top, high(sum)});
        if (sign && !signed_halves) {
            for (auto [a, b] : {std::pair{x, y}, std::pair{y, x}}) {
                const auto mask = compute(Op::Asr, 32, {a}, {31});
                const auto correction = compute(Op::And, 32, {b, mask});
                result = compute(Op::Sub, 32, {result, correction});
            }
        }
        copy(to, result);
    }
    void zero_test(Register to, Register x, bool equal) {
        // -x + x + carry(-x) is one exactly for zero.
        // x - (x-1) - borrow(x-1) tests for nonzero.
        const auto t = new_register(32);
        define(equal ? Op::Rsbs : Op::Subs, t, {x}, {equal ? 0U : 1U}).defs.push_back(hard(apsr));
        auto& result = equal ? define(Op::Adc, to, {t, x}) : define(Op::Sbc, to, {x, t});
        result.uses.push_back(hard(apsr));
    }
    void binary(const V& item) {
        const auto op = item.binary;
        const auto to = reg(item.id);
        if (mir::is_comparison(op)) {
            if (encoding.t16 && compact_thumb() && options_.machine_combine &&
                !wide_.contains(item.operands[0].value)) {
                if ((op == B::SignedLess || op == B::SignedGreaterEqual) && constant_of(item.operands[1]) == 0) {
                    auto x = promoted(item.operands[0], true);
                    if (op == B::SignedGreaterEqual) x = compute(Op::Mvn, 32, {x});
                    define(Op::Lsr, to, {x}, {31});
                    return;
                }
                if (op == B::UnsignedGreater || op == B::UnsignedLessEqual) {
                    const auto a = promoted(item.operands[0], false);
                    const auto b = promoted(item.operands[1], false);
                    define(Op::Cmp, hard(apsr), {b, a});
                    return boolean(to, op == B::UnsignedGreater ? Cc : Cs);
                }
                if (op == B::Equal || op == B::NotEqual) {
                    auto x = promoted(item.operands[0], false);
                    const auto n = constant_of(item.operands[1]);
                    if (n && *n && *n <= 7) x = compute(Op::Sub, 32, {x}, {*n});
                    else if (!n || *n != 0) {
                        const auto y = promoted(item.operands[1], false);
                        x = compute(Op::Sub, 32, {x, y});
                    }
                    zero_test(to, x, op == B::Equal);
                    return;
                }
            }
            return boolean(to, compare(item));
        }
        const auto [left, right] = ordered_operands(item);
        auto a = reg(left);
        auto b = reg(right);
        if (floating_register(to)) {
            define(op == B::Add ? Op::Vadd : op == B::Subtract ? Op::Vsub :
                   op == B::Multiply ? Op::Vmul : Op::Vdiv, to, {a, b});
            return;
        }
        const auto imm = constant_of(right);
        const auto n = static_cast<unsigned>(imm.value_or(0));
        switch (op) {
        case B::Add: case B::Subtract: case B::BitAnd: case B::BitOr: case B::BitXor: {
            const auto code = op == B::Add ? Op::Add : op == B::Subtract ? Op::Sub :
                              op == B::BitAnd ? Op::And : op == B::BitOr ? Op::Orr : Op::Eor;
            // Two shifts beat MOVS, MVNS, ANDS for the complement of
            // a byte immediate. Larger masks may be a single literal
            // load. A shared mask is already available in a register.
            if (encoding.t16 && options_.machine_combine && op == B::BitAnd && imm &&
                ~n <= 255 && n != UINT32_MAX && std::has_single_bit(-n) && uses_[right.value] == 1) {
                const auto shift = static_cast<unsigned>(std::countr_zero(n));
                const auto high = compute(Op::Lsr, 32, {a}, {shift});
                define(Op::Lsl, to, {high}, {shift});
                return;
            }
            if (encoding.t16 && encoding.low_move && options_.machine_combine &&
                (options_.optimize_for == OptimizationGoal::Speed || compact_thumb()) &&
                op == B::BitAnd && (n == 255 || n == 65535))
                define(n == 255 ? Op::Uxtb : Op::Uxth, to, {a});
            else if (imm && encoding.immediate(code, n)) define(code, to, {a}, {n});
            else if (!encoding.t16 && imm && op == B::BitAnd && encoding.modified(~n)) define(Op::Bic, to, {a}, {~n});
            else if (imm && (op == B::Add || op == B::Subtract) && encoding.immediate(code, -n))
                define(op == B::Add ? Op::Sub : Op::Add, to, {a}, {static_cast<std::uint64_t>(-n)});
            else define(code, to, {a, b});
            return;
        }
        case B::Multiply: define(Op::Mul, to, {a, b}); return;
        case B::SignedMultiplyHigh: case B::UnsignedMultiplyHigh: {
            if (encoding.t16 && subtarget_.has_feature("v6-m") && op == B::UnsignedMultiplyHigh) {
                // A halfword multiplier has no upper partial products.
                // Even for 65535, the high product plus carry fits 32 bits.
                const bool swap = constant_of(left).value_or(UINT32_MAX) <= 65535;
                if (swap) std::swap(a, b);
                if (swap || (imm && n <= 65535)) {
                    const auto lo = extend(a, 16, false);
                    const auto hi = compute(Op::Lsr, 32, {a}, {16});
                    const auto bottom = compute(Op::Mul, 32, {lo, b});
                    const auto top = compute(Op::Mul, 32, {hi, b});
                    const auto carry = compute(Op::Lsr, 32, {bottom}, {16});
                    const auto sum = compute(Op::Add, 32, {top, carry});
                    define(Op::Lsr, to, {sum}, {16});
                    return;
                }
            }
            if (encoding.t16 && !arm_products) return high_product(to, a, b, op == B::SignedMultiplyHigh);
            const auto low = new_register(32);
            define(op == B::SignedMultiplyHigh ? Op::Smull : Op::Umull, low, {a, b}).defs.push_back(to);
            return;
        }
        case B::SignedDivide: case B::UnsignedDivide: case B::SignedRemainder: case B::UnsignedRemainder:
            divide(to, item);
            return;
        case B::ShiftLeft: case B::ShiftRightLogical: case B::ShiftRightArithmetic:
            if (op != B::ShiftLeft) a = promoted(left, op == B::ShiftRightArithmetic);
            // A guarded count can become constant even on a path whose
            // result is discarded (e.g. software float-to-integer below
            // one). Preserve a register shift for unencodable counts.
            if (imm && n <= (op == B::ShiftLeft ? 31U : 32U)) shift(op, to, a, n);
            else define(shift_op(op), to, {a, b});
            return;
        case B::RotateLeft: case B::RotateRight:
            // The immediate form can become Operand2 in either A32
            // or T32. Zero there means RRX, not the identity.
            if (imm) {
                const auto amount = (op == B::RotateLeft ? 0U - n : n) & 31U;
                if (!amount) return copy(to, a);
                if (!encoding.t16) {
                    define(Op::Ror, to, {a}, {amount});
                    return;
                }
                if (op == B::RotateLeft) b = constant(32, amount);
            } else if (op == B::RotateLeft) b = compute(Op::Rsb, 32, {b}, {0});
            define(Op::Ror, to, {a, b});
            return;
        default: unsupported(item.location, "this binary operation");
        }
    }
    void clz(Register to, Register x) {
        if (!encoding.t16 && subtarget_.has_feature("v5te")) return void(define(Op::Clz, to, {x}));
        auto result = constant(32, 0);
        for (unsigned step : {16U, 8U, 4U, 2U, 1U}) {
            const auto high = compute(Op::Lsr, 32, {x}, {32 - step});
            const auto shifted = compute(Op::Lsl, 32, {x}, {step});
            const auto sum = compute(Op::Add, 32, {result}, {step});
            define(Op::Cmp, hard(apsr), {high}, {0});
            x = compute(Op::Select, 32, {shifted, x}, {Eq});
            block_->instructions.back().uses.push_back(hard(apsr));
            result = compute(Op::Select, 32, {sum, result}, {Eq});
            block_->instructions.back().uses.push_back(hard(apsr));
        }
        define(Op::Cmp, hard(apsr), {x}, {0});
        const auto zero = new_register(32);
        boolean(zero, Eq);
        define(Op::Add, to, {result, zero});
    }
    void swap_bytes(Register to, Register from, unsigned bits) {
        if (encoding.low_move) {
            define(bits == 16 ? Op::Rev16 : Op::Rev, to, {from});
            return;
        }
        const auto byte_of = [&](Register x) {
            return encoding.t16 ? extend(x, 8, false) : compute(Op::And, 32, {x}, {255});
        };
        auto result = byte_of(from);
        for (unsigned n = 8; n < bits; n += 8) {
            const auto shifted = compute(Op::Lsr, 32, {from}, {n});
            const auto byte = byte_of(shifted);
            const auto high = compute(Op::Lsl, 32, {result}, {8});
            result = compute(Op::Orr, 32, {high, byte});
        }
        copy(to, result);
    }
    void lower_operation(const V& item) override {
        using K = mir::ValueKind;
        using I = mir::IntrinsicOperation;
        using C = mir::CastOperation;
        const auto to = has_result(item) ? reg(item.id) : Register{};
        switch (item.kind) {
        case K::IndexedAddress: {
            const auto a = indexed_address(item.operands[0], item.operands[1], element_size(item), 1);
            copy(to, address_register(a));
            return;
        }
        case K::Unary: {
            const auto arg = item.operands[0];
            if (floating_register(reg(arg))) {
                if (item.unary == mir::UnaryOperation::IsZero) {
                    const auto zero = new_floating(bits_of(arg));
                    floating_constant(zero, 0);
                    compare_float(reg(arg), zero);
                    boolean(to, Eq);
                } else define(Op::Vneg, to, {reg(arg)});
            } else if (item.unary == mir::UnaryOperation::IsZero) {
                const auto x = promoted(arg, false);
                if (encoding.t16 && compact_thumb() && options_.machine_combine) zero_test(to, x, true);
                else {
                    define(Op::Tst, hard(apsr), {x, x});
                    boolean(to, Eq);
                }
            } else if (item.unary == mir::UnaryOperation::Negate) define(Op::Rsb, to, {reg(arg)}, {0});
            else define(Op::Mvn, to, {reg(arg)});
            return;
        }
        case K::Binary: binary(item); return;
        case K::Cast:
            if (item.cast == C::FloatExtend || item.cast == C::FloatTruncate)
                define(Op::Vcvt, to, {reg(item.operands[0])});
            else if (item.cast == C::SignedIntegerToFloat || item.cast == C::UnsignedIntegerToFloat) {
                const bool sign = item.cast == C::SignedIntegerToFloat;
                from_integer(to, promoted(item.operands[0], sign), sign);
            } else if (item.cast == C::FloatToSignedInteger || item.cast == C::FloatToUnsignedInteger) {
                const auto code = item.cast == C::FloatToSignedInteger ? Op::VtoSigned : Op::VtoUnsigned;
                move(to, compute_floating(code, 32, {reg(item.operands[0])}));
            } else if (item.cast == C::SignExtend || item.cast == C::ZeroExtend)
                copy(to, promoted(item.operands[0], item.cast == C::SignExtend));
            else move(to, reg(item.operands[0]));
            return;
        case K::Select: choose(item.operands[0], {{to, reg(item.operands[1]), reg(item.operands[2])}}); return;
        case K::Intrinsic:
            switch (item.intrinsic) {
            // The block terminator emits the trap.
            case I::Assume: case I::Trap: case I::Unreachable: return;
            case I::Expect: copy(to, reg(item.operands[0])); return;
            case I::Fabs: case I::Sqrt:
                define(item.intrinsic == I::Fabs ? Op::Vabs : Op::Vsqrt, to, {reg(item.operands[0])});
                return;
            case I::Copysign: {
                const auto sign = split_bits(reg(item.operands[1])).back();
                const auto mag = compute_floating(Op::Vabs, to.mode.bits, {reg(item.operands[0])});
                const auto negative = compute_floating(Op::Vneg, to.mode.bits, {mag});
                define(Op::Cmp, hard(apsr), {sign}, {0});
                define(Op::Select, to, {negative, mag}, {Mi}).uses.push_back(hard(apsr));
                return;
            }
            case I::Fmin: case I::Fmax: {
                const auto x = reg(item.operands[0]), y = reg(item.operands[1]);
                const auto ordered = new_floating(to.mode.bits);
                compare_float(y, x);
                define(Op::Select, ordered, {y, x}, {item.intrinsic == I::Fmin ? Mi : Gt}).uses.push_back(hard(apsr));
                compare_float(x, x);
                define(Op::Select, to, {y, ordered}, {Vs}).uses.push_back(hard(apsr));
                return;
            }
            case I::Clz: clz(to, reg(item.operands[0])); return;
            case I::Bswap: swap_bytes(to, reg(item.operands[0]), bits_of(item.operands[0])); return;
            case I::MachineNop: {
                auto i = target(Op::Nop);
                i.has_side_effects = true;
                emit(std::move(i));
                return;
            }
            default: unsupported(item.location, "this intrinsic"); return;
            }
        default: unsupported(item.location, "this operation");
        }
    }
};

} // namespace

std::optional<native::SelectedFunction> select(const mir::ManagedFunction& function, const hir::Module& module,
                                              const Subtarget& cpu, const CompilerOptions& options, Diagnostics& diagnostics) {
    return Selector(module, cpu, options, diagnostics).select(function);
}

} // namespace cross::arm
