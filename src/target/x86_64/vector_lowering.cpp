// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_permutation.hpp"
#include "middle/mir_transform.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/lane_width.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/permutation.hpp"
#include "target/x86_64/vector_forms.hpp"
#include "target/x86_64/vector_operations.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace cross::x86_64 {

// Fold the split/join of a wide floating bit cast into its storage
// transfers. Arithmetic on the words has already been lowered in MIR.
std::optional<machine::Instruction> MachineLowerer::select_float_words(const mir::ManagedValue& value) {
    using mir::BinaryOperation;
    using mir::CastOperation;
    using mir::ValueKind;

    const auto& input = source_->values[value.operands.front().value];
    const auto source = reg(input.id);
    const auto target = reg(value.id);
    const auto float_home = [&](const mir::ManagedValue& node) {
        return is_floating(hir_, node.type) && type_bits(hir_, node.type) >= 80;
    };
    if (value.cast == CastOperation::Truncate && source.mode.bits == 128 && target.mode.bits <= 64) {
        const bool high = wide_float_shift(*source_, hir_, input, BinaryOperation::ShiftRightLogical);
        const auto& cast = high ? source_->values[input.operands.front().value] : input;
        if (cast.kind != ValueKind::Cast || cast.cast != CastOperation::Reinterpret) return {};
        const auto& from = source_->values[cast.operands.front().value];
        if (!float_home(from)) return {};
        auto address = value_home(reg(from.id));
        address.offset = high ? 8 : 0;
        transferred_words_.insert(source.id);
        transferred_words_.insert(reg(cast.id).id);
        const auto bits = high && type_bits(hir_, from.type) == 80
            ? std::min<unsigned>(16, target.mode.bits) : target.mode.bits;
        return boundary_access(target_instruction(Opcode::AbiLoad, value.location),
                               std::move(address), target, bits, true);
    }

    if (value.cast != CastOperation::Reinterpret || !float_home(value) ||
        source.mode.bits != 128 || input.kind != ValueKind::Binary ||
        input.binary != BinaryOperation::BitOr) return {};
    return select_composed_words(input, target);
}

// A vector of eight words, viewed as two qwords and projected back to
// four words, denotes exactly one contiguous half of its source.
std::optional<std::pair<mir::ValueId, unsigned>> MachineLowerer::word_half(const mir::ManagedValue& slice) const {
    using K = mir::ValueKind;
    const auto cast = [](const auto& v) { return v.kind == K::Cast && v.cast == mir::CastOperation::Reinterpret; };
    const auto shape = [&](hir::TypeId type, unsigned lanes, unsigned bits) {
        const auto& t = hir_.type(type);
        return t.kind == hir::Type::Kind::Vector && t.element && !t.scalable &&
               t.lanes == lanes && type_bits(hir_, *t.element) == bits && !is_floating(hir_, *t.element);
    };
    if (!cast(slice) || !shape(slice.type, 4, 16)) return {};
    const auto& extract = source_->values[slice.operands[0].value];
    if (extract.kind != K::ExtractElement) return {};
    const auto& index = source_->values[extract.operands[1].value];
    const auto& pair = source_->values[extract.operands[0].value];
    if (!cast(pair) || !shape(pair.type, 2, 64) || index.kind != K::ConstantInteger ||
        index.integer_high || index.integer > 1) return {};
    const auto id = pair.operands[0];
    if (!shape(source_->values[id.value].type, 8, 16)) return {};
    return std::pair{id, static_cast<unsigned>(index.integer)};
}

