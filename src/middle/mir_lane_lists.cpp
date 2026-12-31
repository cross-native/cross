// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Vectors that a chain of inserts with constant indices builds lane by lane.
// The same lanes can come from one shuffle of the registers that already hold
// them, from one load, from a vector that has most of them in place, from a
// splat and a sum, or from a tree of interleaved pairs where the target
// inserts a lane with several instructions.
#include "middle/mir_permutation.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_vector_lowering.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <optional>
#include <unordered_map>

namespace cross::mir {
namespace {

using K = ValueKind;
using Op = CostedVectorOperation;

class LaneLists {
public:
    LaneLists(ManagedFunction& function, hir::Module& module, const Subtarget& target,
              const CompilerOptions& options)
        : f_(function), m_(module), target_(target), options_(options) {}

    bool run() {
        const auto list = [&](const ManagedValue& v) {
            if (v.kind != K::InsertElement || !index(v.operands[1])) return false;
            const auto& type = m_.type(v.type);
            const auto& lane = m_.type(*type.element);
            return !type.scalable && type.lanes <= mask_lanes && lane.builtin != BuiltinType::Bool &&
                   hir::type_bits(m_, *type.element) <= 64 &&
                   std::ranges::any_of(target_.vector_widths(), [&](const auto& width) {
                       return width.bits == hir::type_bits(m_, v.type);
                   });
        };
        if (std::ranges::none_of(f_.values, list)) return false;
        uses_.resize(f_.values.size());
        std::vector<bool> continued(f_.values.size());
        for (const auto& block : f_.blocks) {
            for (const auto id : block.values) {
                const auto& v = f_.values[id.value];
                for (const auto operand : v.operands) ++uses_[operand.value];
                for (const auto& edge : v.incoming) ++uses_[edge.value.value];
                for (const auto& argument : v.call_arguments)
                    if (argument.value) ++uses_[argument.value->value];
                if (list(v)) continued[v.operands[0].value] = true;
            }
            if (block.terminator.value) ++uses_[block.terminator.value->value];
        }
        bool changed = false;
        for (const auto& block : f_.blocks) {
            block_ = &block;
            for (const auto id : block.values) {
                if (!list(f_.values[id.value]) || (continued[id.value] && uses_[id.value] == 1)) continue;
                at_ = id;
                type_ = f_.values[id.value].type;
                if (const auto result = rebuild()) {
                    replacements_.add(id, *result);
                    changed = true;
                }
            }
        }
        if (changed) finish();
        return changed;
    }

private:
    static constexpr unsigned mask_lanes = std::tuple_size_v<LaneMask>;

    const ManagedValue& get(ValueId id) const { return f_.values[id.value]; }

    std::optional<unsigned> index(ValueId id) const {
        const auto& v = f_.values[id.value];
        if (v.kind != K::ConstantInteger || v.integer_high || v.integer >= mask_lanes) return std::nullopt;
        return static_cast<unsigned>(v.integer);
    }

    // The lane of a vector of the list's own type that a scalar is.
    struct Source { ValueId vector; unsigned lane; };
    std::optional<Source> extracted(ValueId id) const {
        const auto& v = get(id);
        if (v.kind != K::ExtractElement || get(v.operands[0]).type != type_) return std::nullopt;
        const auto lane = index(v.operands[1]);
        if (!lane || *lane >= count_) return std::nullopt;
        return Source{v.operands[0], *lane};
    }

    ValueId append(ValueId at, ManagedValue v) {
        const ValueId id{static_cast<std::uint32_t>(f_.values.size())};
        v.id = id;
        f_.values.push_back(std::move(v));
        before_[at.value].push_back(id);
        return id;
    }

    ValueId emit(K kind, hir::TypeId type, std::vector<ValueId> operands, std::uint64_t integer = 0) {
        ManagedValue v;
        v.location = get(at_).location;
        v.inline_site = get(at_).inline_site;
        v.kind = kind;
        v.type = type;
        v.operands = std::move(operands);
        v.integer = integer;
        return append(at_, std::move(v));
    }

