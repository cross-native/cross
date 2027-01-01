// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/selection.hpp"

#include "backend/native/literal_pool.hpp"
#include "backend/native/tls.hpp"
#include "backend/native/symbols.hpp"
#include "middle/mir_carry.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_loop_vectorize.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_permutation.hpp"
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
using K = mir::ValueKind;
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
    Selector(const hir::Module& module, const Subtarget& subtarget, const CompilerOptions& options,
             Diagnostics& diagnostics)
        : FunctionSelector(module, subtarget, options, diagnostics, target_facts()) {}

private:
    using FunctionSelector::constant;

    native::RegisterFile register_file(const AbiEntry& abi) const override {
        return allocation_register_file(subtarget_, options_, abi);
    }
    bool lives_in_floating(hir::TypeId type) const override {
        return subtarget_.has_feature("hard-float") && hir::is_floating(hir_, type);
    }
    bool lives_in_pair(hir::TypeId type) const override {
        return type_bits(hir_, type) == 64 && (native::interfaces::is_general_scalar(hir_, type) ||
               (is_floating(hir_, type) && !lives_in_floating(type)));
    }
    std::string_view unsupported_type(hir::TypeId type) const override {
        if (native::interfaces::is_vector(hir_, type)) {
            const auto& t = hir_.type(type);
            if (t.scalable || t.lanes % 2 || !is_floating(hir_, *t.element) || type_bits(hir_, *t.element) != 32)
                return "vectors other than pairs of f32 lanes";
            if (!subtarget_.has_feature("paired")) return "f32 vectors without the paired feature";
            if (!gqr_) return "f32 vectors without a known GQR for f32 loads and stores";
            return {};
        }
        if (is_floating(hir_, type)) {
            if (type_bits(hir_, type) == 32 || type_bits(hir_, type) == 64) return {};
        }
        if (is_void(hir_, type) || native::interfaces::is_aggregate(hir_, type) ||
            native::interfaces::is_general_scalar(hir_, type) || wide_integer(type)) return {};
        return "this scalar or vector type";
    }
    bool binds_data_base_{};
    std::optional<unsigned> gqr_ = float_gqr(subtarget_);

    bool create_special_registers(const V& item) override {
        if (!native::interfaces::is_vector(hir_, item.type)) return false;
        auto& parts = vector_parts_[item.id.value];
        for (unsigned n = 0; n < hir_.type(item.type).lanes; n += 2) parts.push_back(new_floating(pair_bits));
        return true;
    }

    // A vector load consumed only by stores is a bit copy, even for
    // signalling NaNs. Let lfd/stfd carry it through ordinary FP registers.
    void find_pair_copies() {
        auto remaining = uses_;
        for (const auto& block : source_->blocks) for (auto id : block.values) {
            const auto& item = value(id);
            if (item.kind == K::Store || item.kind == K::GlobalStore || item.kind == K::PointerStore)
                --remaining[item.operands.back().value];
        }
        for (auto& [index, parts] : vector_parts_) {
            if (remaining[index]) continue;
            const auto kind = value({index}).kind;
            if (kind != K::Load && kind != K::GlobalLoad && kind != K::PointerLoad && kind != K::IndexedLoad) continue;
            for (auto& part : parts) {
                part.mode.bits = 64;
                result_.function.virtual_registers[part.id] = part.mode;
            }
        }
    }

    // Loads that only a byte swap reads, with their swaps, and the source of
    // each swap that only a store reads.
    std::unordered_set<std::uint32_t> reversed_;
    std::unordered_map<std::uint32_t, mir::ValueId> swapped_stores_;

    // Keep a word that is only a view of a single in the floating bank.
    // lfs and stfs need a word boundary even where lwz and stw do not.
    std::unordered_map<std::uint32_t, mir::ValueId> float_accesses_;

    void find_float_accesses() {
        for (const auto& item : source_->values) {
            const bool read = item.kind == K::Cast;
            if (!read && item.kind != K::PointerStore && item.kind != K::GlobalStore) continue;
            const auto& view = read ? item : value(item.operands.back());
            if (view.kind != K::Cast || view.cast != mir::CastOperation::Reinterpret || !registers_[view.id.value] ||
                view.rare->patch_sink || vanishing_values_.contains(view.id.value) || absorbed(view.id)) continue;
            const auto& input = value(view.operands.front());
            const auto& word = read ? input : view;
            const auto& real = read ? view : input;
            if (!lives_in_floating(real.type) || bits_of(real.id) != 32 ||
                !native::interfaces::is_general_scalar(hir_, word.type) || bits_of(word.id) != 32 ||
                !registers_[input.id.value] || reversed_.contains(input.id.value) ||
                uses_[word.id.value] != 1) continue;
            const auto& access = read ? input : item;
            if (read && access.kind != K::PointerLoad && access.kind != K::IndexedLoad &&
                access.kind != K::GlobalLoad) continue;
            if (access.rare->patch_sink || access.copy_out_read || access.partial_update_read ||
                access.is_volatile_access || cell_loads_.contains(access.id.value) ||
                vanishing_values_.contains(access.id.value) || access_alignment(access, word.type) < 4 ||
                ((access.kind == K::PointerLoad || access.kind == K::PointerStore) &&
                 returned_channels_.contains(access.operands[0].value))) continue;
            float_accesses_.emplace(access.id.value, real.id);
            fused_.insert(view.id.value);
        }
    }

    // A converted word whose sole reader is a store can stay in an FPR.
    std::unordered_map<std::uint32_t, Register> converted_words_;

    void find_indexed_accesses() {
        const auto swaps = [&](mir::ValueId id) {
            const auto& item = value(id);
            return item.kind == mir::ValueKind::Intrinsic && item.intrinsic == mir::IntrinsicOperation::Bswap &&
                   bits_of(id) <= 32;
        };
        // The value behind views that have no other reader.
        const auto viewed = [&](mir::ValueId id) {
            while (uses_[id.value] == 1 && value(id).kind == mir::ValueKind::Cast &&
                   value(id).cast == mir::CastOperation::Reinterpret && bits_of(value(id).operands[0]) == bits_of(id))
                id = value(id).operands[0];
            return id;
        };
        for (const auto& item : source_->values) {
            if (!swaps(item.id)) continue;
            const auto from = viewed(item.operands[0]);
            const auto kind = value(from).kind;
            if (uses_[from.value] == 1 && !lives_in_floating(value(from).type) &&
                (kind == mir::ValueKind::PointerLoad || kind == mir::ValueKind::IndexedLoad ||
                 kind == mir::ValueKind::GlobalLoad)) {
                reversed_.insert(from.value);
                reversed_.insert(item.id.value);
            }
        }
        for (const auto& item : source_->values) {
            const bool global = item.kind == mir::ValueKind::GlobalStore;
            if (!global && item.kind != mir::ValueKind::PointerStore) continue;
            const auto stored = item.operands[global ? 0 : 1];
            if (options_.machine_combine && subtarget_.has_feature("fp-graphics") &&
                uses_[stored.value] == 1 && value(stored).kind == K::Cast &&
                value(stored).cast == mir::CastOperation::FloatToSignedInteger && bits_of(stored) == 32 &&
                access_alignment(item, value(stored).type) >= 4) {
                converted_words_.emplace(stored.value, new_floating(64));
                continue;
            }
            const auto data = viewed(stored);
            if (uses_[data.value] != 1 || !swaps(data) || reversed_.contains(data.value)) continue;
            for (auto id = stored;; id = value(id).operands[0]) {
                fused_.insert(id.value);
                if (id == data) break;
            }
            swapped_stores_.emplace(item.id.value, value(data).operands[0]);
        }
    }

    void prepare(const hir::Function& entity) override {
        binds_data_base_ = entity.naked && std::ranges::any_of(source_->slots, [&](const auto& slot) {
            return slot.physical_location && std::ranges::any_of(options_.data_bases, [&](const auto& base) {
                return physical_register(*slot.physical_location) == physical_register(base.base);
            });
        });
        count_uses();
        if (!entity.naked && options_.machine_combine && options_.optimize_for == OptimizationGoal::Speed)
            carry_steps_ = mir::recognize_carry_steps(*source_, hir_, subtarget_,
                [](const Subtarget&, unsigned width, bool) { return width == 32; },
                [](const auto&, const auto&, const auto&) { return false; });
        find_fused_comparisons();
        find_indexed_accesses();
        if (!entity.naked && options_.machine_combine && options_.register_allocation &&
            subtarget_.has_feature("hard-float")) find_float_accesses();
        if (options_.machine_combine && floating_reassociation(options_) && options_.finite_math_only &&
            !options_.floating_environment.traps && subtarget_.has_feature("fp-graphics"))
            find_inverse_roots();
        if (subtarget_.has_feature("paired")) find_conversions();
        if (!vector_parts_.empty()) find_pair_copies();
        if (gqr_ && accesses_ && options_.tree_loop_vectorize && !conversions_.empty()) pair_conversions();
        // A boolean used only for control flow need never enter a GPR.
        // Follow inverted tests too, counting each MIR edge just once.
        auto remaining = uses_;
        const auto consume = [&](mir::ValueId id) {
            while (--remaining[id.value] == 0) {
                if (carry_steps_.suppressed.contains(id.value)) break;
                const auto& item = value(id);
                if ((item.kind == mir::ValueKind::Intrinsic && item.intrinsic == mir::IntrinsicOperation::Expect) ||
                    (item.kind == mir::ValueKind::Cast && (item.cast == mir::CastOperation::ZeroExtend ||
                                                           item.cast == mir::CastOperation::SignExtend) &&
                     !lives_in_pair(item.type))) {
                    fused_.insert(id.value);
                    id = item.operands[0];
                    continue;
                }
                if (item.kind == mir::ValueKind::Binary && mir::is_comparison(item.binary) &&
                    !lives_in_floating(value(item.operands[0]).type)) {
                    fused_.insert(id.value);
                    break;
                }
                if (!unary_is(id, mir::UnaryOperation::IsZero) ||
                    lives_in_floating(value(item.operands[0]).type)) break;
                fused_.insert(id.value);
                id = item.operands[0];
            }
        };
        for (const auto& block : source_->blocks) {
            if (options_.compare_select_fusion) for (auto id : block.values) {
                const auto& item = value(id);
                if (item.kind == mir::ValueKind::Select) consume(item.operands[0]);
            }
            if (options_.compare_branch_fusion && block.terminator.kind == mir::TerminatorKind::ConditionalBranch)
                consume(*block.terminator.value);
        }
        if (!entity.naked) find_extending_loads();
    }
    bool absorbed(mir::ValueId id) const override { return fused_.contains(id.value); }
    bool compared_type(hir::TypeId) const override { return true; }
    bool implicit_argument(Instruction& call, std::string_view name, std::uint64_t n) override {
        if (name != "cr1eq") return false;
        const auto field = hard(65, 4);
        define(n ? Opcode::Creqv : Opcode::Crxor, field, {}, {6, 6, 6});
        call.uses.push_back(field);
        return true;
    }
    // Conversions in one block can share the exponent word until
    // something else uses the private transfer slot.
    std::optional<machine::BlockId> exponent_block_;
    Address transfer_slot() {
        exponent_block_.reset();
        if (!transfer_) transfer_ = temporary_slot(8, 8, "$transfer", location_);
        return Address::in_slot(*transfer_);
    }
    std::optional<machine::StackSlotId> transfer_;

    void move(Register to, Register from) override {
        if (floating_register(to) == floating_register(from)) return copy(to, from);
        const auto slot = transfer_slot();
        store(from, slot, 4);
        load_bytes(to, slot, 4, false, false);
    }
    void constant(Register to, std::uint64_t bits) override {
        define(Opcode::MovImmediate, to, {}, {static_cast<std::uint32_t>(bits)});
    }
    void floating_constant(Register to, std::uint64_t bits) override {
        if (to.mode.bits == 32) bits &= 0xffffffff;
        const machine::LiteralPoolOperand pool{{bits, 0, to.mode, false}, {}, 0, machine::LiteralPoolKind::Floating};
        if (options_.position_independent) {
            const auto address = got_load(pool);
            load_bytes(to, Address::at(address), to.mode.bits / 8, false, false);
            return;
        }
        const auto* area = native::literal_data_base(options_, to.mode.bits / 8);
        const auto base = area && !binds_data_base_ ? hard(*physical_register(area->base)) : high(pool);
        auto& load = define(to.mode.bits == 32 ? Opcode::Lfs : Opcode::Lfd, to, {base});
        // Only the address is variable. The literal itself is immutable.
        load.operands.push_back(pool);
    }
    void join_pair(Register to, Register low, Register high) override {
        load_pair(to, low, high);
    }
    void load_pair(Register to, Register low, std::optional<Register> high) {
        const auto slot = transfer_slot();
        if (high) store(*high, slot, 4);
        store(low, advanced(slot, 4, 4), 4);
        load_bytes(to, slot, 8, false, false);
    }
    void split_pair(Register low, Register high, Register from) override {
        const auto slot = transfer_slot();
        store(from, slot, 8);
        load_bytes(high, slot, 4, false, false);
        load_bytes(low, advanced(slot, 4, 4), 4, false, false);
    }
    std::optional<Register> vector_piece(Register, const ValuePiece&) override { return {}; }
    void compose_vector(Register, const std::vector<std::pair<Register, const ValuePiece*>>&) override {
        unsupported(location_, "vector values");
    }
    void quantized_access(Register data, Address a, bool read, unsigned gqr, bool single, bool vol) {
        auto insn = target(read ? Opcode::PsqL : Opcode::PsqSt);
        if (read) insn.defs = {data};
        else {
            insn.uses = {data};
            insn.operands = {register_operand(data)};
        }
        insn.may_load = read;
        insn.may_store = !read;
        insn.has_side_effects = vol;
        // A low-half relocation is 16 bits and cannot be put in a DQ field.
        if (a.kind == Address::Kind::Symbol) a = Address::at(address_register(a));
        if (a.kind == Address::Kind::Base && !fits(Opcode::PsqL, a.offset))
            a = Address::indexed(a.base, constant(32, static_cast<std::uint32_t>(a.offset)), 0);
        append_address(insn, a);
        insn.operands.push_back(immediate_operand(single));
        insn.operands.push_back(immediate_operand(gqr));
        emit(std::move(insn));
    }

    struct Conversion {
        mir::ValueId scalar;
        unsigned gqr;
        std::optional<Register> pair;
        mir::ValueId high{};
    };
    std::unordered_map<unsigned, Conversion> conversions_;

    // Scaling is exact throughout the integer formats' range. GQR load
    // scales divide by the power of two, while store scales multiply.
    std::optional<std::pair<mir::ValueId, int>> scaled(const V& product) const {
        if (product.kind != K::Binary || product.binary != B::Multiply ||
            !is_floating(hir_, product.type) || bits_of(product.id) != 32) return {};
        for (unsigned side = 0; side < 2; ++side) {
            const auto& factor = value(product.operands[side]);
            if (factor.kind != K::ConstantFloating || (factor.integer & 0x807fffff)) continue;
            const auto power = static_cast<int>((factor.integer >> 23) & 255) - 127;
            return std::pair{product.operands[1 - side], power};
        }
        return {};
    }
    void converting_read(const V& result, const V& cast, int scale) {
        using C = mir::CastOperation;
        if (cast.kind != K::Cast || (cast.cast != C::SignedIntegerToFloat && cast.cast != C::UnsignedIntegerToFloat) ||
            bits_of(cast.id) != 32 || (cast.id != result.id && uses_[cast.id.value] != 1)) return;
        const auto& read = value(cast.operands[0]);
        if ((read.kind != K::PointerLoad && read.kind != K::IndexedLoad && read.kind != K::GlobalLoad) ||
            uses_[read.id.value] != 1 || access_alignment(read, read.type) * 8 < bits_of(read.id)) return;
        const auto gqr = integer_gqr(subtarget_, true, bits_of(read.id), cast.cast == C::SignedIntegerToFloat, scale);
        if (!gqr || (cast.id == result.id && conversions_.contains(read.id.value))) return;
        conversions_.insert_or_assign(read.id.value, Conversion{result.id, *gqr, {}});
        fused_.insert(cast.id.value);
        fused_.insert(result.id.value);
    }
    // A clamp to the destination's exact range makes even an intermediate
    // i32 conversion redundant: narrowing cannot wrap on this path.
    bool clamped_store(const V& store, const V& cast) {
        using C = mir::CastOperation;
        if (cast.kind != K::Cast || cast.cast != C::Truncate || uses_[cast.id.value] != 1 ||
            !options_.machine_combine || mir::exception_behavior(*source_, hir_, options_.floating_environment) !=
                                          floating::ExceptionBehavior::Ignore) return false;
        const auto& word = value(cast.operands[0]);
        if (word.kind != K::Cast || word.cast != C::FloatToSignedInteger || bits_of(word.id) != 32 ||
            uses_[word.id.value] != 1 || bits_of(word.operands[0]) != 32) return false;
        const auto bits = bits_of(cast.id);
        const bool sign = is_signed_integer(hir_, cast.type);
        const auto gqr = integer_gqr(subtarget_, false, bits, sign);
        if (!gqr || access_alignment(store, cast.type) * 8 < bits) return false;
        const int limit = 1 << (bits - sign);
        const auto bound = [&](const V& select, B operation, int endpoint, unsigned uses) {
            if (select.kind != K::Select || uses_[select.id.value] != uses) return false;
            const auto& cmp = value(select.operands[0]);
            const auto& constant = value(select.operands[1]);
            return cmp.kind == K::Binary && cmp.binary == operation && uses_[cmp.id.value] == 1 &&
                   cmp.operands[0] == select.operands[2] && cmp.operands[1] == constant.id &&
                   constant.kind == K::ConstantFloating &&
                   constant.integer == std::bit_cast<std::uint32_t>(static_cast<float>(endpoint));
        };
        const auto& upper = value(word.operands[0]);
        if (!bound(upper, B::SignedGreater, limit - 1, 1)) return false;
        const auto& lower = value(upper.operands[2]);
        if (!bound(lower, B::SignedLess, sign ? -limit : 0, 2)) return false;
        for (auto id : {cast.id, word.id, upper.id, upper.operands[0], lower.id, lower.operands[0]})
            fused_.insert(id.value);
        conversions_.emplace(store.id.value, Conversion{lower.operands[2], *gqr, {}});
        return true;
    }
    void find_conversions() {
        using C = mir::CastOperation;
        for (const auto& block : source_->blocks) for (const auto id : block.values) {
            const auto& item = value(id);
            if (item.kind == K::Cast) converting_read(item, item, 0);
            else if (item.kind == K::Binary) {
                if (const auto scale = scaled(item)) converting_read(item, value(scale->first), -scale->second);
            } else if (item.kind == K::PointerStore || item.kind == K::GlobalStore) {
                const auto& cast = value(item.operands.back());
                if (clamped_store(item, cast)) continue;
                // A conversion via a wider integer wraps on narrowing,
                // unlike a saturating store. Match only a direct cast.
                if (cast.kind != K::Cast ||
                    (cast.cast != C::FloatToSignedInteger && cast.cast != C::FloatToUnsignedInteger)) continue;
                const auto bits = bits_of(cast.id);
                const bool sign = cast.cast == C::FloatToSignedInteger;
                auto input = cast.operands.front();
                if (bits_of(input) != 32 || access_alignment(item, cast.type) * 8 < bits) continue;
                auto gqr = integer_gqr(subtarget_, false, bits, sign);
                if (const auto scale = scaled(value(input))) {
                    if (const auto q = integer_gqr(subtarget_, false, bits, sign, scale->second)) {
                        input = scale->first;
                        gqr = q;
                    }
                }
                if (!gqr) continue;
                conversions_.emplace(id.value, Conversion{input, *gqr, {}});
                if (uses_[cast.id.value] == 1) fused_.insert(cast.id.value);
            }
        }
    }

    void pair_conversions() {
        for (const auto& block : source_->blocks) {
            std::optional<mir::ValueId> last;
            for (const auto id : block.values) {
                const auto& item = value(id);
                if (!item.effect_input && !item.effect_output) continue;
                const auto previous = last;
                last.reset();
                if (!conversions_.contains(id.value) || item.is_volatile_access ||
                    (item.kind != K::PointerLoad && item.kind != K::PointerStore)) continue;
                last = id;
                if (!previous || value(*previous).kind != item.kind) continue;
                auto& first = conversions_.at(previous->value);
                const auto& second = conversions_.at(id.value);
                if (first.gqr != second.gqr) continue;
                auto low = accesses_->access(value(*previous));
                const auto high = accesses_->access(item);
                if (!low || !high || low->address.offset > INT64_MAX - 2) continue;
                low->address.offset += static_cast<std::int64_t>(low->size);
                if (low->address != high->address) continue;
                if (item.kind == K::PointerLoad) {
                    first.pair = new_floating(pair_bits);
                    first.high = second.scalar;
                    loaded_lanes_[first.scalar.value] = {*first.pair, false};
                    loaded_lanes_[first.high.value] = {*first.pair, true};
                } else {
                    const auto a = scalar(first.scalar), b = scalar(second.scalar);
                    if (a.second || !b.second || a.data != b.data) continue;
                    first.pair = a.data;
                }
                fused_.insert(id.value);
                last.reset();
            }
        }
    }

    // A cycle of phis and lane moves is safe if all its inputs are safe.
    bool non_denormal(mir::ValueId id, std::unordered_set<unsigned>& seen) const {
        if (!seen.insert(id.value).second) return true;
        const auto& item = value(id);
        const auto safe = [&](mir::ValueId source) { return non_denormal(source, seen); };
        switch (item.kind) {
        case K::ConstantFloating:
            return (item.integer & 0x7f800000) || !(item.integer & 0x007fffff);
        case K::Binary: return options_.floating_environment.flush_denormal_results;
        case K::Cast:
            if (item.cast == mir::CastOperation::Reinterpret) {
                const auto type = value(item.operands[0]).type;
                return (native::interfaces::is_vector(hir_, type) || is_floating(hir_, type)) && safe(item.operands[0]);
            }
            return item.cast == mir::CastOperation::SignedIntegerToFloat ||
                   item.cast == mir::CastOperation::UnsignedIntegerToFloat ||
                   options_.floating_environment.flush_denormal_results;
        case K::Unary: case K::Splat: case K::ExtractElement: return safe(item.operands[0]);
        case K::InsertElement: return safe(item.operands[0]) && safe(item.operands[2]);
        case K::Select: return safe(item.operands[1]) && safe(item.operands[2]);
        case K::Intrinsic:
            if (mir::is_permutation(item)) return std::ranges::all_of(item.operands, safe);
            return item.intrinsic == mir::IntrinsicOperation::SelectNonnegative &&
                   safe(item.operands[1]) && safe(item.operands[2]);
        case K::Phi:
            return std::ranges::all_of(item.incoming, [&](const auto& input) { return safe(input.value); });
        default: return false;
        }
    }
    void vector_memory(mir::ValueId id, Address base, bool read, unsigned, bool vol = false) override {
        const auto& parts = vector_parts_.at(id.value);
        std::unordered_set<unsigned> seen;
        const bool packed = read || non_denormal(id, seen);
        if (parts.size() > 1 && (base.kind == Address::Kind::Indexed || base.kind == Address::Kind::Symbol))
            base = Address::at(address_register(base));
        for (unsigned n = 0; n < parts.size(); ++n) {
            const auto at = advanced(base, n * 8, 8);
            const auto data = parts[n];
            if (data.mode.bits == 64) {
                if (read) load_bytes(data, at, 8, false, vol);
                else store(data, at, 8, 4, vol);
            } else if (packed) quantized_access(data, at, read, *gqr_, false, vol);
            else {
                store(data, at, 4, 4, vol);
                const auto second = compute_floating(Opcode::PsMerge11, 32, {data, data});
                store(second, advanced(at, 4, 4), 4, 4, vol);
            }
        }
    }
    Register part(mir::ValueId id, unsigned n) const { return vector_parts_.at(id.value)[n]; }
    struct Lane { Register data; bool second; };
    std::unordered_map<unsigned, Lane> loaded_lanes_;

    mir::ValueId float_source(mir::ValueId id) const {
        while (value(id).kind == K::Cast && value(id).cast == mir::CastOperation::Reinterpret &&
               is_floating(hir_, value(value(id).operands.front()).type))
            id = value(id).operands.front();
        return id;
    }

    std::unordered_map<unsigned, mir::ValueId> inverse_roots_;

    std::unordered_map<unsigned, std::pair<mir::ValueId, mir::ValueId>> paired_roots_;

    void find_inverse_roots() {
        const auto root = [&](const V& v) {
            return v.kind == K::Intrinsic && v.intrinsic == mir::IntrinsicOperation::Sqrt && uses_[v.id.value] == 1;
        };
        for (const auto& block : source_->blocks) for (auto id : block.values) {
            const auto& item = value(id);
            if (item.kind != K::Binary || item.binary != B::SignedDivide) continue;
            const auto& divisor = value(item.operands[1]);
            if (root(divisor)) {
                fused_.insert(divisor.id.value);
                inverse_roots_.emplace(id.value, divisor.operands[0]);
                continue;
            }
            // SLP can already have paired the divisions and built the
            // denominator by inserting a second root into a splat.
            if (divisor.kind != K::InsertElement || hir_.type(divisor.type).lanes != 2 ||
                uses_[divisor.id.value] != 1 || constant_of(divisor.operands[1]) != 1) continue;
            const auto& first = value(divisor.operands[0]);
            if (first.kind != K::Splat || uses_[first.id.value] != 1) continue;
            const auto& x = value(first.operands[0]);
            const auto& y = value(divisor.operands[2]);
            if (!root(x) || !root(y)) continue;
            for (auto part : {divisor.id, first.id, x.id, y.id}) fused_.insert(part.value);
            paired_roots_.emplace(id.value, std::pair{x.operands[0], y.operands[0]});
        }
    }

    bool lower_combined(const V& item) override {
        if (const auto it = loaded_lanes_.find(item.id.value); it != loaded_lanes_.end()) {
            const auto [data, second] = it->second;
            if (!second) {
                quantized_access(data, address_of(item.operands[0], 8), true, *gqr_, false, false);
                copy(reg(item.id), data);
            } else define(Opcode::PsMerge11, reg(item.id), {data, data});
            return true;
        }
        return false;
    }

    Lane scalar(mir::ValueId id) {
        id = float_source(id);
        if (const auto it = loaded_lanes_.find(id.value); it != loaded_lanes_.end()) return it->second;
        const auto& item = value(id);
        if (item.kind == K::ExtractElement) {
            const auto lane = constant_of(item.operands[1]);
            if (lane && *lane < hir_.type(value(item.operands[0]).type).lanes)
                return {part(item.operands[0], static_cast<unsigned>(*lane / 2)), bool(*lane % 2)};
        }
        return {reg(id), false};
    }
    void merge(Register to, Lane a, Lane b) {
        const auto op = a.second ? (b.second ? Opcode::PsMerge11 : Opcode::PsMerge10)
                                 : (b.second ? Opcode::PsMerge01 : Opcode::PsMerge00);
        if (op == Opcode::PsMerge01 && a.data == b.data) copy(to, a.data);
        else define(op, to, {a.data, b.data});
    }
    void vector_lane(const V& item, bool insert) {
        const auto input = item.operands[0], index = item.operands[1];
        const auto lane = constant_of(index);
        if (!lane || *lane >= hir_.type(value(input).type).lanes) {
            const auto slot = vector_slot(input, true);
            const auto base = slot_address(slot, 0);
            const auto offset = shift_left(promoted(index, false), 2, 32);
            const auto at = Address::indexed(base, offset, 0);
            if (insert) {
                store(reg(item.operands[2]), at, 4);
                vector_memory(item.id, Address::in_slot(slot), true, 16);
            } else load_bytes(reg(item.id), at, 4, false, false);
            return;
        }
        const auto& parts = vector_parts_.at(input.value);
        const auto src = parts[*lane / 2];
        if (!insert) {
            if (*lane % 2) define(Opcode::PsMerge11, reg(item.id), {src, src});
            else copy(reg(item.id), src);
            return;
        }
        const auto added = scalar(item.operands[2]);
        for (unsigned n = 0; n < parts.size(); ++n) {
            const auto to = part(item.id, n);
            if (n != *lane / 2) copy(to, parts[n]);
            else if (value(input).kind == K::Splat) {
                const auto other = scalar(value(input).operands.front());
                if (*lane % 2) merge(to, other, added);
                else merge(to, added, other);
            } else if (*lane % 2) merge(to, {src, false}, added);
            else merge(to, added, {src, true});
        }
    }

    void pair_product(Register to, const V& product, unsigned n, Opcode op, std::optional<Register> addend) {
        const auto source = [&](mir::ValueId id) {
            while (value(id).kind == K::Cast && vector_parts_.contains(value(id).operands[0].value))
                id = value(id).operands[0];
            return id;
        };
        auto a = source(product.operands[0]), b = source(product.operands[1]);
        const auto factor = [&](mir::ValueId id) -> std::optional<Lane> {
            const auto& item = value(id);
            if (item.kind == K::Splat) return scalar(item.operands[0]);
            if (mir::is_permutation(item) && item.operands.size() == 1) {
                const auto mask = mir::permutation_mask(item);
                if (mask[0] == mask[1]) return Lane{part(item.operands[0], 0), mask[0] != 0};
            }
            return {};
        };
        if (factor(a)) std::swap(a, b);
        const auto left = part(a, n);
        auto right = part(b, n);
        if (const auto lane = factor(b); lane && (op == Opcode::PsMul || op == Opcode::PsMadd)) {
            right = lane->data;
            if (addend) op = lane->second ? Opcode::PsMadds1 : Opcode::PsMadds0;
            else op = lane->second ? Opcode::PsMuls1 : Opcode::PsMuls0;
        }
        if (addend) define(op, to, {left, right, *addend});
        else define(op, to, {left, right});
    }
    bool pair_contract(Register to, const V& item, unsigned n, bool negate) {
        if (!floating_contraction(options_) || item.kind != K::Binary ||
            (item.binary != B::Add && item.binary != B::Subtract)) return false;
        for (unsigned side = 0; side < 2; ++side) {
            const auto& product = value(item.operands[side]);
            if (product.kind != K::Binary || product.binary != B::Multiply || uses_[product.id.value] != 1) continue;
            const bool negative = negate != (side && item.binary == B::Subtract);
            const auto op = item.binary == B::Add ? (negative ? Opcode::PsNmadd : Opcode::PsMadd)
                                                  : (negative ? Opcode::PsNmsub : Opcode::PsMsub);
            pair_product(to, product, n, op, part(item.operands[1 - side], n));
            return true;
        }
        return false;
    }
    void lower_vector_parts(const V& item) override {
        if (lower_vector_transfer(item)) return;
        if (item.kind == K::ExtractElement || item.kind == K::InsertElement)
            return vector_lane(item, item.kind == K::InsertElement);
        if (!vector_parts_.contains(item.id.value)) return unsupported(item.location, "this pair operation");
        const auto& parts = vector_parts_.at(item.id.value);
        for (unsigned n = 0; n < parts.size(); ++n) {
            const auto to = parts[n];
            const auto input = [&](unsigned i) { return part(item.operands[i], n); };
            switch (item.kind) {
            case K::Undefined: emit(machine::implicit_def(to, item.location)); break;
            case K::Splat: {
                const auto lane = scalar(item.operands[0]);
                merge(to, lane, lane);
                break;
            }
            case K::Cast:
                if (!vector_parts_.contains(item.operands.front().value))
                    return unsupported(item.location, "this conversion to a vector");
                copy(to, input(0));
                break;
            case K::Select: choose(item.operands[0], {{to, input(1), input(2)}}); break;
            case K::Intrinsic:
                if (mir::is_permutation(item)) {
                    const auto mask = mir::permutation_mask(item);
                    const auto plan = subtarget_.lane_permutation({32, true, {mask.data(), 2}});
                    if (parts.size() != 1 || !plan) return unsupported(item.location, "this pair permutation");
                    if (plan->steps.empty()) copy(to, input(0));
                    else {
                        const auto& step = plan->steps.front();
                        merge(to, {input(step.left), bool(step.immediate & 2)},
                                  {input(step.right), bool(step.immediate & 1)});
                    }
                    break;
                }
                if (item.intrinsic != mir::IntrinsicOperation::SelectNonnegative)
                    return unsupported(item.location, "this paired intrinsic");
                define(Opcode::PsSel, to, {input(0), input(1), input(2)});
                break;
            case K::Unary:
                if (!pair_contract(to, value(item.operands[0]), n, true))
                    define(Opcode::PsNeg, to, {input(0)});
                break;
            case K::Binary:
                if (pair_contract(to, item, n, false)) break;
                switch (item.binary) {
                case B::Add: define(Opcode::PsAdd, to, {input(0), input(1)}); break;
                case B::Subtract: define(Opcode::PsSub, to, {input(0), input(1)}); break;
                case B::Multiply: pair_product(to, item, n, Opcode::PsMul, {}); break;
                case B::SignedDivide:
                    if (const auto it = paired_roots_.find(item.id.value); it != paired_roots_.end()) {
                        const auto [x, y] = it->second;
                        const auto pair = new_floating(pair_bits);
                        merge(pair, scalar(x), scalar(y));
                        const auto inverse = inverse_root(pair, pair_bits);
                        const auto& numerator = value(item.operands[0]);
                        if (numerator.kind == K::Splat && floating_one(numerator.operands[0])) copy(to, inverse);
                        else define(Opcode::PsMul, to, {input(0), inverse});
                    } else define(Opcode::PsDiv, to, {input(0), input(1)});
                    break;
                default: return unsupported(item.location, "this paired arithmetic operation");
                }
                break;
            default: return unsupported(item.location, "this vector operation");
            }
        }
    }
    void barrier() {
        auto sync = target(Opcode::Sync);
        sync.has_side_effects = true;
        emit(std::move(sync));
    }
    void lower_atomic(const V& item) override {
        using A = mir::AtomicOperation;
        const bool ordered = item.memory_order != MemoryOrder::Relaxed;
        if (item.atomic == A::ThreadFence || item.atomic == A::SignalFence) {
            if (ordered) barrier();
            return;
        }
        const auto type = *hir_.type(value(item.operands[0]).type).pointee;
        const auto bits = std::max(8U, type_bits(hir_, type));
        if (bits != 8 && bits != 16 && bits != 32) {
            unsupported(item.location, "this atomic width");
            return;
        }
        if (ordered) barrier();
        const auto address = Address::at(reg(item.operands[0]));
        if (item.atomic == A::Load) {
            load_bytes(reg(item.id), address, bits / 8, false, true);
        } else if (item.atomic == A::Store) {
            store(reg(item.operands[1]), address, bits / 8, bits / 8, true);
        } else {
            auto rmw = target(Opcode::Atomic);
            const auto result = reg(item.id);
            const auto to = floating_register(result) ? new_register(32) : result;
            rmw.defs = {to};
            for (auto id : item.operands) rmw.uses.push_back(general(reg(id)));
            rmw.operands = {immediate_operand(static_cast<unsigned>(item.atomic)), immediate_operand(bits),
                            immediate_operand(static_cast<unsigned>(item.binary))};
            rmw.may_load = rmw.may_store = rmw.has_side_effects = true;
            emit(std::move(rmw));
            if (to != result) move(result, to);
        }
        if (ordered) barrier();
    }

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
    // The register that reaches an address in a small object. One outside
    // the object may lie beyond the area.
    std::optional<Register> small_base(const machine::SymbolOperand& symbol) const {
        if (!symbol.object || binds_data_base_) return {};
        const auto& object = hir_.object(*symbol.object);
        if (!object.data_base || symbol.addend < 0 || symbol.addend * 8 > type_bits(hir_, object.type)) return {};
        return hard(*physical_register(options_.data_bases[*object.data_base].base));
    }
    Register symbol_base(const machine::SymbolOperand& symbol) {
        const auto base = small_base(symbol);
        return base ? *base : high(symbol);
    }
    void symbol_address(Register to, machine::SymbolOperand symbol, std::optional<std::uint64_t> fixed) override {
        if (fixed) constant(to, *fixed + static_cast<std::uint64_t>(symbol.addend));
        else if (options_.position_independent) {
            const auto offset = std::exchange(symbol.addend, 0);
            const auto base = got_load(symbol);
            copy(to, address_register(Address::at(base, offset)));
        } else {
            const auto base = symbol_base(symbol);
            define(Opcode::Addi, to, {base}).operands.push_back(symbol);
        }
    }
    void block_address(Register to, std::uint32_t block) override {
        const auto label = block_operand(block);
        if (options_.position_independent) return copy(to, got_load(label));
        const auto base = high(label);
        define(Opcode::Addi, to, {base}).operands.push_back(label);
    }
    bool calls_through_register(const hir::Function& callee) const override {
        return callee.fixed_address || options_.code_model == CodeModel::Large;
    }
    std::optional<Register> got_;
    Register got_load(const machine::Operand& symbol) {
        const auto base = got_pointer();
        const auto to = new_register(32);
        auto& load = define(Opcode::GotLoad, to, {base});
        load.may_load = true;
        load.operands.push_back(symbol);
        return to;
    }
    Register got_pointer() {
        if (options_.position_independent) {
            if (!got_) got_ = new_register(32);
            return *got_;
        }
        const auto to = new_register(32);
        machine::SymbolOperand base{"_GLOBAL_OFFSET_TABLE_", 0, false, {}};
        base.relocation = got_base;
        symbol_address(to, base, {});
        return to;
    }
    void thread_local_address(Register to, hir::ObjectId id) override {
        const auto& object = hir_.object(id);
        const machine::SymbolOperand symbol{object.link_symbol, 0, false, id};
        if (native::elf_tls_model(object, options_) == native::TlsModel::LocalExec) {
            const auto base = new_register(32);
            define(Opcode::Addis, base, {hard(2)}).operands.push_back(symbol);
            define(Opcode::Addi, to, {base}).operands.push_back(symbol);
        } else {
            const auto got = got_pointer();
            auto& load = define(Opcode::InitialExec, to, {got, hard(2)});
            load.operands.push_back(symbol);
            load.may_load = true;
            // The linker can turn the pair into addis/addi through this register.
            using C = machine::OperandConstraint;
            load.constraints.push_back({C::Role::Def, 0, C::Kind::Subset, 1, {}});
        }
    }
    Address object_address(hir::ObjectId id, std::int64_t offset, unsigned) override {
        const auto& object = hir_.object(id);
        if (object.is_thread_local) {
            const auto to = new_register(32);
            thread_local_address(to, id);
            return Address::at(to, offset);
        }
        if (object.fixed_address)
            return Address::at(constant(32, *object.fixed_address + static_cast<std::uint64_t>(offset)));
        machine::SymbolOperand symbol{object.link_symbol, offset, false, id};
        if (options_.position_independent) {
            symbol.addend = 0;
            return Address::at(got_load(symbol), offset);
        }
        return Address::low(symbol_base(symbol), symbol);
    }
    Address advanced(const Address& address, std::int64_t delta, unsigned) override {
        if (!delta) return address;
        if (address.kind == Address::Kind::Symbol && data_register(address.base)) {
            auto result = address;
            result.symbol.addend += delta;
            if (small_base(result.symbol)) return result;
        }
        if (address.kind == Address::Kind::Slot) return Address::in_slot(address.slot, address.offset + delta);
        auto base = address.base;
        if (address.kind == Address::Kind::Base) delta += address.offset;
        else base = address_register(address);
        return displaced(base, delta);
    }
    Address displaced(Register base, std::int64_t offset) {
        if (fits(offset)) return Address::at(base, offset);
        // A D-form access adds its signed low half to RA. Carry bit 15
        // into addis, including when the high half wraps around.
        const auto bits = static_cast<std::uint32_t>(offset);
        const auto high = static_cast<std::int16_t>((bits + 0x8000u) >> 16);
        if (high) base = compute(Opcode::Addis, 32, {base}, {static_cast<std::uint64_t>(high)});
        return Address::at(base, static_cast<std::int16_t>(bits));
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
        return address_register(displaced(a.base, a.offset));
    }
    Address address_of(mir::ValueId id, unsigned bytes) override {
        const auto& item = value(through_casts(id));
        if (frame_address(item)) return Address::in_slot({item.slot->value});
        if (options_.combine_addresses) {
            if (const auto path = mir::object_offset(*source_, hir_, subtarget_, id, uses_))
                return object_address(path->object, path->bytes, bytes);
            if (item.kind == mir::ValueKind::IndexedAddress)
                return indexed_address(item.operands[0], item.operands[1], element_size(item), bytes);
        }
        return Address::at(reg(id));
    }
    Address indexed_address(mir::ValueId base, mir::ValueId index, std::uint64_t size, unsigned bytes) override {
        if (const auto n = constant_of(index)) {
            auto offset = static_cast<std::int32_t>(*n * size);
            // Combine the field and element displacements before splitting
            // either one into an adjusted high half and a signed low half.
            // An exact high half already takes one addis on the field pointer.
            if (options_.combine_addresses && !fits(offset) && (offset & 0xffff)) {
                const auto& field = value(through_casts(base));
                if (field.kind == K::IndexedAddress) {
                    if (const auto m = constant_of(field.operands[1])) {
                        offset = static_cast<std::int32_t>(*m * element_size(field) + *n * size);
                        base = field.operands[0];
                    }
                }
            }
            return field_address(base, offset, bytes, 30000);
        }
        auto offset = promoted(index, is_signed_integer(hir_, value(index).type));
        if (size != 1) {
            if (std::has_single_bit(size))
                offset = shift_left(offset, static_cast<unsigned>(std::countr_zero(size)), 32);
            else if (size <= 32767)
                offset = compute(Opcode::Mulli, 32, {offset}, {size});
            else {
                const auto scale = constant(32, size);
                offset = compute(Opcode::Mullw, 32, {offset, scale});
            }
        }
        return Address::indexed(reg(base), offset, 0);
    }
    void append_address(Instruction& insn, const Address& a) {
        if (a.kind == Address::Kind::Slot) {
            insn.operands.emplace_back(
                machine::StackSlotOperand{a.slot, static_cast<std::int32_t>(a.offset), machine::i32});
            return;
        }
        if (a.kind == Address::Kind::Base && !fits(a.offset)) {
            append_address(insn, displaced(a.base, a.offset));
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
    void load_bytes(Register to, const Address& a, unsigned bytes, bool sign, bool vol, unsigned = 16) override {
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
    // The 750 accepts unaligned integer words but takes an alignment
    // exception for floating accesses off a word boundary.
    void unaligned_float(Register fp, const Address& memory, unsigned bytes, bool write, bool vol) {
        const auto slot = transfer_slot();
        if (write) store(fp, slot, bytes);
        for (unsigned offset = 0; offset < bytes; offset += 4) {
            const auto word = new_register(32);
            const auto at = advanced(memory, offset, 4);
            const auto temp = advanced(slot, offset, 4);
            load_bytes(word, write ? temp : at, 4, false, !write && vol);
            store(word, write ? at : temp, 4, 4, write && vol);
        }
        if (!write) load_bytes(fp, slot, bytes, false, false);
    }
    void indexed_access(Opcode op, Register data, const Address& a, bool vol) {
        const bool indexed = a.kind == Address::Kind::Indexed;
        const auto at = indexed ? a.index : address_register(a);
        auto insn = target(op);
        const bool write = op == Opcode::Sthbrx || op == Opcode::Stwbrx || op == Opcode::Stfiwx;
        insn.may_load = !write;
        insn.may_store = write;
        insn.has_side_effects = vol;
        if (write) {
            insn.uses = {data};
            insn.operands = {register_operand(data)};
        } else insn.defs = {data};
        if (indexed) insn.uses.push_back(a.base);
        insn.uses.push_back(at);
        insn.operands.push_back(indexed ? register_operand(a.base) : immediate_operand(0));
        insn.operands.push_back(register_operand(at));
        emit(std::move(insn));
    }
    Register insert_field(Register base, Register from, unsigned rotation, unsigned first, unsigned last) {
        const auto to = new_register(32);
        auto& insn = define(Opcode::Rlwimi, to, {from}, {rotation, first, last});
        insn.uses.push_back(base);
        insn.ties = {{0, 1}};
        return to;
    }
    void swap_bytes(Register to, Register from, unsigned bits) {
        const auto first = new_register(32);
        if (bits == 16) {
            rotate(first, from, 24, 24, 31);
            copy(to, insert_field(first, from, 8, 16, 23));
        } else {
            rotate(first, from, 8, 0, 31);
            const auto outer = insert_field(first, from, 24, 0, 7);
            copy(to, insert_field(outer, from, 24, 16, 23));
        }
    }
    void load(const V& item, Register to, const Address& a, unsigned bytes) override {
        if (const auto it = conversions_.find(item.id.value); it != conversions_.end()) {
            const auto& c = it->second;
            if (!c.pair) return quantized_access(reg(c.scalar), a, true, c.gqr, true, item.is_volatile_access);
            quantized_access(*c.pair, a, true, c.gqr, false, false);
            copy(reg(c.scalar), *c.pair);
            define(Opcode::PsMerge11, reg(c.high), {*c.pair, *c.pair});
            return;
        }
        if (const auto it = float_accesses_.find(item.id.value); it != float_accesses_.end())
            return load_bytes(reg(it->second), a, 4, false, item.is_volatile_access);
        if (reversed_.contains(item.id.value))
            indexed_access(bytes == 2 ? Opcode::Lhbrx : Opcode::Lwbrx, to, a, item.is_volatile_access);
        else if (floating_register(to) && access_alignment(item, item.type) < 4)
            unaligned_float(to, a, bytes, false, item.is_volatile_access);
        else load_bytes(to, a, bytes, false, item.is_volatile_access);
    }
    void store_value(const V& item, mir::ValueId data, const Address& a) override {
        if (const auto it = conversions_.find(item.id.value); it != conversions_.end()) {
            const auto& c = it->second;
            const auto source = c.pair ? *c.pair : reg(c.scalar);
            return quantized_access(source, a, false, c.gqr, !c.pair, item.is_volatile_access);
        }
        if (const auto it = float_accesses_.find(item.id.value); it != float_accesses_.end())
            return store(reg(it->second), a, 4, 4, item.is_volatile_access);
        if (const auto it = converted_words_.find(data.value); it != converted_words_.end())
            return indexed_access(Opcode::Stfiwx, it->second, a, item.is_volatile_access);
        const auto bytes = (bits_of(data) + 7) / 8;
        if (const auto swap = swapped_stores_.find(item.id.value); swap != swapped_stores_.end()) {
            const auto op = bytes == 2 ? Opcode::Sthbrx : Opcode::Stwbrx;
            indexed_access(op, reg(swap->second), a, item.is_volatile_access);
            return;
        }
        const auto from = reg(data);
        if (floating_register(from) && access_alignment(item, value(data).type) < 4)
            unaligned_float(from, a, bytes, true, item.is_volatile_access);
        else store(from, a, bytes, 1, item.is_volatile_access);
    }
    Instruction word_load(Register to, machine::StackSlotOperand from) const override {
        auto insn = target(Opcode::Lwz);
        insn.defs = {to};
        insn.operands = {from};
        insn.may_load = true;
        return insn;
    }
    std::optional<machine::TargetOpcodeId> variadic_save(std::uint32_t unit, unsigned bits, SourceLocation) override {
        // The va_list layout still reserves a floating save area under
        // soft float. All unnamed arguments use GPRs or the stack.
        if (floating(unit) && !subtarget_.has_feature("hard-float")) return {};
        return access(false, floating(unit), bits / 8);
    }
    unsigned word_copy_limit() const override { return 12; }
    unsigned word_copy_minimum() const override { return 6; }
    machine::TargetOpcodeId word_copy_opcode() const override { return Opcode::WordCopy; }
    unsigned copy_unit() const override { return 4; }
    unsigned assumed_alignment(unsigned) const override { return 4; }
    void fill_copy_loop(const Instruction& item, machine::Block& before, machine::Block& loop,
                        machine::BlockId done) override {
        indexed_copy_loop(item, before, loop, done, Opcode::Addi, Opcode::Cmpw, cr(), Ne);
    }

    std::optional<std::uint32_t> word_constant(mir::ValueId id, bool sign = false) const {
        const auto bits = constant_of(id);
        if (!bits) return {};
        const auto shift = 32 - std::min(32U, bits_of(id));
        const auto word = static_cast<std::uint32_t>(*bits) << shift;
        if (sign) return static_cast<std::int32_t>(word) >> shift;
        return word >> shift;
    }
    void with_carry(Instruction& i, bool input) {
        if (input) i.uses.push_back(hard(ca));
        i.defs.push_back(hard(ca));
    }
    mir::CarrySelection carry_steps_;
    bool lower_carry(mir::ValueId id) override {
        if (carry_steps_.steps.empty()) return false;
        if (carry_steps_.suppressed.contains(id.value)) return true;
        const auto found = carry_steps_.steps.find(id.value);
        if (found == carry_steps_.steps.end()) return false;
        const auto& step = found->second;
        if (!step.input_in_flags) {
            const auto input = reg(step.input);
            const auto tmp = new_register(32);
            if (step.subtract) with_carry(define(Opcode::Subfic, tmp, {input}, {0}), false);
            else with_carry(define(Opcode::Addic, tmp, {input}, {~std::uint64_t{0}}), false);
        }
        const auto x = reg(step.left), y = reg(step.right);
        if (step.subtract) with_carry(define(Opcode::Subfe, reg(id), {y, x}), true);
        else with_carry(define(Opcode::Adde, reg(id), {x, y}), true);
        if (step.tail) {
            const auto& tail = *step.tail;
            const auto hi = tail.low ? wide_.at(tail.result.value).second : reg(tail.result);
            if (tail.low) {
                const auto lo = wide_.at(tail.result.value).first;
                with_carry(define(Opcode::Addze, lo, {reg(*tail.low)}), true);
            }
            if (tail.addend)
                with_carry(define(Opcode::Adde, hi, {reg(tail.high), reg(*tail.addend)}), true);
            else
                with_carry(define(Opcode::Addze, hi, {reg(tail.high)}), true);
        } else if (!step.output_in_flags) {
            const auto tmp = new_register(32);
            if (step.subtract) {
                with_carry(define(Opcode::Subfe, tmp, {x, x}), true);
                define(Opcode::Neg, reg(step.output), {tmp});
            } else {
                constant(tmp, 0);
                with_carry(define(Opcode::Addze, reg(step.output), {tmp}), true);
            }
        }
        return true;
    }

    bool lower_pair_arithmetic(const V& item) override {
        using C = mir::CastOperation;
        if (item.kind == mir::ValueKind::Cast &&
            (item.cast == C::SignedIntegerToFloat || item.cast == C::UnsignedIntegerToFloat)) {
            // Both halves convert exactly. Only the final addition rounds.
            const auto [lo, hi] = wide_.at(item.operands[0].value);
            const auto upper = from_int(hi, item.cast == C::SignedIntegerToFloat, true);
            const auto lower = from_int(lo, false);
            define(Opcode::Fadd, reg(item.id), {upper, lower});
            return true;
        }
        if (item.kind == mir::ValueKind::Unary && item.unary == mir::UnaryOperation::Negate) {
            const auto [x, xh] = wide_.at(item.operands[0].value);
            const auto [lo, hi] = wide_.at(item.id.value);
            with_carry(define(Opcode::Subfic, lo, {x}, {0}), false);
            with_carry(define(Opcode::Subfze, hi, {xh}), true);
            return true;
        }
        if (item.kind != mir::ValueKind::Binary) return false;
        const auto op = item.binary;
        if (mir::is_comparison(op)) {
            boolean(reg(item.id), item);
            return true;
        }
        if (op != B::Add && op != B::Subtract) return false;
        const auto [left, right] = ordered_operands(item);
        const auto [a, ah] = wide_.at(left.value);
        const auto [b, bh] = wide_.at(right.value);
        const auto [lo, hi] = wide_.at(item.id.value);
        if (const auto n = constant_of(right)) {
            const auto addend = op == B::Add ? *n : -*n;
            const auto low = static_cast<std::int32_t>(addend);
            const auto high = static_cast<std::uint32_t>(addend >> 32);
            if (!low) {
                copy(lo, a);
                immediate(B::Add, hi, ah, high);
                return true;
            }
            if (high == 0 || high == ~0U) {
                if (fits(low))
                    with_carry(define(Opcode::Addic, lo, {a}, {static_cast<std::uint64_t>(low)}), false);
                else if (op == B::Add)
                    with_carry(define(Opcode::Addc, lo, {a, b}), false);
                else
                    with_carry(define(Opcode::Subfc, lo, {b, a}), false);
                with_carry(define(high ? Opcode::Addme : Opcode::Addze, hi, {ah}), true);
                return true;
            }
        }
        if (op == B::Subtract) {
            const auto n = constant_of(left);
            if (n && (*n >> 32) == 0 && fits(static_cast<std::int32_t>(*n))) {
                const auto k = static_cast<std::uint64_t>(static_cast<std::int32_t>(*n));
                with_carry(define(Opcode::Subfic, lo, {b}, {k}), false);
                with_carry(define(Opcode::Subfze, hi, {bh}), true);
            } else {
                with_carry(define(Opcode::Subfc, lo, {b, a}), false);
                with_carry(define(Opcode::Subfe, hi, {bh, ah}), true);
            }
        } else {
            with_carry(define(Opcode::Addc, lo, {a, b}), false);
            with_carry(define(Opcode::Adde, hi, {ah, bh}), true);
        }
        return true;
    }
    Register pair_difference(const V& item, bool record) {
        const auto [a, ah] = wide_.at(item.operands[0].value);
        const auto [b, bh] = wide_.at(item.operands[1].value);
        const auto lo = compute(Opcode::Xor, 32, {a, b});
        const auto hi = compute(Opcode::Xor, 32, {ah, bh});
        const auto result = new_register(32);
        auto& i = define(record ? Opcode::OrRecord : Opcode::Or, result, {lo, hi});
        if (record) i.defs.push_back(cr());
        return result;
    }
    unsigned compare(const V& item) {
        const auto op = item.binary;
        if (lives_in_floating(value(item.operands[0]).type)) {
            const auto a = reg(item.operands[0]);
            const auto b = reg(item.operands[1]);
            define(op == B::Equal || op == B::NotEqual ? Opcode::Fcmpu : Opcode::Fcmpo, cr(), {a, b});
            const auto test = condition(op);
            if (test != Le && test != Ge) return test;
            // !GT includes unordered. Only LT or EQ is ordered <=.
            const unsigned bit = test == Le ? Lt : Gt;
            define(Opcode::Cror, cr(), {}, {bit, bit, Eq}).uses = {cr()};
            return bit;
        }
        const bool sign = op == B::SignedLess || op == B::SignedLessEqual ||
                          op == B::SignedGreater || op == B::SignedGreaterEqual;
        const bool equality = op == B::Equal || op == B::NotEqual;
        if (lives_in_pair(value(item.operands[0]).type)) {
            if (equality) pair_difference(item, true);
            else {
                const auto [a, ah] = wide_.at(item.operands[0].value);
                const auto [b, bh] = wide_.at(item.operands[1].value);
                // Either word of a constant can be an immediate of its own.
                const auto n = constant_of(item.operands[1]);
                const auto high = static_cast<std::int32_t>(n.value_or(0) >> 32);
                const auto low = static_cast<std::uint32_t>(n.value_or(0));
                Instruction test = target(Opcode::CmpPair);
                test.defs = {cr()};
                const auto word = [&](Register left, Register right, std::optional<std::int64_t> constant) {
                    test.uses.push_back(left);
                    test.operands.push_back(register_operand(left));
                    if (constant) test.operands.push_back(immediate_operand(static_cast<std::uint64_t>(*constant)));
                    else {
                        test.uses.push_back(right);
                        test.operands.push_back(register_operand(right));
                    }
                };
                const bool fitting = n && (sign ? fits(high) : high >= 0 && high <= 65535);
                word(ah, bh, fitting ? std::optional<std::int64_t>{high} : std::nullopt);
                word(a, b, n && low <= 65535 ? std::optional<std::int64_t>{low} : std::nullopt);
                test.operands.push_back(immediate_operand(sign));
                emit(std::move(test));
            }
            return condition(op);
        }
        auto left = item.operands[0], right = item.operands[1];
        auto test = condition(op);
        if (constant_of(left)) {
            std::swap(left, right);
            if (!equality) test ^= 1;
        }
        const auto a = promoted(left, sign);
        if (const auto n = word_constant(right, sign)) {
            std::int64_t k = *n;
            if (sign || (equality && fits(static_cast<std::int32_t>(*n)))) k = static_cast<std::int32_t>(*n);
            const bool logical = !sign && !(equality && fits(k));
            const auto valid = [&](auto x) { return logical ? x >= 0 && x <= 65535 : fits(x); };
            // Swap the strict and inclusive bounds without wrapping at word limits.
            const auto bound = valid(k) || equality ? k : k + (test == Lt || test == Ge ? -1 : 1);
            if (valid(bound)) {
                define(logical ? Opcode::Cmplwi : Opcode::Cmpwi, cr(), {a}, {static_cast<std::uint64_t>(bound)});
                return bound == k ? test : test ^ 5;
            }
        }
        const auto b = promoted(right, sign);
        define(sign ? Opcode::Cmpw : Opcode::Cmplw, cr(), {a, b});
        return test;
    }
    unsigned set_flags(mir::ValueId id) {
        if (fused_.contains(id.value)) {
            if (value(id).kind == mir::ValueKind::Intrinsic || value(id).kind == mir::ValueKind::Cast)
                return set_flags(value(id).operands[0]);
            if (unary_is(id, mir::UnaryOperation::IsZero)) return set_flags(value(id).operands[0]) ^ 4;
            return compare(value(id));
        }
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
        if (invert && options_.optimize_for != OptimizationGoal::Speed) {
            const auto tmp = new_register(32);
            with_carry(define(Opcode::Addic, tmp, {from}, {~std::uint64_t{0}}), false);
            with_carry(define(Opcode::Subfe, to, {tmp, from}), true);
            return;
        }
        const auto zeros = compute(Opcode::Cntlzw, 32, {from});
        const auto result = invert ? new_register(32) : to;
        shift(B::ShiftRightLogical, result, zeros, 5);
        if (invert) define(Opcode::Xori, to, {result}, {1});
    }
    bool immediate(B op, Register to, Register a, std::uint32_t n) {
        const auto signed_word = static_cast<std::int32_t>(n);
        if (op == B::Multiply && fits(signed_word)) {
            define(Opcode::Mulli, to, {a}, {static_cast<std::uint64_t>(signed_word)});
            return true;
        }
        if (op == B::Add || op == B::Subtract) {
            if (op == B::Subtract) n = -n;
            const auto lo = static_cast<std::int16_t>(n);
            const auto hi = static_cast<std::int16_t>((n + 0x8000) >> 16);
            if (hi) {
                const auto tmp = lo ? new_register(32) : to;
                define(Opcode::Addis, tmp, {a}, {static_cast<std::uint64_t>(hi)});
                a = tmp;
            }
            if (lo || !hi) define(Opcode::Addi, to, {a}, {static_cast<std::uint64_t>(lo)});
            return true;
        }
        if (op != B::BitOr && op != B::BitXor) return false;
        const auto lo = n & 65535, hi = n >> 16;
        if (hi) {
            const auto tmp = lo ? new_register(32) : to;
            define(op == B::BitOr ? Opcode::Oris : Opcode::Xoris, tmp, {a}, {hi});
            a = tmp;
        }
        if (lo || !hi) define(op == B::BitOr ? Opcode::Ori : Opcode::Xori, to, {a}, {lo});
        return true;
    }
    void boolean(Register to, const V& item) {
        const auto op = item.binary;
        const bool integer = !lives_in_floating(value(item.operands[0]).type);
        const bool pair = lives_in_pair(value(item.operands[0]).type);
        if (integer && (op == B::Equal || op == B::NotEqual)) {
            if (pair) return is_zero(to, pair_difference(item, false), op == B::NotEqual);
            auto left = item.operands[0], right = item.operands[1];
            if (constant_of(left)) std::swap(left, right);
            const auto a = reg(left);
            auto difference = a;
            if (const auto n = word_constant(right)) {
                if (*n) {
                    difference = new_register(32);
                    immediate(B::BitXor, difference, a, *n);
                }
            } else difference = compute(Opcode::Xor, 32, {a, reg(right)});
            is_zero(to, low_bits(difference, bits_of(item.operands[0]), 32), op == B::NotEqual);
            return;
        }
        if (integer && ((op == B::SignedLess && constant_of(item.operands[1]) == 0) ||
                        (op == B::SignedGreater && constant_of(item.operands[0]) == 0))) {
            const auto id = item.operands[op == B::SignedLess ? 0 : 1];
            const auto input = pair ? wide_.at(id.value).second : promoted(id, true);
            shift(B::ShiftRightLogical, to, input, 31);
            return;
        }
        if (!pair && (op == B::UnsignedLess || op == B::UnsignedGreater)) {
            const auto a = promoted(item.operands[op == B::UnsignedLess ? 0 : 1], false);
            const auto b = promoted(item.operands[op == B::UnsignedLess ? 1 : 0], false);
            const auto diff = new_register(32);
            const auto mask = new_register(32);
            with_carry(define(Opcode::Subfc, diff, {b, a}), false);
            with_carry(define(Opcode::Subfe, mask, {diff, diff}), true);
            define(Opcode::Neg, to, {mask});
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
        const auto [left, right] = ordered_operands(item);
        auto a = reg(left);
        auto b = reg(right);
        if (floating_register(to)) {
            const bool single = to.mode.bits == 32;
            if (const auto it = inverse_roots_.find(item.id.value); it != inverse_roots_.end()) {
                auto inverse = inverse_root(reg(it->second), to.mode.bits);
                if (!floating_one(left)) inverse = compute_floating(Opcode::Fmul, 64, {a, inverse});
                if (single) define(Opcode::Frsp, to, {inverse});
                else copy(to, inverse);
                return;
            }
            if (single && gqr_ && options_.machine_combine) {
                const auto x = scalar(left), y = scalar(right);
                if (!x.second) a = x.data;
                if (!y.second) b = y.data;
                else if (op == B::Add) {
                    // Ordered reduction: keep the running sum first. The
                    // other result lane is dead, so copy it from the pair.
                    define(Opcode::PsSum0, to, {a, y.data, y.data});
                    return;
                } else if (op == B::Multiply && a.mode.bits == pair_bits) {
                    define(Opcode::PsMuls1, to, {a, y.data});
                    return;
                }
            }
            switch (op) {
            case B::Add: define(single ? Opcode::Fadds : Opcode::Fadd, to, {a, b}); return;
            case B::Subtract: define(single ? Opcode::Fsubs : Opcode::Fsub, to, {a, b}); return;
            case B::Multiply: define(single ? Opcode::Fmuls : Opcode::Fmul, to, {a, b}); return;
            case B::SignedDivide: define(single ? Opcode::Fdivs : Opcode::Fdiv, to, {a, b}); return;
            default: unsupported(item.location, "this floating operation"); return;
            }
        }
        if (const auto n = word_constant(right); n && immediate(op, to, a, *n)) return;
        if (op == B::Subtract) {
            if (const auto n = word_constant(left, true); n && fits(static_cast<std::int32_t>(*n))) {
                define(Opcode::Subfic, to, {b}, {static_cast<std::uint64_t>(static_cast<std::int32_t>(*n))})
                    .clobbers = {hard(ca)};
                return;
            }
        }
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
            if (const auto n = constant_of(right))
                rotate(to, a, static_cast<unsigned>(op == B::RotateLeft ? *n : -*n), 0, 31);
            else {
                if (op == B::RotateRight) b = compute(Opcode::Neg, 32, {b});
                define(Opcode::Rlwnm, to, {a, b}, {0, 31});
            }
            return;
        default: unsupported(item.location, "this binary operation");
        }
    }
    Register literal(double number) {
        const auto r = new_floating(64);
        floating_constant(r, std::bit_cast<std::uint64_t>(number));
        return r;
    }
    Register from_int(Register from, bool sign, bool upper = false, unsigned width = 64) {
        // The low fraction word counts units of one at 2^52, or 2^32
        // at 2^84 for the upper half of a register pair.
        if (sign) from = compute(Opcode::Xoris, 32, {from}, {0x8000});
        std::optional<Register> exponent;
        if (upper || !options_.machine_combine || exponent_block_ != block_->id)
            exponent = constant(32, upper ? 0x45300000 : 0x43300000);
        const auto bits = new_floating(64);
        load_pair(bits, from, exponent);
        if (!upper) exponent_block_ = block_->id;
        const auto bias = literal((sign ? 0x1p52 + 0x1p31 : 0x1p52) * (upper ? 0x1p32 : 1.0));
        return compute_floating(Opcode::Fsub, width, {bits, bias});
    }
    Register signed_word(Register from) {
        const auto converted = compute_floating(Opcode::Fctiwz, 64, {from});
        const auto slot = transfer_slot();
        const auto to = new_register(32);
        if (subtarget_.has_feature("fp-graphics")) {
            indexed_access(Opcode::Stfiwx, converted, slot, false);
            load_bytes(to, slot, 4, false, false);
        } else {
            store(converted, slot, 8);
            load_bytes(to, advanced(slot, 4, 4), 4, false, false);
        }
        return to;
    }
    void select_flags(unsigned test, std::initializer_list<Choice> choices) {
        auto insn = target(Opcode::Select);
        insn.operands = {immediate_operand(test), immediate_operand(UINT32_MAX)};
        insn.uses = {cr()};
        for (auto part : choices) {
            insn.defs.push_back(part.to);
            insn.uses.push_back(part.truth);
            insn.uses.push_back(part.falsity);
        }
        emit(std::move(insn));
    }
    Register unsigned_word(Register from) {
        const auto bias = literal(0x1p31);
        const auto zero = literal(0);
        const auto high = constant(32, 0x80000000);
        const auto low = constant(32, 0);
        const auto adjust = new_floating(64);
        const auto bit = new_register(32);
        define(Opcode::Fcmpo, cr(), {from, bias});
        select_flags(Lt, {{adjust, zero, bias}, {bit, low, high}});
        const auto adjusted = compute_floating(Opcode::Fsub, 64, {from, adjust});
        const auto result = signed_word(adjusted);
        return compute(Opcode::Xor, 32, {result, bit});
    }
    void lower_cast(const V& item) {
        using C = mir::CastOperation;
        const auto id = item.operands.front();
        const auto to = reg(item.id);
        const auto from = reg(id);
        switch (item.cast) {
        case C::SignExtend: case C::ZeroExtend: copy(to, promoted(id, item.cast == C::SignExtend)); return;
        case C::FloatTruncate: define(Opcode::Frsp, to, {from}); return;
        case C::SignedIntegerToFloat: case C::UnsignedIntegerToFloat: {
            const bool sign = item.cast == C::SignedIntegerToFloat;
            // Every integer of up to 24 bits is exactly representable in a float.
            const bool exact = options_.machine_combine && bits_of(id) <= 24;
            const auto result = from_int(promoted(id, sign), sign, false, exact ? to.mode.bits : 64);
            if (to.mode.bits == 32 && !exact) define(Opcode::Frsp, to, {result});
            else copy(to, result);
            return;
        }
        case C::FloatToSignedInteger:
            if (const auto it = converted_words_.find(item.id.value); it != converted_words_.end())
                define(Opcode::Fctiwz, it->second, {from});
            else copy(to, signed_word(from));
            return;
        case C::FloatToUnsignedInteger: copy(to, unsigned_word(from)); return;
        default: move(to, from); return;
        }
    }
    void copy_sign(Register to, Register x, Register y) {
        const auto slot = transfer_slot();
        store(y, slot, y.mode.bits / 8);
        const auto high = new_register(32);
        load_bytes(high, slot, 4, false, false);
        const auto magnitude = compute_floating(Opcode::Fabs, x.mode.bits, {x});
        const auto negative = compute_floating(Opcode::Fneg, x.mode.bits, {magnitude});
        define(Opcode::Cmpwi, cr(), {high}, {0});
        select_flags(Lt, {{to, negative, magnitude}});
    }

    void min_max(Register to, Register x, Register y, bool minimum) {
        const auto ordered = new_floating(to.mode.bits);
        define(Opcode::Fcmpu, cr(), {y, x});
        select_flags(minimum ? Lt : Gt, {{ordered, y, x}});
        define(Opcode::Fcmpu, cr(), {x, x});
        select_flags(So, {{to, y, ordered}});
    }

    bool floating_one(mir::ValueId id) const {
        const auto& v = value(id);
        return v.kind == K::ConstantFloating &&
               v.integer == (bits_of(id) == 32 ? 0x3f800000ULL : 0x3ff0000000000000ULL);
    }

    // With reassociation, stop at 1/sqrt(a). Form a*y before the
    // second product so neither y*y nor half the argument has to fit.
    Register inverse_root(Register a, unsigned bits) {
        const bool pair = bits == pair_bits;
        const unsigned width = pair ? pair_bits : 64;
        const auto multiply = pair ? Opcode::PsMul : Opcode::Fmul;
        auto y = compute_floating(pair ? Opcode::PsRsqrte : Opcode::Frsqrte, width, {a});
        Register half;
        if (pair) {
            const auto scalar = new_floating(32);
            floating_constant(scalar, 0x3f000000);
            half = compute_floating(Opcode::PsMerge00, pair_bits, {scalar, scalar});
        } else half = literal(0.5);
        for (int i = 0; i < (bits == 64 ? 4 : 3); ++i) {
            const auto s = compute_floating(multiply, width, {a, y});
            const auto h = compute_floating(multiply, width, {y, half});
            const auto error = compute_floating(pair ? Opcode::PsNmsub : Opcode::Fnmsub, width, {s, h, half});
            y = compute_floating(pair ? Opcode::PsMadd : Opcode::Fmadd, width, {y, error, y});
        }
        return y;
    }

    // Round the root and its half reciprocal together, then correct the
    // root with a fresh fused residual (the two products drift apart).
    Register refine_root(Register a, Register seed) {
        const auto half = literal(0.5);
        auto h = compute_floating(Opcode::Fmul, 64, {half, seed});
        auto s = compute_floating(Opcode::Fmul, 64, {a, seed});
        for (int i = 0; i < 3; ++i) {
            const auto error = compute_floating(Opcode::Fnmsub, 64, {s, h, half});
            h = compute_floating(Opcode::Fmadd, 64, {h, error, h});
            s = compute_floating(Opcode::Fmadd, 64, {s, error, s});
        }
        const auto residual = compute_floating(Opcode::Fnmsub, 64, {s, s, a});
        return compute_floating(Opcode::Fmadd, 64, {residual, h, s});
    }

    // Newton steps can be inexact even for a perfect square. When XE
    // is enabled, expose only the rounding of the root itself.
    std::optional<Register> mask_inexact() {
        if (!(options_.floating_environment.traps & floating::exception_set(floating::Exception::Inexact))) return {};
        const auto saved = new_floating(64);
        define(Opcode::Mffs, saved, {}).has_side_effects = true;
        auto mask = target(Opcode::Mtfsb0);
        mask.operands = {immediate_operand(28)};
        mask.has_side_effects = true;
        emit(std::move(mask));
        return saved;
    }
    void restore_status(Register saved) {
        auto restore = target(Opcode::Mtfsf);
        restore.operands = {immediate_operand(255), register_operand(saved)};
        restore.uses = {saved};
        restore.has_side_effects = true;
        emit(std::move(restore));
    }

    // Every nonzero binary32 input and every residual fits in binary64.
    // In [1,4), input and squared binary32 midpoint differ by at least
    // 2^-48. Thus the root is more than 2^-50 from the midpoint, well
    // beyond the binary64 rounding error of the residual correction.
    void single_root(Register to, Register x) {
        const auto one = literal(1);
        const auto zero = literal(0);
        const auto magnitude = compute_floating(Opcode::Fabs, 64, {x});
        const auto test = compute_floating(Opcode::Fneg, 64, {magnitude});
        const auto nonzero = compute_floating(Opcode::Fsel, 64, {test, one, x});
        const auto seed = compute_floating(Opcode::Frsqrte, 64, {nonzero});
        // A zero estimate identifies +infinity. Use zero in the product
        // for both special cases, avoiding both 0*inf and 1/0.
        const auto tag = compute_floating(Opcode::Fsel, 64, {test, zero, seed});
        const auto special = compute_floating(Opcode::Fneg, 64, {tag});
        const auto a = compute_floating(Opcode::Fsel, 64, {special, zero, x});
        const auto saved = mask_inexact();
        const auto root = refine_root(a, seed);
        const auto answer = compute_floating(Opcode::Fsel, 64, {special, x, root});
        if (saved) restore_status(*saved);
        define(Opcode::Frsp, to, {answer});
    }

    // Normalize into [1,4) so even the residual of the last step stays
    // in the normal range. Older cores lack the graphics instructions.
    void square_root(Register to, Register x) {
        const bool estimate = subtarget_.has_feature("fp-graphics");
        if (estimate && to.mode.bits == 32) return single_root(to, x);
        const auto zero = literal(0);
        const auto one = literal(1);
        const auto power = literal(0x1p54);
        const auto tiny = literal(0x1p-1022);
        const auto magnitude = compute_floating(Opcode::Fabs, 64, {x});
        const auto multiplier = new_floating(64);
        const auto bias = new_register(32);
        const auto normal = constant(32, 1023);
        const auto subnormal = constant(32, 1023 - 54);
        define(Opcode::Fcmpu, cr(), {magnitude, tiny});
        select_flags(Lt, {{multiplier, power, one}, {bias, subnormal, normal}});
        const auto scaled = compute_floating(Opcode::Fmul, 64, {x, multiplier});
        const auto high = new_register(32);
        const auto low = new_register(32);
        split_pair(low, high, scaled);
        const auto exponent = new_register(32);
        rotate(exponent, high, 12, 21, 31);
        const auto sum = compute(Opcode::Add, 32, {exponent, bias});
        const auto factor_bits = new_register(32);
        rotate(factor_bits, sum, 19, 1, 11);
        const auto factor = new_floating(64);
        const auto zeros = constant(32, 0);
        join_pair(factor, zeros, factor_bits);
        const auto parity = low_bits(sum, 1, 32);
        const auto normalized = compute(Opcode::Addi, 32, {parity}, {1023});
        const auto upper = shift_left(normalized, 20, 32);
        const auto fraction = low_bits(high, 20, 32);
        const auto mantissa = compute(Opcode::Or, 32, {upper, fraction});
        const auto a = new_floating(64);
        join_pair(a, low, mantissa);

        Register seed;
        if (estimate) {
            const auto negative = compute_floating(Opcode::Fneg, 64, {a});
            const auto argument = new_floating(64);
            define(Opcode::Fcmpu, cr(), {x, zero});
            select_flags(Lt, {{argument, negative, a}});
            seed = compute_floating(Opcode::Frsqrte, 64, {argument});
        }
        const auto saved = mask_inexact();
        Register y;
        if (estimate) {
            y = refine_root(a, seed);
        } else {
            y = literal(1.5);
            const auto half = literal(0.5);
            for (int i = 0; i < 6; ++i) {
                const auto quotient = compute_floating(Opcode::Fdiv, 64, {a, y});
                const auto twice = compute_floating(Opcode::Fadd, 64, {y, quotient});
                y = compute_floating(Opcode::Fmul, 64, {twice, half});
            }
        }
        // In units of ulp^2, a-y^2 is an integer. The squared midpoints
        // differ from y^2 by +/-y*ulp + ulp^2/4, hence the asymmetric tests.
        const auto ulp = literal(0x1p-52);
        const auto residual = compute_floating(Opcode::Fnmsub, 64, {y, y, a});
        const auto limit = compute_floating(Opcode::Fmul, 64, {y, ulp});
        const auto negative = compute_floating(Opcode::Fneg, 64, {limit});
        const auto above = compute_floating(Opcode::Fadd, 64, {y, ulp});
        const auto below = compute_floating(Opcode::Fsub, 64, {y, ulp});
        const auto up = new_floating(64);
        const auto root = new_floating(64);
        define(Opcode::Fcmpu, cr(), {residual, limit});
        select_flags(Gt, {{up, above, y}});
        define(Opcode::Fcmpu, cr(), {residual, negative});
        select_flags(Gt, {{root, up, below}});
        const auto result = compute_floating(Opcode::Fmul, 64, {root, factor});

        if (saved) {
            if (to.mode.bits == 64) {
                // The normalized residual is zero exactly for squares.
                // Scale it below half an ulp of one to signal inexact.
                const auto error = compute_floating(Opcode::Fnmsub, 64, {root, root, a});
                const auto finite = new_floating(64);
                const auto delta = new_floating(64);
                define(Opcode::Cmpwi, cr(), {exponent}, {2047});
                select_flags(Eq, {{finite, zero, error}});
                define(Opcode::Fcmpu, cr(), {x, zero});
                select_flags(Gt, {{delta, finite, zero}});
                const auto small = literal(0x1p-5);
                restore_status(*saved);
                const auto unused = new_floating(64);
                define(Opcode::Fmadd, unused, {delta, small, one}).has_side_effects = true;
            } else restore_status(*saved);
        }

        // frsqrte already raised invalid and returned a quiet NaN for
        // negative inputs. Without it, divide zero by zero only there.
        const auto nonzero = new_floating(64);
        const auto positive = new_floating(64);
        define(Opcode::Cmpwi, cr(), {exponent}, {2047});
        select_flags(Eq, {{nonzero, scaled, result}});
        define(Opcode::Fcmpu, cr(), {x, zero});
        select_flags(Eq, {{positive, scaled, nonzero}});
        auto invalid = seed;
        if (!estimate) {
            const auto divisor = new_floating(64);
            define(Opcode::Fcmpu, cr(), {x, zero});
            select_flags(Lt, {{divisor, zero, one}});
            invalid = compute_floating(Opcode::Fdiv, 64, {zero, divisor});
        }
        const auto answer = to.mode.bits == 32 ? new_floating(64) : to;
        define(Opcode::Fcmpu, cr(), {x, zero});
        select_flags(Lt, {{answer, invalid, positive}});
        if (answer != to) define(Opcode::Frsp, to, {answer});
    }
    void lower_operation(const V& item) override {
        using I = mir::IntrinsicOperation;
        switch (item.kind) {
        case K::IndexedAddress: {
            const auto address = indexed_address(item.operands[0], item.operands[1], element_size(item), 1);
            copy(reg(item.id), address_register(address));
            return;
        }
        case K::Unary: {
            const auto id = item.operands[0];
            if (floating_register(reg(id))) {
                if (item.unary == mir::UnaryOperation::Negate) define(Opcode::Fneg, reg(item.id), {reg(id)});
                else {
                    const auto zero = literal(0);
                    define(Opcode::Fcmpu, cr(), {reg(id), zero});
                    const auto bits = compute(Opcode::Mfcr, 32, {cr()});
                    rotate(reg(item.id), bits, 3, 31, 31);
                }
            } else if (item.unary == mir::UnaryOperation::IsZero) is_zero(reg(item.id), promoted(id, false), false);
            else define(item.unary == mir::UnaryOperation::Negate ? Opcode::Neg : Opcode::Not, reg(item.id), {reg(id)});
            return;
        }
        case K::Binary: lower_binary(item); return;
        case K::Cast: lower_cast(item); return;
        case K::Select:
            if (is_floating(hir_, item.type) && subtarget_.has_feature("fp-graphics") &&
                fused_.contains(item.operands[0].value)) {
                const auto& comparison = value(item.operands[0]);
                const auto test = mir::floating_sign_test(*source_, comparison, options_.fast_math);
                if (test && is_floating(hir_, value(test->left).type) &&
                    !mir::traps_where_speculated(comparison, *source_, hir_, options_.floating_environment)) {
                    auto sign = reg(test->left);
                    if (test->subtract) {
                        const auto op = sign.mode.bits == 32 ? Opcode::Fsubs : Opcode::Fsub;
                        sign = compute_floating(op, sign.mode.bits, {sign, reg(*test->subtract)});
                    }
                    const auto yes = reg(item.operands[test->invert ? 2 : 1]);
                    const auto no = reg(item.operands[test->invert ? 1 : 2]);
                    define(Opcode::Fsel, reg(item.id), {sign, yes, no});
                    return;
                }
            }
            choose(item.operands[0], {{reg(item.id), reg(item.operands[1]), reg(item.operands[2])}});
            return;
        case K::Intrinsic:
            switch (item.intrinsic) {
            // A trap ends its block, and the terminator emits it.
            case I::Assume: case I::Trap: case I::Unreachable: return;
            case I::Expect: copy(reg(item.id), reg(item.operands[0])); return;
            case I::Clz: define(Opcode::Cntlzw, reg(item.id), {reg(item.operands[0])}); return;
            case I::Bswap: {
                const auto from = item.operands[0];
                if (reversed_.contains(item.id.value)) copy(reg(item.id), reg(from));
                else swap_bytes(reg(item.id), reg(from), bits_of(from));
                return;
            }
            case I::Fabs: define(Opcode::Fabs, reg(item.id), {reg(item.operands[0])}); return;
            case I::Copysign: copy_sign(reg(item.id), reg(item.operands[0]), reg(item.operands[1])); return;
            case I::Fmin: case I::Fmax:
                min_max(reg(item.id), reg(item.operands[0]), reg(item.operands[1]), item.intrinsic == I::Fmin);
                return;
            case I::Sqrt: square_root(reg(item.id), reg(item.operands[0])); return;
            case I::MachineNop: {
                auto insn = target(Opcode::Nop);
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
    void update(Register to, Register old, Register rhs, Register extended,
                mir::AtomicOperation op, B binary, unsigned bits) {
        using A = mir::AtomicOperation;
        switch (op) {
        case A::Exchange: case A::CompareExchange: copy(to, rhs); return;
        case A::FetchAdd: define(Opcode::Add, to, {old, rhs}); return;
        case A::FetchSub: define(Opcode::Sub, to, {old, rhs}); return;
        case A::FetchAnd: define(Opcode::And, to, {old, rhs}); return;
        case A::FetchOr: define(Opcode::Or, to, {old, rhs}); return;
        case A::FetchXor: define(Opcode::Xor, to, {old, rhs}); return;
        default: break;
        }
        const bool sign = binary == B::SignedDivide || binary == B::SignedRemainder ||
                          binary == B::ShiftRightArithmetic;
        const bool division = binary == B::SignedDivide || binary == B::SignedRemainder ||
                              binary == B::UnsignedDivide || binary == B::UnsignedRemainder;
        if (sign && bits < 32) {
            const auto extension = bits == 8 ? Opcode::Extsb : Opcode::Extsh;
            define(extension, extended, {old});
            old = extended;
            if (division) define(extension, rhs, {rhs});
        }
        if (division) {
            define(sign ? Opcode::Divw : Opcode::Divwu, to, {old, rhs});
            if (binary == B::SignedRemainder || binary == B::UnsignedRemainder) {
                define(Opcode::Mullw, to, {to, rhs});
                define(Opcode::Sub, to, {old, to});
            }
        } else if (binary == B::Multiply) define(Opcode::Mullw, to, {old, rhs});
        else if (binary == B::ShiftLeft) define(Opcode::Slw, to, {old, rhs});
        else if (binary == B::ShiftRightLogical) define(Opcode::Srw, to, {old, rhs});
        else if (binary == B::ShiftRightArithmetic) define(Opcode::Sraw, to, {old, rhs}).clobbers = {hard(ca)};
        else unsupported(location_, "this atomic operation");
    }

    void expand_atomic(const Instruction& item, machine::Block& before, std::vector<machine::Block>& blocks) {
        const auto field = [&](unsigned n) { return std::get<machine::ImmediateOperand>(item.operands[n]).value; };
        const auto op = static_cast<mir::AtomicOperation>(field(0));
        const auto bits = static_cast<unsigned>(field(1));
        const bool cas = op == mir::AtomicOperation::CompareExchange;
        auto& loop = blocks[0];
        auto& write = cas ? blocks[1] : loop;
        auto& done = blocks.back();
        // Keep the reservation free of spill stores, even when the object
        // and a spill slot share a reservation granule. Loads of the operands
        // may form their addresses in r12.
        const auto file = register_file(*abi_);
        const auto binary = static_cast<B>(field(2));
        const bool extend = !cas && bits < 32 && (binary == B::SignedDivide || binary == B::SignedRemainder ||
                                                 binary == B::ShiftRightArithmetic);
        // Preserve each preferred unit unless the model or caller fixed it.
        std::array<Register, 9> temps{};
        const bool needed[] = {true, true, cas, true, true, true, bits < 32, cas, extend};
        auto busy = file.reserved;
        for (unsigned i = 0; i < temps.size(); ++i) {
            if (!needed[i] || busy.contains(11 - i)) continue;
            temps[i] = hard(11 - i);
            busy.insert(11 - i);
        }
        for (unsigned i = 0; i < temps.size(); ++i) {
            if (!needed[i] || temps[i].id) continue;
            unsigned reg = 3;
            while (reg < 32 && (reg == 12 || reg == 13 || busy.contains(reg))) ++reg;
            if (reg == 32) {
                diagnostics_.error(item.location, "PowerPC atomic loop has too few unreserved general registers");
                return;
            }
            temps[i] = hard(reg);
            busy.insert(reg);
        }
        const auto [address, rhs, expected, word, old, next, amount, status, extended] = temps;
        block_ = &before;
        copy(address, item.uses[0]);
        const auto input = item.uses[cas ? 2 : 1];
        copy(hard(rhs.id, input.mode.bits), input);
        if (cas) load_bytes(expected, Address::at(item.uses[1]), bits / 8, false, false);
        if (bits < 32) {
            // In big-endian order byte zero starts 24 bits above the LSB.
            define(Opcode::Xori, amount, {address}, {4 - bits / 8});
            rotate(amount, amount, 3, 27, bits == 8 ? 28 : 27);
            rotate(address, address, 0, 0, 29);
            rotate(rhs, rhs, 0, 32 - bits, 31);
        }
        before.successors = {loop.id};
        jump(loop.id);
        loop.predecessors = {before.id, write.id};
        block_ = &loop;
        auto& reserve = define(Opcode::Lwarx, word, {address});
        reserve.operands.insert(reserve.operands.begin(), immediate_operand(0));
        reserve.may_load = reserve.has_side_effects = true;
        if (bits < 32) {
            define(Opcode::Srw, old, {word, amount});
            rotate(old, old, 0, 32 - bits, 31);
        } else copy(old, word);
        if (cas) {
            auto& failed = blocks[2];
            loop.successors = {failed.id, write.id};
            write.predecessors = failed.predecessors = {loop.id};
            define(Opcode::Cmpw, cr(), {old, expected});
            branch(Ne, failed.id, write.id);
            block_ = &failed;
            store(old, Address::at(item.uses[1]), bits / 8, 1, true);
            constant(status, 0);
            failed.successors = {done.id};
            jump(done.id);
            block_ = &write;
            constant(status, 1);
        }
        update(next, old, rhs, extended, op, binary, bits);
        if (bits < 32) {
            // Insert only the changed bits of the selected lane.
            define(Opcode::Xor, next, {next, old});
            rotate(next, next, 0, 32 - bits, 31);
            define(Opcode::Slw, next, {next, amount});
            define(Opcode::Xor, next, {next, word});
        }
        auto& attempt = define(Opcode::Stwcx, cr(), {next, address});
        attempt.operands.insert(attempt.operands.begin() + 1, immediate_operand(0));
        attempt.may_store = attempt.has_side_effects = true;
        write.successors = {loop.id, done.id};
        branch(Ne, loop.id, done.id);
        done.predecessors = {write.id};
        if (cas) done.predecessors.push_back(blocks[2].id);
        block_ = &done;
        copy(item.defs[0], hard(cas ? status.id : old.id, item.defs[0].mode.bits));
    }

    void expand_control_flow() {
        auto& f = result_.function;
        const auto count = f.blocks.size();
        for (std::size_t index = 0; index < count;) {
            auto& before = f.blocks[index];
            auto& code = before.instructions;
            // From the last one, so that each instruction moves once.
            const auto last = std::find_if(code.rbegin(), code.rend(), [](const auto& i) {
                return i.opcode == Opcode::Select || i.opcode == Opcode::Atomic;
            });
            if (last == code.rend()) {
                ++index;
                continue;
            }
            auto it = std::prev(last.base());
            auto item = std::move(*it);
            location_ = item.location;
            site_ = item.inline_site;
            const bool atomic = item.opcode == Opcode::Atomic;
            std::vector<machine::Block> blocks(atomic && item.uses.size() == 3 ? 4 : 2);
            std::vector<machine::BlockId> layout;
            for (auto& b : blocks) {
                b.id = {static_cast<unsigned>(f.blocks.size() + layout.size())};
                layout.push_back(b.id);
                b.location = location_;
                b.reachable = before.reachable;
                b.origins = before.origins;
            }
            auto& done = blocks.back();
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
            std::vector<Instruction> tail(std::make_move_iterator(it + 1), std::make_move_iterator(code.end()));
            code.erase(it, code.end());
            if (atomic) expand_atomic(item, before, blocks);
            else {
                auto& other = blocks.front();
                before.successors = {done.id, other.id};
                other.predecessors = {before.id};
                other.successors = {done.id};
                done.predecessors = {before.id, other.id};
                block_ = &done;
                for (std::size_t i = 0; i < item.defs.size(); ++i)
                    phi(item.defs[i], before.id, item.uses[1 + i * 2], other.id, item.uses[2 + i * 2]);
                block_ = &before;
                const auto test = std::get<machine::ImmediateOperand>(item.operands[0]).value;
                branch(static_cast<unsigned>(test), done.id, other.id);
                block_ = &other;
                jump(done.id);
            }
            done.instructions.insert(done.instructions.end(), std::make_move_iterator(tail.begin()),
                                     std::make_move_iterator(tail.end()));
            f.layout.insert(std::ranges::find(f.layout, before.id) + 1, layout.begin(), layout.end());
            for (auto& b : blocks) f.blocks.push_back(std::move(b));
        }
        block_ = nullptr;
    }
    void prepare_plt(std::vector<Instruction>& code, std::size_t& i) {
        auto& call = code[i];
        auto* symbol = std::get_if<machine::SymbolOperand>(&call.operands.front());
        if (!symbol || !native::reaches_through_got(hir_, options_, *symbol)) return;
        const auto got = got_pointer();
        Instruction setup;
        setup.location = call.location;
        setup.uses = {got};
        setup.operands = {register_operand(got)};
        if (!options_.use_plt || call.must_tail || call.tail_transfer) {
            // The epilogue restores r30 before the jump. Use CTR instead.
            const auto address = new_register(32);
            setup.opcode = Opcode::GotLoad;
            setup.defs = {address};
            setup.operands.push_back(*symbol);
            setup.may_load = true;
            call.direct_callee.reset();
            call.operands.front() = register_operand(address);
            call.uses.insert(call.uses.begin(), address);
        } else {
            // Secure PLT stubs read r30. It is an ordinary register elsewhere.
            setup.kind = machine::InstructionKind::Copy;
            setup.defs = {hard(30)};
            call.uses.push_back(hard(30));
            symbol->relocation = plt_call;
        }
        code.insert(code.begin() + static_cast<std::ptrdiff_t>(i), std::move(setup));
        ++i;
    }
    void complete() override {
        expand_control_flow();
        using Kind = machine::InstructionKind;
        // A spill must store the result of mflr, never LR itself.
        for (auto& capture : captures_) if (capture.uses.front() == hard(link_register)) {
            capture.kind = Kind::Target;
            capture.opcode = Opcode::Mflr;
        }
        for (auto& block : result_.function.blocks) {
            auto& code = block.instructions;
            for (std::size_t i = 0; i < code.size(); ++i) {
                if (options_.position_independent && code[i].kind == Kind::Call) prepare_plt(code, i);
                auto& insn = code[i];
                if (insn.kind != Kind::Call && insn.kind != Kind::IndirectBranch) continue;
                const auto* address = std::get_if<machine::RegisterOperand>(&insn.operands.front());
                if (!address) continue;
                auto set = target(Opcode::Mtctr);
                set.location = insn.location;
                set.defs = {hard(ctr)};
                set.uses = {address->value};
                set.operands = {insn.operands[0]};
                // The condition bit of a variadic call may precede it.
                *std::ranges::find(insn.uses, address->value) = hard(ctr);
                insn.operands[0] = register_operand(hard(ctr));
                insn.constraints.clear();
                code.insert(code.begin() + static_cast<std::ptrdiff_t>(i), std::move(set));
                ++i;
            }
        }
        if (got_) {
            if (hir_.function(source_->source).naked) unsupported(location_, "a GOT pointer in a naked function");
            insert_got_base(result_.function, *got_);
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