std::optional<machine::Instruction> MachineLowerer::select_word_halves(const mir::ManagedValue& value,
                                                     std::vector<machine::Instruction>& before) {
    using K = mir::ValueKind;
    using C = mir::CastOperation;
    std::array<mir::ValueId, 2> inputs;
    std::optional<C> extension;
    std::optional<unsigned> half;
    for (unsigned i = 0; i < inputs.size(); ++i) {
        const auto& wide = source_->values[value.operands[i].value];
        if (wide.kind != K::Cast || (wide.cast != C::SignExtend && wide.cast != C::ZeroExtend) ||
            (extension && *extension != wide.cast)) return {};
        const auto slice = word_half(source_->values[wide.operands.front().value]);
        if (!slice || (half && *half != slice->second)) return {};
        extension = wide.cast;
        half = slice->second;
        inputs[i] = slice->first;
    }
    const auto operation = [&](Opcode op, machine::Register left, machine::Register right,
                               machine::Register out) {
        auto inst = target_instruction(op, value.location);
        inst.defs = {out};
        inst.uses = {left, right};
        inst.operands = {register_operand(left), register_operand(right)};
        for (const auto name : {"xmm0", "xmm1", "xmm2"})
            append_fixed_clobber(inst, name, machine::i128);
        return inst;
    };
    if (!word_products_ || word_products_->inputs != inputs || word_products_->extension != *extension) {
        const auto low = scalar_temporary(machine::i128, value.location, machine::VirtualRegisterClass::Vector);
        const auto high = scalar_temporary(machine::i128, value.location, machine::VirtualRegisterClass::Vector);
        const auto a = reg(inputs[0]), b = reg(inputs[1]);
        before.push_back(operation(*extension == C::SignExtend ? Opcode::VwordSignedHigh : Opcode::VwordUnsignedHigh,
                                   a, b, high));
        before.push_back(operation(Opcode::VwordLowProduct, a, b, low));
        word_products_ = WordProducts{inputs, *extension, low, high};
    }
    return operation(*half ? Opcode::VwordZipHigh : Opcode::VwordZipLow,
                     word_products_->low, word_products_->high, reg(value.id));
}

// PMUL(U)DQ reads the low dword of each qword. Keep the two input
// extensions, which also place each dword in its even lane.
Opcode MachineLowerer::dword_product(const mir::ManagedValue& product) const {
    using C = mir::CastOperation;
    if (!options_.machine_combine || product.binary != mir::BinaryOperation::Multiply ||
        product.operands.size() != 2) return Opcode::Vmul;
    const auto& a = source_->values[product.operands[0].value];
    const auto& b = source_->values[product.operands[1].value];
    if (a.kind != mir::ValueKind::Cast || b.kind != mir::ValueKind::Cast || a.cast != b.cast ||
        (a.cast != C::SignExtend && a.cast != C::ZeroExtend)) return Opcode::Vmul;
    const auto& result = hir_.type(product.type);
    if (!result.element || type_bits(hir_, *result.element) != 64 ||
        !widening_dword_product(subtarget_, type_bits(hir_, product.type), a.cast == C::SignExtend))
        return Opcode::Vmul;
    for (const auto* cast : {&a, &b}) {
        const auto& type = hir_.type(source_->values[cast->operands.front().value].type);
        if (!type.element || type.lanes != result.lanes || type_bits(hir_, *type.element) != 32)
            return Opcode::Vmul;
    }
    return a.cast == C::SignExtend ? Opcode::VmulDwordsSigned : Opcode::VmulDwordsUnsigned;
}