    ValueId insert(ValueId vector, unsigned lane, ValueId scalar) {
        const auto position = emit(K::ConstantInteger, *m_.builtin(BuiltinType::Uptr), {}, lane);
        return emit(K::InsertElement, type_, {vector, position, scalar});
    }

    std::optional<unsigned> price(Op op) const {
        const auto code = target_.vector_operation({op, bits_, bits_ * count_, floating_});
        if (!code || code->empty()) return std::nullopt;
        unsigned result = 0;
        for (const auto id : *code) result += std::max(1U, target_.instruction_cost(id).issue);
        return result;
    }

    LanePermutation query(const LaneMask& mask) const { return {bits_, floating_, {mask.data(), count_}}; }

    std::optional<ValueId> rebuild() {
        const auto& type = m_.type(type_);
        count_ = type.lanes;
        bits_ = hir::type_bits(m_, *type.element);
        floating_ = is_floating(m_, *type.element);
        lanes_ = {};
        inserts_ = 0;
        base_ = at_;
        // A vector with other readers stays, and the rest builds on it.
        while (get(base_).kind == K::InsertElement && (base_ == at_ || uses_[base_.value] == 1)) {
            const auto lane = index(get(base_).operands[1]);
            if (!lane || *lane >= count_) break;
            if (!lanes_[*lane]) lanes_[*lane] = get(base_).operands[2];
            ++inserts_;
            base_ = get(base_).operands[0];
        }
        if (get(base_).kind == K::Splat)
            for (unsigned i = 0; i < count_; ++i)
                if (!lanes_[i]) lanes_[i] = get(base_).operands[0];
        complete_ = std::all_of(lanes_.begin(), lanes_.begin() + count_, [](const auto& v) { return v.has_value(); });
        insert_ = price(floating_ ? Op::InsertFloat : Op::InsertInteger).value_or(1);
        if (auto result = shuffled()) return result;
        if (!complete_) return std::nullopt;
        if (auto result = loaded()) return result;
        if (auto result = kept()) return result;
        if (auto result = spread()) return result;
        // A target can still know this order of lanes, as the last lane of one
        // vector in front of another.
        if (std::all_of(lanes_.begin(), lanes_.begin() + count_, [&](const auto& v) { return extracted(*v).has_value(); }))
            return std::nullopt;
        return paired();
    }

    // Every lane comes from one or two registers.
    std::optional<ValueId> shuffled() {
        if (!std::has_single_bit(count_)) return std::nullopt;
        std::vector<ValueId> sources;
        LaneMask mask{};
        bool moved = false;
        for (unsigned i = 0; i < count_; ++i) {
            Source source{base_, i};
            if (lanes_[i] && get(base_).kind != K::Splat) {
                const auto lane = extracted(*lanes_[i]);
                if (!lane) return std::nullopt;
                source = *lane;
                moved = true;
            } else if (lanes_[i]) {
                if (const auto lane = extracted(*lanes_[i])) source = *lane, moved = true;
                else if (*lanes_[i] != get(base_).operands[0]) return std::nullopt;
            }
            auto at = std::ranges::find(sources, source.vector);
            if (at == sources.end()) {
                if (sources.size() == 2) return std::nullopt;
                at = sources.insert(sources.end(), source.vector);
            }
            mask[i] = static_cast<std::uint8_t>((at - sources.begin()) * count_ + source.lane);
        }
        if (!moved) return std::nullopt;
        const auto recipe = target_.lane_permutation(query(mask));
        if (!recipe || recipe->issue > inserts_ * insert_) return std::nullopt;
        return permute(mask, sources);
    }

    ValueId permute(const LaneMask& mask, std::span<const ValueId> sources) {
        return permute_lanes(f_, target_, query(mask), sources, [&](ManagedValue v) {
            v.location = get(at_).location;
            v.inline_site = get(at_).inline_site;
            return append(at_, std::move(v));
        });
    }