// Four low and four high word products interleave into four exact dwords.
// A scalar broadcast needs only its low word in each of the four lanes.
std::optional<machine::Instruction> MachineLowerer::select_widening_word_product(
    const mir::ManagedValue& value, std::vector<machine::Instruction>& before) {
    using K = mir::ValueKind;
    using C = mir::CastOperation;
    const auto& type = hir_.type(value.type);
    if (!options_.machine_combine || options_.optimize_for != OptimizationGoal::Speed ||
        subtarget_.has_feature(Feature::Sse41) || value.kind != mir::ValueKind::Binary ||
        value.binary != mir::BinaryOperation::Multiply || value.operands.size() != 2 ||
        type.lanes != 4 || !type.element || type_bits(hir_, *type.element) != 32) return {};
    if (auto shared = select_word_halves(value, before)) return shared;
    std::array<machine::Register, 2> inputs;
    std::optional<C> extension;
    for (unsigned i = 0; i < inputs.size(); ++i) {
        const auto& operand = source_->values[value.operands[i].value];
        const bool uniform = operand.kind == K::Splat;
        const auto& cast = uniform ? source_->values[operand.operands.front().value] : operand;
        if (cast.kind != K::Cast || (cast.cast != C::SignExtend && cast.cast != C::ZeroExtend) ||
            (extension && cast.cast != *extension)) return {};
        const auto& narrow = source_->values[cast.operands.front().value];
        if (uniform ? type_bits(hir_, narrow.type) != 16 : !word_quad_load(narrow)) return {};
        inputs[i] = reg(narrow.id);
        if (!uniform && current_.virtual_register_classes[inputs[i].id] !=
                        machine::VirtualRegisterClass::Floating) return {};
        extension = cast.cast;
    }
    auto inst = target_instruction(*extension == C::SignExtend ? Opcode::VmulWordsSigned
                                                               : Opcode::VmulWordsUnsigned, value.location);
    inst.uses.assign(inputs.begin(), inputs.end());
    for (const auto input : inputs) inst.operands.push_back(register_operand(input));
    inst.defs = {reg(value.id)};
    for (const auto name : {"xmm0", "xmm1", "xmm2"}) append_fixed_clobber(inst, name, machine::i128);
    if (inputs[0].mode.bits == 16 || inputs[1].mode.bits == 16)
        append_fixed_clobber(inst, "rax", machine::i64);
    return inst;
}

bool MachineLowerer::wide_float_shift(const mir::ManagedFunction& function, const hir::Module& hir,
                             const mir::ManagedValue& node, mir::BinaryOperation op) {
    if (node.kind != mir::ValueKind::Binary || node.binary != op ||
        type_bits(hir, node.type) != 128) return false;
    const auto& shift = function.values[node.operands[1].value];
    return shift.kind == mir::ValueKind::ConstantInteger && shift.integer == 64;
}

std::optional<machine::Instruction> MachineLowerer::select_composed_words(
    const mir::ManagedValue& input, machine::Register target) {
    using mir::BinaryOperation;
    using mir::CastOperation;
    using mir::ValueKind;
    if (input.kind != ValueKind::Binary || input.binary != BinaryOperation::BitOr) return {};
    const auto* lo = &source_->values[input.operands[0].value];
    const auto* hi = &source_->values[input.operands[1].value];
    if (wide_float_shift(*source_, hir_, *lo, BinaryOperation::ShiftLeft)) std::swap(lo, hi);
    if (!wide_float_shift(*source_, hir_, *hi, BinaryOperation::ShiftLeft)) return {};
    const auto shifted = hi->id;
    hi = &source_->values[hi->operands.front().value];
    const auto extend_word = [&](const mir::ManagedValue& node) {
        return node.kind == ValueKind::Cast && node.cast == CastOperation::ZeroExtend &&
               reg(node.operands.front()).mode.bits == 64;
    };
    if (!extend_word(*lo) || !extend_word(*hi)) return {};
    for (const auto id : {input.id, shifted, lo->id, hi->id})
        transferred_words_.insert(reg(id).id);
    auto words = target_instruction(Opcode::ComposeWords, input.location);
    words.defs = {target};
    words.uses = {reg(lo->operands.front()), reg(hi->operands.front())};
    for (const auto use : words.uses) words.operands.push_back(register_operand(use));
    append_fixed_clobber(words, "rax", machine::i64);
    words.may_store = true;
    return words;
}

// Recognize four ordered inserts over a splat. A two-source shuffle
// selects the low pair from one register and the high pair from another.
std::optional<machine::Instruction> MachineLowerer::select_four_singles(const mir::ManagedValue& value) {
    using K = mir::ValueKind;
    if (!options_.vector_combine || options_.optimize_for != OptimizationGoal::Speed ||
        !is_vector(hir_, value.type) || hir_.type(value.type).lanes != 4 ||
        type_bits(hir_, value.type) != 128) return {};
    const bool convert = value.kind == K::Cast;
    if (convert && !vector_is_floating(hir_, value.type)) return {};
    if (convert && value.cast != mir::CastOperation::SignedIntegerToFloat) return {};
    const auto get = [&](mir::ValueId id) -> const auto& { return source_->values[id.value]; };
    const auto* node = convert ? &get(value.operands.front()) : &value;
    if (node->kind != K::InsertElement || type_bits(hir_, node->type) != 128 ||
        hir_.type(node->type).lanes != 4) return {};
    std::array<mir::ValueId, 4> lanes;
    for (unsigned lane = 3; lane; --lane) {
        if (node->kind != K::InsertElement) return {};
        const auto& index = get(node->operands[1]);
        if (index.kind != K::ConstantInteger || index.integer_high || index.integer != lane) return {};
        lanes[lane] = node->operands[2];
        node = &get(node->operands.front());
    }
    if (node->kind != K::Splat) return {};
    lanes[0] = node->operands.front();
    auto result = target_instruction(convert ? Opcode::VpackSignedToFloat : Opcode::VshuffleSingles,
                                     value.location);
    result.defs = {reg(value.id)};
    unsigned mask = 0;
    for (unsigned k = 0; k < lanes.size(); ++k) {
        const auto& input = get(lanes[k]);
        if (convert) {
            if (input.kind != K::Cast || input.cast != mir::CastOperation::ZeroExtend) return {};
            result.uses.push_back(reg(input.id));
        } else {
            if (input.kind != K::ExtractElement || get(input.operands[0]).type != value.type) return {};
            const auto& index = get(input.operands[1]);
            if (index.kind != K::ConstantInteger || index.integer_high || index.integer >= 4) return {};
            mask |= static_cast<unsigned>(index.integer) << (2 * k);
            if (k % 2 == 0) result.uses.push_back(reg(input.operands[0]));
            else if (result.uses.back() != reg(input.operands[0])) return {};
        }
    }
    for (auto use : result.uses) result.operands.push_back(register_operand(use));
    if (!convert) result.operands.push_back(immediate_operand(mask, 0, machine::i32));
    result.operands.push_back(vector_metadata(value.type));
    for (auto name : {"xmm0", "xmm1", "xmm2"}) append_fixed_clobber(result, name, machine::i128);
    if (convert) append_fixed_clobber(result, "rax", machine::i64);
    return result;
}

// A source vector cast can expose all 32 bits. Scalar conversion
// through a 64-bit register returns zero there for a NaN, whereas
// CVTTPS2DQ returns INT_MIN. The loop planner bounds finite inputs
// before forming a narrowing chain. Check that no other use can
// observe the high bits of that intermediate, even after CSE.
bool MachineLowerer::narrow_conversion(mir::ValueId id, const mir::UseLists& uses) const {
    using I = mir::IntrinsicOperation;
    const auto all = [&](mir::ValueId input, auto accept) {
        const auto& users = uses.uses(input);
        return !users.empty() && std::ranges::all_of(users, [&](const mir::ValueUse& use) {
            if (!use.user) return false;
            const auto& op = source_->values[use.user->value];
            return op.kind == mir::ValueKind::Intrinsic && accept(op);
        });
    };
    return all(id, [&](const auto& op) {
        if (op.intrinsic == I::TruncateLanes || op.intrinsic == I::SaturateSignedToUnsigned) return true;
        return op.intrinsic == I::SaturateSigned && all(op.id, [](const auto& narrow) {
            return narrow.intrinsic == I::SaturateSignedToUnsigned;
        });
    });
}