    // A constant added to an index at address width is part of the distance.
    MemoryAddress displaced(MemoryAddress address) const {
        while (address.index) {
            const auto& sum = get(*address.index);
            const auto bits = hir::type_bits(m_, sum.type);
            if (sum.kind != K::Binary || bits != m_.address_bits || bits > 64 ||
                (sum.binary != BinaryOperation::Add && sum.binary != BinaryOperation::Subtract)) break;
            const auto& term = get(sum.operands[1]);
            if (term.kind != K::ConstantInteger) break;
            const auto value = static_cast<std::int64_t>(term.integer << (64 - bits)) >> (64 - bits);
            const auto distance = static_cast<std::uint64_t>(value) * address.scale;
            address.offset = static_cast<std::int64_t>(static_cast<std::uint64_t>(address.offset) +
                (sum.binary == BinaryOperation::Add ? distance : 0 - distance));
            address.index = sum.operands[0];
        }
        return address;
    }

    // Consecutive memory holds the lanes, in this or another order, and
    // nothing writes between the reads.
    std::optional<ValueId> loaded() {
        const auto bytes = bits_ / 8;
        std::array<ValueId, mask_lanes> reads;
        std::vector<MemoryAddress> addresses;
        std::size_t low = block_->values.size(), high = 0;
        if (!analysis_) analysis_.emplace(f_, m_, target_.target());
        for (unsigned i = 0; i < count_; ++i) {
            // The type of a pointed-to scalar can be qualified.
            auto id = *lanes_[i];
            while (uses_[id.value] == 1 && get(id).kind == K::Cast &&
                   get(id).cast == CastOperation::Reinterpret) id = get(id).operands[0];
            const auto& v = get(id);
            if ((v.kind != K::PointerLoad && v.kind != K::IndexedLoad) || v.is_volatile_access ||
                uses_[id.value] != 1) return std::nullopt;
            const auto access = analysis_->access(v);
            const auto at = std::ranges::find(block_->values, id);
            if (!access || access->size != bytes || at == block_->values.end()) return std::nullopt;
            const auto position = static_cast<std::size_t>(at - block_->values.begin());
            low = std::min(low, position);
            high = std::max(high, position);
            reads[i] = id;
            addresses.push_back(displaced(access->address));
        }
        const auto start = static_cast<unsigned>(
            std::ranges::min_element(addresses, {}, &MemoryAddress::offset) - addresses.begin());
        LaneMask mask{};
        std::uint32_t read{};
        for (unsigned i = 0; i < count_; ++i) {
            const auto distance = static_cast<std::uint64_t>(addresses[i].offset) -
                                  static_cast<std::uint64_t>(addresses[start].offset);
            auto origin = addresses[i];
            origin.offset = addresses[start].offset;
            if (!(origin == addresses[start]) || distance % bytes || distance / bytes >= count_)
                return std::nullopt;
            mask[i] = static_cast<std::uint8_t>(distance / bytes);
            read |= std::uint32_t{1} << mask[i];
        }
        if (read != ~std::uint32_t{} >> (32 - count_)) return std::nullopt;
        for (auto i = low; i <= high; ++i) {
            const auto& v = get(block_->values[i]);
            if (v.effect_output && (!load_kind(v.kind) || v.is_volatile_access)) return std::nullopt;
        }
        const bool ordered = std::is_sorted(mask.begin(), mask.begin() + count_);
        const auto recipe = target_.lane_permutation(query(mask));
        const auto first = reads[start];
        auto wide = get(first);
        const auto alignment = wide.memory_alignment ? wide.memory_alignment : bytes;
        const auto cost = target_.memory_access_instructions(options_,
            {bytes * count_, alignment, false, true, false, 1});
        if (!cost || (!ordered && !recipe) || cost + (ordered ? 0 : recipe->issue) > inserts_) return std::nullopt;
        const auto address = [&](K kind, hir::TypeId type, std::vector<ValueId> operands) {
            ManagedValue v;
            v.location = wide.location;
            v.inline_site = wide.inline_site;
            v.kind = kind;
            v.type = type;
            v.operands = std::move(operands);
            return append(first, std::move(v));
        };
        auto pointer = wide.operands[0];
        const auto space = m_.type(get(pointer).type).address_space;
        if (wide.kind == K::IndexedLoad) pointer = address(K::IndexedAddress, get(pointer).type, wide.operands);
        wide.kind = K::PointerLoad;
        wide.operands = {address(K::Cast, m_.pointer_to(type_, space), {pointer})};
        wide.type = type_;
        wide.memory_alignment = alignment;
        wide.type_classes = 0;
        wide.access_record.reset();
        wide.access_offset.reset();
        wide.access_begin = wide.access_end = 0;
        const auto result = append(first, std::move(wide));
        reads_.emplace_back(first, result);
        const std::array sources{result};
        return ordered ? result : permute(mask, sources);
    }

    // One vector has some of the lanes in place, so only the others enter it.
    std::optional<ValueId> kept() {
        std::optional<ValueId> best;
        unsigned most = 0;
        for (unsigned i = 0; i < count_; ++i) {
            const auto source = extracted(*lanes_[i]);
            if (!source || source->lane != i || source->vector == best) continue;
            unsigned same = 0;
            for (unsigned j = i; j < count_; ++j) {
                const auto other = extracted(*lanes_[j]);
                same += other && other->lane == j && other->vector == source->vector;
            }
            if (same > most) best = source->vector, most = same;
        }
        if (!best || count_ - most >= inserts_) return std::nullopt;
        auto result = *best;
        for (unsigned i = 0; i < count_; ++i) {
            const auto source = extracted(*lanes_[i]);
            if (!source || source->lane != i || source->vector != *best) result = insert(result, i, *lanes_[i]);
        }
        return result;
    }

    // One integer at constant distances: its splat and a vector of these.
    std::optional<ValueId> spread() {
        const auto sum = floating_ ? std::nullopt : price(Op::Add);
        if (!sum) return std::nullopt;
        const auto mask = ~std::uint64_t{} >> (64 - bits_);
        std::array<std::uint64_t, mask_lanes> distances{};
        std::optional<ValueId> base;
        unsigned sums = 0;
        for (unsigned i = 0; i < count_; ++i) {
            auto scalar = *lanes_[i];
            const auto& v = get(scalar);
            if (v.kind == K::Binary && (v.binary == BinaryOperation::Add || v.binary == BinaryOperation::Subtract) &&
                get(v.operands[1]).kind == K::ConstantInteger) {
                const auto distance = get(v.operands[1]).integer;
                distances[i] = (v.binary == BinaryOperation::Add ? distance : 0 - distance) & mask;
                sums += uses_[scalar.value] == 1;
                scalar = v.operands[0];
            }
            if (base && *base != scalar) return std::nullopt;
            base = scalar;
        }
        // Both forms move an integer into a vector register first.
        if (!sums || 2 + *sum >= sums + (count_ - 1) * insert_) return std::nullopt;
        const auto distance = [&](unsigned i) { return emit(K::ConstantInteger, *m_.type(type_).element, {}, distances[i]); };
        auto offsets = emit(K::Splat, type_, {distance(0)});
        for (unsigned i = 1; i < count_; ++i)
            if (distances[i] != distances[0]) offsets = insert(offsets, i, distance(i));
        const auto result = emit(K::Binary, type_, {emit(K::Splat, type_, {*base}), offsets});
        f_.values[result.value].binary = BinaryOperation::Add;
        return result;
    }

    bool constant(unsigned lane) const {
        const auto kind = get(*lanes_[lane]).kind;
        return kind == K::ConstantInteger || kind == K::ConstantFloating;
    }

    // The scalar in lane 0; no reader looks at the other lanes.
    ValueId low(ValueId scalar) { return insert(emit(K::Undefined, type_, {}), 0, scalar); }