// AVX2 packs and unpacks within each 128-bit half. A matched pair
// of single-use expressions between them needs no exchange of the
// middle quarters. Any other use would observe the changed order.
void MachineLowerer::local_pack(const mir::ManagedValue& pack, const mir::UseLists& uses) {
    using I = mir::IntrinsicOperation;
    using K = mir::ValueKind;
    using B = mir::BinaryOperation;
    std::vector<mir::ValueId> leaves;
    const auto halves = [&](auto& self, mir::ValueId lo, mir::ValueId hi, unsigned depth) -> bool {
        const auto& a = source_->values[lo.value];
        const auto& b = source_->values[hi.value];
        if (lo == hi && a.kind == K::Splat) return true;
        if (depth > 32 || a.kind != b.kind || a.type != b.type ||
            uses.uses(lo).size() != 1 || uses.uses(hi).size() != 1) return false;
        if (a.kind == K::Intrinsic &&
            ((a.intrinsic == I::ZeroExtendLow && b.intrinsic == I::ZeroExtendHigh) ||
             (a.intrinsic == I::SignExtendLow && b.intrinsic == I::SignExtendHigh)) &&
            a.operands == b.operands) {
            leaves.push_back(lo);
            leaves.push_back(hi);
            return true;
        }
        if (a.kind != K::Binary || a.binary != b.binary) return false;
        switch (a.binary) {
        case B::Add: case B::Subtract: case B::Multiply:
        case B::BitAnd: case B::BitOr: case B::BitXor:
        case B::ShiftLeft: case B::ShiftRightArithmetic: case B::ShiftRightLogical:
            return self(self, a.operands[0], b.operands[0], depth + 1) &&
                   self(self, a.operands[1], b.operands[1], depth + 1);
        default: return false;
        }
    };
    if (!halves(halves, pack.operands[0], pack.operands[1], 0)) return;
    local_packs_.insert(pack.id.value);
    for (auto id : leaves) local_packs_.insert(id.value);
}

void MachineLowerer::price_shuffle_indices() {
    priced_permutations_ = true;
    const auto& target = subtarget_.target();
    const auto& abi = *abi_model(current_.abi);
    const auto model = target.cost_model.register_pressure(subtarget_, options_, {});
    const auto reserved = std::ranges::count_if(model.floating.registers,
        [&](auto name) { return register_reserved(target, options_, abi, name); });
    const auto price = [&](std::span<const mir::BlockId> blocks, bool repeated) {
        using Key = std::pair<unsigned, mir::LaneMask>;
        std::map<Key, std::vector<unsigned>> indices;
        unsigned width = 256;
        for (auto member : blocks) {
            for (auto id : source_->blocks[member.value].values) {
                const auto& op = source_->values[id.value];
                if (!mir::is_permutation(op) || op.operands.size() != 1) continue;
                const unsigned bits = type_bits(hir_, op.type);
                if (bits < 256) continue;
                const auto& type = hir_.type(op.type);
                const auto mask = mir::permutation_mask(op);
                const LanePermutation query{type_bits(hir_, *type.element), vector_is_floating(hir_, op.type),
                                            {mask.data(), static_cast<std::size_t>(type.lanes)}};
                const auto plan = price_permutation(subtarget_, query, true);
                if (!plan || plan->steps.size() != 1 ||
                    plan->steps.front().instruction != InstructionCostId{x86_64::Instruction::Vpermd}) continue;
                width = std::max(width, bits);
                indices[{op.type.value, mask}].push_back(id.value);
            }
        }
        if (!repeated) std::erase_if(indices, [](const auto& item) { return item.second.size() == 1; });
        const auto colors = static_cast<unsigned>(indices.size()) + static_cast<unsigned>(reserved);
        if (indices.empty() || !mir::packed_output_pressure_fits(*source_, hir_, subtarget_, options_,
                                                                   blocks, width, colors)) return;
        for (const auto& [key, ids] : indices)
            resident_permutations_.insert(ids.begin(), ids.end());
    };
    const mir::DominatorTree dom(*source_);
    const mir::LoopForest forest(*source_, dom);
    std::vector<bool> in_loop(source_->blocks.size());
    for (const auto& loop : forest.loops()) {
        std::vector<mir::BlockId> blocks;
        for (auto member : loop.blocks) {
            blocks.push_back(source_->blocks[member].id);
            in_loop[member] = true;
        }
        price(blocks, true);
    }
    for (const auto& block : source_->blocks)
        if (!in_loop[block.id.value]) price({&block.id, 1}, false);
}