    // Independent scalars: neighbors join in pairs and then in one register,
    // unless inserting them one after the other is as cheap. Such a chain
    // starts from nothing, since it overwrites every lane; a splat can still
    // be the better start when it supplies several of them.
    std::optional<ValueId> paired() {
        unsigned constants = 0;
        for (unsigned i = 0; i < count_; ++i) constants += constant(i);
        // An integer enters a vector register first.
        const unsigned entry = floating_ ? 0 : 1, variables = count_ - constants;
        const unsigned chain = !constants ? entry + (variables - 1) * insert_
            : 1 + (constant(0) ? variables * insert_ : 1 + entry + (variables - 1) * insert_);
        const unsigned present = get(base_).kind == K::Undefined ? entry + (inserts_ - 1) * insert_
            : 1 + (get(base_).kind == K::Splat ? entry : 0) + inserts_ * insert_;
        if (count_ == 4 && bits_ == 32) {
            constexpr LaneMask interleave{0, 4, 1, 5}, join{0, 1, 4, 5};
            const auto pair = target_.lane_permutation(query(interleave));
            const auto halves = target_.lane_permutation(query(join));
            if (pair && halves) {
                const bool same = lanes_[0] == lanes_[2] && lanes_[1] == lanes_[3];
                unsigned tree = halves->issue;
                for (unsigned i = 0; i < (same ? 2U : 4U); i += 2)
                    tree += constant(i) && constant(i + 1) ? 1
                        : pair->issue + (constant(i) ? 1 : entry) + (constant(i + 1) ? 1 : entry);
                if (variables && tree < std::min(chain, present)) {
                    std::array<ValueId, 2> half;
                    for (unsigned i = 0; i < 2; ++i) {
                        if (i && same) { half[1] = half[0]; continue; }
                        const auto left = *lanes_[2 * i], right = *lanes_[2 * i + 1];
                        if (constant(2 * i) && constant(2 * i + 1)) {
                            half[i] = insert(emit(K::Splat, type_, {left}), 1, right);
                            continue;
                        }
                        const std::array inputs{low(left), low(right)};
                        half[i] = permute(interleave, inputs);
                    }
                    return permute(join, half);
                }
            }
        }
        if (constants || chain >= present) return std::nullopt;
        auto result = emit(K::Undefined, type_, {});
        for (unsigned i = 0; i < count_; ++i) result = insert(result, i, *lanes_[i]);
        return result;
    }

    void finish() {
        for (auto& block : f_.blocks) {
            std::vector<ValueId> values;
            values.reserve(block.values.size());
            for (const auto id : block.values) {
                if (const auto added = before_.find(id.value); added != before_.end())
                    values.insert(values.end(), added->second.begin(), added->second.end());
                values.push_back(id);
            }
            block.values = std::move(values);
        }
        // The wide read takes the place of the first in the effect chain; the
        // others leave it with the scalars that nothing reads.
        for (const auto& [old, wide] : reads_) {
            auto& read = f_.values[old.value];
            if (read.effect_output && read.effect_output != read.effect_input)
                f_.effects[read.effect_output->value].operation = wide;
            read.effect_input.reset();
            read.effect_output.reset();
        }
        replacements_.apply(f_);
    }

    ManagedFunction& f_;
    hir::Module& m_;
    const Subtarget& target_;
    const CompilerOptions& options_;
    std::vector<unsigned> uses_;
    const ManagedBlock* block_{};
    ValueId at_, base_;
    hir::TypeId type_;
    unsigned count_{}, bits_{}, inserts_{}, insert_{};
    bool floating_{}, complete_{};
    std::array<std::optional<ValueId>, mask_lanes> lanes_{};
    std::optional<AccessAnalysis> analysis_;
    std::unordered_map<std::uint32_t, std::vector<ValueId>> before_;
    std::vector<std::pair<ValueId, ValueId>> reads_;
    ValueReplacements replacements_;
};

} // namespace

bool combine_lane_lists(ManagedFunction& function, hir::Module& module, const Subtarget& target,
                        const CompilerOptions& options) {
    return LaneLists(function, module, target, options).run();
}

} // namespace cross::mir