machine::Instruction MachineLowerer::lower_permutation(const mir::ManagedValue& value,
                                       std::vector<machine::Instruction>& before) {
    using I = x86_64::Instruction;
    const auto mask = mir::permutation_mask(value);
    const auto& type = hir_.type(value.type);
    const LanePermutation query{type_bits(hir_, *type.element), vector_is_floating(hir_, value.type),
                                {mask.data(), static_cast<std::size_t>(type.lanes)}};
    const auto out = reg(value.id);
    // The even differences and odd sums of the same operands are one
    // operation. The unused full-width expressions die in machine DCE.
    if (query.floating && query.element_bits == 32 && value.operands.size() == 2 &&
        subtarget_.has_feature(Feature::Sse3) && !options_.floating_environment.traps) {
        const auto& sub = source_->values[value.operands.front().value];
        const auto& add = source_->values[value.operands.back().value];
        bool alternating = sub.kind == mir::ValueKind::Binary && add.kind == mir::ValueKind::Binary &&
            sub.binary == mir::BinaryOperation::Subtract && add.binary == mir::BinaryOperation::Add &&
            sub.operands == add.operands;
        for (unsigned i = 0; i < query.count(); ++i)
            alternating &= mask[i] == (i % 2) * query.count() + i;
        if (alternating) {
            auto inst = target_instruction(Opcode::VpermuteLanes, value.location);
            const auto op = subtarget_.has_feature(Feature::Avx) ? I::Vaddsubps : I::Addsubps;
            inst.defs = {out};
            inst.uses = {reg(sub.operands.front()), reg(sub.operands.back())};
            inst.operands = {register_operand(inst.uses[0]), register_operand(inst.uses[1]),
                             immediate_operand(0, InstructionCostId{op}.value, machine::i128),
                             vector_metadata(value.type)};
            return inst;
        }
    }
    auto plan = subtarget_.lane_permutation(query);
    if (query.bits() >= 256 && value.operands.size() == 1 && plan && plan->steps.size() > 1 &&
        options_.move_loop_invariants && options_.optimize_for == OptimizationGoal::Speed &&
        allocates_registers() && subtarget_.has_feature(Feature::Avx2)) {
        if (!priced_permutations_) price_shuffle_indices();
        if (resident_permutations_.contains(value.id.value))
            plan = price_permutation(subtarget_, query, true);
    }
    return lower_lane_steps(value, before, plan, &query);
}

machine::Instruction MachineLowerer::lower_lane_steps(const mir::ManagedValue& value,
                                      std::vector<machine::Instruction>& before,
                                      const std::optional<PermutationRecipe>& plan,
                                      const LanePermutation* query) {
    using I = x86_64::Instruction;
    const auto out = reg(value.id);
    if (!plan) {
        diagnostics_.error(value.location, "unsupported x86-64 vector permutation");
        return machine::implicit_def(out, value.location);
    }
    std::vector<machine::Register> regs{reg(value.operands.front()), reg(value.operands.back())};
    const auto width = out.mode.bits;
    if (plan->steps.empty()) return boundary_copy(out, regs.front(), machine::implicit_def(out, value.location), false);
    const auto temp = [&] { return scalar_temporary(out.mode, value.location, machine::VirtualRegisterClass::Vector); };
    for (const auto& step : plan->steps) {
        const bool last = &step == &plan->steps.back();
        const auto op = static_cast<I>(step.instruction.value);
        const bool byte_mask = op == I::Pshufb || op == I::Vpshufb;
        auto inst = target_instruction(byte_mask ? Opcode::VshuffleBytes :
                                       op == I::Por ? Opcode::Vor : Opcode::VpermuteLanes, value.location);
        const auto result = last ? out : temp();
        inst.defs = {result};
        inst.uses = {regs[step.left]};
        const bool literal_mask = op == I::Pand || op == I::Vpand || step.right == literal_operand;
        if (byte_mask || literal_mask || op == I::Vpermd) {
            std::array<std::uint8_t, 64> bytes{};
            if (step.right == literal_operand && step.immediate) {
                for (unsigned i = 0; i < bytes.size(); ++i)
                    bytes[i] = static_cast<std::uint8_t>(lane_byte(static_cast<LaneLiteral>(step.immediate),
                        step.element_bits, i, static_cast<unsigned>(value.integer)));
            } else if (byte_mask && step.element_bits) {
                for (unsigned i = 0; i < bytes.size(); ++i)
                    bytes[i] = static_cast<std::uint8_t>(2 * (i % 8) + step.immediate);
            } else if (literal_mask) {
                const auto n = op == I::Pand || op == I::Vpand ? 1U : step.element_bits / 8;
                if (n) for (unsigned i = 0; i < bytes.size(); ++i)
                    bytes[i] = i % (2 * n) < n ? 255 : 0;
            } else bytes = permutation_bytes<64>(*query, step.left);
            if (op == I::Vpermd) {
                // VPERMD takes one little-endian dword per lane.
                for (unsigned i = 0; i < bytes.size(); ++i)
                    bytes[i] = i % 4 ? 0 : bytes[i] / 4;
            }
            const LiteralKey key{width, bytes};
            auto found = shuffle_literals_.find(key);
            if (found == shuffle_literals_.end()) {
                auto literal = target_instruction(Opcode::Vconstant, value.location);
                literal.defs = {temp()};
                for (unsigned i = 0; i < width / 8; ++i)
                    literal.operands.push_back(immediate_operand(bytes[i], 0, machine::i8));
                literal.operands.push_back(immediate_operand(8, width / 8, machine::i128));
                found = shuffle_literals_.emplace(key, literal.defs.front()).first;
                before.push_back(std::move(literal));
            }
            const auto indices = found->second;
            if (byte_mask || literal_mask) {
                // A nibble lookup shuffles a literal table with
                // computed indices. A fixed shuffle does the reverse.
                if (byte_mask && step.right == literal_operand &&
                    lookup_table(static_cast<LaneLiteral>(step.immediate)))
                    inst.uses = {indices, regs[step.left]};
                else inst.uses.push_back(indices);
                if (byte_mask && !subtarget_.has_feature(Feature::Avx))
                    append_fixed_clobber(inst, "xmm2", machine::i128);
            } else inst.uses = {indices, regs[step.left]};
        } else if (op == I::Por || (permutation_word(step.instruction).form != PermutationWord::Unary &&
                                  permutation_word(step.instruction).form != PermutationWord::Shift &&
                                  permutation_word(step.instruction).form != PermutationWord::Convert)) {
            inst.uses.push_back(regs[step.right]);
        }
        for (auto input : inst.uses) inst.operands.push_back(register_operand(input));
        if (!byte_mask && op != I::Por)
            inst.operands.push_back(immediate_operand(step.immediate, step.instruction.value, machine::i128));
        inst.operands.push_back(vector_metadata(value.type));
        if (last) return inst;
        before.push_back(std::move(inst));
        regs.push_back(result);
    }
    std::abort();
}

} // namespace cross::x86_64
