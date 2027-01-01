// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_access_merge.hpp"
#include "middle/mir_loop_builder.hpp"
#include "middle/mir_share.hpp"
#include "middle/mir_transform.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <set>

namespace cross::mir {
namespace {

using B = BinaryOperation;
using C = CastOperation;
using K = ValueKind;
using detail::integer_bits;

std::uint64_t ones(unsigned bits) { return bits ? UINT64_MAX >> (64 - bits) : 0; }

bool effectful(const ManagedValue& value) { return value.effect_input || value.effect_output; }

// An access of BITS bits of memory that hold an integer's bits from SHIFT up,
// or CONSTANT where a store writes one.
struct Piece {
    ValueId access;
    std::size_t position{}; // In its block.
    MemoryAccess memory;
    unsigned bits{};
    unsigned alignment{};
    unsigned shift{};
    std::uint64_t constant{};
};

// How pieces in the order of their addresses form one access: the integer's
// lowest bit there, the width, and whether the bytes lie in the other order.
struct Arrangement {
    unsigned shift{};
    unsigned bits{};
    bool swap{};
};

// Accesses of consecutive pieces of memory become one where an OR tree joins
// what they load into one integer, or where they store the pieces of one
// integer or constants, if the target prices the wide access, a byte swap
// included, below them. The access takes the alignment proven for its lowest
// piece. Lineage: GCC gimple-ssa-store-merging.cc (which also finds byte-swapped
// loads), LLVM's load and store merging in SelectionDAG and AggressiveInstCombine.
class AccessMerger {
public:
    AccessMerger(ManagedFunction& function, hir::Module& module, const Subtarget& subtarget,
                 const CompilerOptions& options)
        : function_(function), module_(module), subtarget_(subtarget), options_(options),
          little_(subtarget.target().data_layout.byte_order == ByteOrder::Little) {}

    std::vector<ValueId> native_pieces(BlockId block, ValueId root) {
        if (function_.values[root.value].rare->patch_sink ||
            !collect(block, root, root, 0, std::numeric_limits<unsigned>::max()) ||
            load_width() != integer_bits(module_, function_.values[root.value].type)) return {};
        const auto form = arrange(pieces_);
        if (!form || form->swap || form->shift) return {};
        std::vector<ValueId> result;
        for (const auto& part : pieces_) result.push_back(part.access);
        return result;
    }

    bool merge_loads() {
        std::vector<bool> joined(function_.values.size());
        std::vector<bool> widened(function_.values.size());
        const auto first_new = function_.values.size();
        for (auto& block : function_.blocks) {
            // Larger trees first: the roots of smaller ones come before them.
            for (auto i = block.values.size(); i-- > 0;) {
                const auto root = block.values[i];
                if (root.value >= first_new || joined[root.value]) continue;
                const auto& value = function_.values[root.value];
                if (value.kind != K::Binary || !joins(value.binary) ||
                    !std::ranges::all_of(value.operands, [&](ValueId id) { return branches(id); })) continue;
                tree_.clear();
                pieces_.clear();
                if (!collect(block.id, root, root, 0, std::numeric_limits<unsigned>::max())) continue;
                const auto bits = load_width();
                if (!bits) continue;
                if (const auto wide = widen_loads(block, i, bits)) {
                    for (const auto id : tree_)
                        if (id != root) joined[id.value] = true;
                    widened[wide->value] = true;
                } else if (store_bytes(block.id, root)) {
                    for (const auto id : tree_) joined[id.value] = true;
                }
            }
        }
        if (!before_.empty()) {
            insert_before();
            chain_effects(function_);
        } else if (std::ranges::none_of(widened, [](bool value) { return value; })) return false;
        // The low piece's value now holds the bytes of the others too.
        discard_debug_values(function_, [&](ValueId id) { return id.value < widened.size() && widened[id.value]; });
        return true;
    }

    bool merge_stores() {
        for (const auto& block : function_.blocks) {
            runs_.clear();
            // A field update is a read and a write. Require four
            // consecutive effects, so no other access observes the first.
            std::array<ValueId, 3> previous{};
            unsigned seen = 0;
            for (std::size_t i = 0; i < block.values.size(); ++i) {
                const auto id = block.values[i];
                const auto& value = function_.values[id.value];
                if (!effectful(value)) continue;
                if (value.bit_field_region && value.kind == K::PointerStore && seen >= 3 && options_.tree_dce &&
                    combine_fields(previous[0], previous[1], previous[2], id)) {
                    seen = 0;
                    continue;
                }
                previous[0] = previous[1];
                previous[1] = previous[2];
                previous[2] = id;
                ++seen;
                const auto stored = stored_piece(id, i);
                if (!stored && runs_.empty()) continue;
                const auto access = plain(value) ? analysis().access(value) : std::nullopt;
                const bool reads = loads(value);
                Run* home = nullptr;
                for (auto run = runs_.begin(); run != runs_.end();) {
                    // A piece moves down to the last store of its access,
                    // past what does not touch its bytes.
                    const bool clear = access && std::ranges::none_of(run->pieces, [&](const Piece& piece) {
                        return reads ? analysis().may_read_written(piece.memory, *access)
                                     : analysis().may_alias(piece.memory, *access);
                    });
                    if (!clear) {
                        close(*run);
                        run = runs_.erase(run);
                        continue;
                    }
                    if (stored && run->source == stored->first &&
                        same_storage(run->pieces.front().memory.address, stored->second.memory.address)) home = &*run;
                    ++run;
                }
                if (!stored) continue;
                if (home) {
                    home->pieces.push_back(stored->second);
                } else {
                    if (runs_.size() == 4) {
                        close(runs_.front());
                        runs_.erase(runs_.begin());
                    }
                    runs_.push_back({stored->first, {stored->second}});
                }
            }
            for (auto& run : runs_) close(run);
        }
        if (removed_.empty()) return false;
        insert_before();
        remove_effectful_values(function_, removed_);
        return true;
    }

private:
    void insert_before() {
        for (auto& block : function_.blocks) {
            std::vector<ValueId> values;
            for (const auto id : block.values) {
                if (const auto found = before_.find(id.value); found != before_.end())
                    values.insert(values.end(), found->second.begin(), found->second.end());
                values.push_back(id);
            }
            block.values = std::move(values);
        }
    }

    struct Run {
        // The integer whose pieces the run stores; none for constants.
        std::optional<ValueId> source;
        std::vector<Piece> pieces;
    };

    // A partial store followed by a read of the containing word serializes
    // the updates on machines that cannot forward part of a load. Recognize
    // the two read/modify/write pairs by the exact masks in their expressions.
    struct Update {
        MemoryAccess memory;
        std::uint64_t keep{};
        std::optional<ValueId> bits;
    };

    std::optional<Update> update(ValueId read, ValueId write) {
        const auto& load = function_.values[read.value];
        const auto& store = function_.values[write.value];
        if (load.kind != K::PointerLoad || !load.partial_update_read || store.kind != K::PointerStore ||
            !store.bit_field_region || load.rare->patch_sink || store.rare->patch_sink ||
            load.operands.front() != store.operands.front() || load.is_volatile_access ||
            store.is_volatile_access || module_.type(function_.values[load.operands.front().value].type).address_space)
            return std::nullopt;
        const auto access = analysis().access(store);
        const auto width = integer_bits(module_, load.type);
        if (!access || !width || width > 32 || access->size * 8 != width ||
            load.type != unsigned_type(width) ||
            load.type != function_.values[store.operands[1].value].type) return std::nullopt;

        // Removing the narrow store also changes the value read by the
        // enclosing load. Its entire path to the second store must die.
        const auto single = [&](ValueId id) { return uses().uses(id).size() == 1; };
        auto id = store.operands[1];
        if (!single(id) || !single(read)) return std::nullopt;
        if (const auto& cast = function_.values[id.value]; cast.kind == K::Cast && cast.cast == C::Truncate)
            id = cast.operands.front();
        const auto& root = function_.values[id.value];
        if (!single(id) || root.rare->patch_sink) return std::nullopt;
        const bool join = root.kind == K::Binary && root.binary == B::BitOr;
        if (join && root.type != unsigned_type(32)) return std::nullopt;
        for (unsigned i = 0; i < (join ? 2U : 1U); ++i) {
            const auto& clear = join ? function_.values[root.operands[i].value] : root;
            if (clear.kind != K::Binary || clear.binary != B::BitAnd ||
                clear.rare->patch_sink || !single(clear.id)) continue;
            const unsigned side = constant(clear.operands[1]) ? 1 : 0;
            const auto mask = constant(clear.operands[side]);
            if (!mask) continue;
            auto old = clear.operands[1 - side];
            if (!single(old)) continue;
            if (const auto& cast = function_.values[old.value]; cast.kind == K::Cast && cast.cast == C::ZeroExtend)
                old = cast.operands.front();
            if (old == read) {
                Update result{*access, *mask & ones(width), {}};
                if (join) result.bits = root.operands[1 - i];
                return result;
            }
        }
        return std::nullopt;
    }

    bool combine_fields(ValueId a, ValueId b, ValueId c, ValueId d) {
        const auto left = update(a, b);
        if (!left || left->memory.size >= 4) return false;
        const auto right = update(c, d);
        if (!right || right->memory.size != 4 ||
            !same_storage(left->memory.address, right->memory.address)) return false;
        const auto delta = static_cast<std::uint64_t>(left->memory.address.offset) -
                           static_cast<std::uint64_t>(right->memory.address.offset);
        if (delta > 4 - left->memory.size) return false;
        const auto bytes = static_cast<unsigned>(left->memory.size);
        const auto shift = static_cast<unsigned>(8 * (little_ ? delta : 4 - bytes - delta));
        // The second update must keep exactly the bits written by the first.
        const auto field = ones(8 * bytes) ^ left->keep;
        if ((field << shift) != right->keep) return false;
        const auto cost = [&](ValueId access, unsigned size, bool store) {
            const auto align = function_.values[access.value].memory_alignment;
            return subtarget_.memory_access_instructions(options_, {size, align ? align : size, store, false});
        };
        // At most an extra shift. The OR and the second mask replace
        // those already in the word update.
        const auto store_cost = cost(b, bytes, true);
        const auto load_cost = cost(c, 4, false);
        const auto extra = left->bits && shift ? subtarget_.integer_operation_instructions(
            CostedIntegerOperation::ShiftLeft, {32, false, shift}).value_or(1) : 0;
        if (!store_cost || !load_cost || store_cost + load_cost <= extra) return false;

        const auto at = function_.values[d.value];
        auto& before = before_[d.value];
        const auto type = unsigned_type(32);
        auto value = right->bits;
        if (left->bits) {
            auto first = *left->bits;
            // Move an existing shift straight to the top of the word.
            const auto& source = function_.values[first.value];
            const auto high = static_cast<unsigned>(std::countr_zero(right->keep));
            if (high >= shift && right->keep == (ones(32) ^ ones(high)) &&
                source.kind == K::Binary && source.binary == B::ShiftLeft &&
                constant(source.operands[1]) == high - shift && !source.rare->patch_sink) {
                const auto input = source.operands[0];
                const auto count = append(before, integer(type, high), at);
                first = append(before, binary(type, B::ShiftLeft, input, count), at);
            } else {
                if (shift) {
                    const auto count = append(before, integer(type, shift), at);
                    first = append(before, binary(type, B::ShiftLeft, first, count), at);
                }
                const auto mask = append(before, integer(type, right->keep), at);
                first = append(before, binary(type, B::BitAnd, first, mask), at);
            }
            value = value ? append(before, binary(type, B::BitOr, first, *value), at) : first;
        }
        if (!value) value = append(before, integer(type, 0), at);
        auto& store = function_.values[d.value];
        store.operands[1] = *value;
        store.bit_field_region.reset();
        removed_.insert(b.value);
        return true;
    }

    static bool joins(B operation) {
        return operation == B::BitOr || operation == B::BitXor || operation == B::Add;
    }

    static bool loads(const ManagedValue& value) {
        return value.kind == K::PointerLoad || value.kind == K::IndexedLoad || value.kind == K::Load ||
               value.kind == K::GlobalLoad;
    }

    // Whether a tree can go on at an operand of a join.
    bool branches(ValueId id) const {
        const auto& value = function_.values[id.value];
        return value.kind == K::Cast || value.kind == K::PointerLoad ||
               (value.kind == K::Binary && (joins(value.binary) || value.binary == B::ShiftLeft));
    }

    static bool plain(const ManagedValue& value) {
        return !value.is_volatile_access && !value.bit_field_region && !value.partial_update_read &&
               !value.lane_access && !value.copy_out_read && !value.rare->patch_sink;
    }

    static bool same_storage(MemoryAddress left, MemoryAddress right) {
        left.offset = right.offset = 0;
        return left == right;
    }

    const AccessAnalysis& analysis() {
        if (!analysis_) analysis_.emplace(function_, module_, subtarget_.target());
        return *analysis_;
    }

    const UseLists& uses() {
        if (!uses_) uses_.emplace(function_);
        return *uses_;
    }

    std::optional<std::uint64_t> constant(ValueId id) const {
        const auto& value = function_.values[id.value];
        if (value.kind != K::ConstantInteger || value.integer_high || value.rare->patch_sink) return std::nullopt;
        return value.integer;
    }

    hir::TypeId unsigned_type(unsigned bits) const {
        if (bits == 8) return *module_.builtin(BuiltinType::U8);
        return *module_.builtin(bits == 16 ? BuiltinType::U16 : bits == 32 ? BuiltinType::U32 : BuiltinType::U64);
    }

    // The access of a pointer load or store of an integer in ordinary memory.
    std::optional<Piece> piece(ValueId id, unsigned bits) {
        const auto& value = function_.values[id.value];
        const auto address = value.operands.front();
        if (!plain(value) || module_.type(function_.values[address.value].type).address_space != 0) return std::nullopt;
        const auto access = analysis().access(value);
        if (!access || access->size != bits / 8) return std::nullopt;
        Piece result;
        result.access = id;
        result.memory = *access;
        result.bits = bits;
        result.alignment = value.memory_alignment ? value.memory_alignment : bits / 8;
        return result;
    }

    // Reads the tree below ID, whose value lies at bit SHIFT of the root's and
    // loses the bits from LIMIT up. Only the root may have other readers.
    bool collect(BlockId block, ValueId root, ValueId id, unsigned shift, unsigned limit) {
        const auto& value = function_.values[id.value];
        const auto bits = integer_bits(module_, value.type);
        if (!bits || tree_.size() == 40 ||
            (id != root && (uses().uses(id).size() != 1 || uses().definition_block(id) != block))) return false;
        tree_.push_back(id);
        limit = std::min(limit, shift + bits);
        if (value.kind == K::Binary && joins(value.binary))
            return collect(block, root, value.operands[0], shift, limit) &&
                   collect(block, root, value.operands[1], shift, limit);
        if (value.kind == K::Binary && value.binary == B::ShiftLeft) {
            const auto count = constant(value.operands[1]);
            return count && *count < bits && *count % 8 == 0 &&
                   collect(block, root, value.operands[0], shift + static_cast<unsigned>(*count), limit);
        }
        if (value.kind == K::Cast) {
            const auto from = integer_bits(module_, function_.values[value.operands.front().value].type);
            // The copies of a sign must all fall off the top.
            if (value.cast == C::SignExtend ? shift + from < limit
                : value.cast != C::ZeroExtend && value.cast != C::Truncate && value.cast != C::Reinterpret) return false;
            return collect(block, root, value.operands.front(), shift, limit);
        }
        if (value.kind != K::PointerLoad || shift + bits > limit || pieces_.size() == 8) return false;
        auto read = piece(id, bits);
        if (!read) return false;
        read->shift = shift;
        pieces_.push_back(*read);
        return true;
    }

    std::optional<Arrangement> arrange(std::span<const Piece> pieces) const {
        unsigned bits = 0;
        bool up = true, down = true, bytes = true;
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            if (i) {
                up &= pieces[i].shift == pieces[i - 1].shift + pieces[i - 1].bits;
                down &= pieces[i - 1].shift == pieces[i].shift + pieces[i].bits;
            }
            bytes &= pieces[i].bits == 8;
            bits += pieces[i].bits;
        }
        const bool swap = up != little_;
        if (up == down || (swap && (!bytes || !swap_cost(bits)))) return std::nullopt;
        return Arrangement{up ? pieces.front().shift : pieces.back().shift, bits, swap};
    }

    // The pieces from START that lie one after the other and fill BITS bits.
    std::size_t adjacent(std::span<const Piece> pieces, std::size_t start, unsigned bits) const {
        unsigned filled = 0;
        for (auto i = start; i < pieces.size(); ++i) {
            if (i > start && pieces[i].memory.address.offset !=
                                 pieces[i - 1].memory.address.offset + pieces[i - 1].bits / 8) return 0;
            filled += pieces[i].bits;
            if (filled == bits) return i > start ? i - start + 1 : 0;
            if (filled > bits) return 0;
        }
        return 0;
    }

    std::optional<unsigned> swap_cost(unsigned bits) const {
        return subtarget_.bit_operation_cost(CostedBitOperation::ByteSwap, bits);
    }

    // Zero where the target has no such access.
    unsigned access_cost(const Piece& low, unsigned bits, bool store) const {
        if (bits > subtarget_.integer_register_bits()) return 0;
        return subtarget_.memory_access_instructions(options_, {bits / 8, low.alignment, store, false});
    }

    static void order(std::vector<Piece>& pieces) {
        std::ranges::sort(pieces, {}, [](const Piece& value) { return value.memory.address.offset; });
    }

    ValueId append(std::vector<ValueId>& to, ManagedValue value, const ManagedValue& at) {
        value.id = ValueId{static_cast<std::uint32_t>(function_.values.size())};
        value.location = at.location;
        value.inline_site = at.inline_site;
        function_.values.push_back(std::move(value));
        to.push_back(function_.values.back().id);
        return to.back();
    }

    ManagedValue binary(hir::TypeId type, B operation, ValueId left, ValueId right) const {
        ManagedValue value;
        value.kind = K::Binary;
        value.type = type;
        value.binary = operation;
        value.operands = {left, right};
        return value;
    }

    ManagedValue swapped(hir::TypeId type, ValueId operand) const {
        ManagedValue value;
        value.kind = K::Intrinsic;
        value.intrinsic = IntrinsicOperation::Bswap;
        value.type = type;
        value.operands = {operand};
        return value;
    }

    ManagedValue integer(hir::TypeId type, std::uint64_t number) const {
        ManagedValue value;
        value.type = type;
        value.integer = number;
        return value;
    }

    // Makes the access of the lowest piece an access of BITS bits.
    void widen(ManagedValue& access, ValueId address, unsigned alignment) {
        access.operands.front() = address;
        access.memory_alignment = alignment;
        access.type_classes = 0;
        access.access_record.reset();
        access.access_offset.reset();
    }

    ManagedValue wide_address(ValueId address, hir::TypeId type) {
        return make_cast(function_, module_, module_.pointer_to(type), C::Reinterpret, address);
    }

    // A shift and a join per additional byte serve no purpose when the
    // assembled integer only feeds a store. If the wide load was too
    // expensive, let the byte displacements encode the order. Keep all
    // reads where they were, even when the input and output overlap.
    bool store_bytes(BlockId block, ValueId root) {
        if (options_.optimize_for != OptimizationGoal::Speed ||
            (pieces_.size() != 2 && pieces_.size() != 4)) return false;
        const auto bits = static_cast<unsigned>(pieces_.size() * 8);
        const auto reader = [&](ValueId v) -> std::optional<ValueId> {
            const auto edges = uses().uses(v);
            if (edges.size() != 1 || edges[0].block != block ||
                edges[0].kind != UseKind::Operand) return std::nullopt;
            return edges[0].user;
        };
        auto sink = reader(root);
        if (!sink) return false;
        const auto& conversion = function_.values[sink->value];
        if (conversion.kind == K::Cast && conversion.cast == C::Truncate) sink = reader(*sink);
        if (!sink) return false;
        const auto store = function_.values[sink->value];
        if (store.kind != K::PointerStore ||
            integer_bits(module_, function_.values[store.operands[1].value].type) != bits) return false;
        const auto dest = piece(*sink, bits);
        if (!dest) return false;
        const auto byte = unsigned_type(8);
        std::array<ValueId, 4> bytes;
        unsigned filled = 0;
        for (const auto& part : pieces_) {
            if (part.bits != 8 || part.shift >= bits) return false;
            const auto index = (little_ ? part.shift : bits - 8 - part.shift) / 8;
            bytes[index] = part.access;
            filled |= 1U << index;
        }
        if (filled != (1U << pieces_.size()) - 1) return false;
        // Compare the extra stores with the shifts and joins they
        // replace. A shifted operand saves the shift already. A store
        // that occupies two issue cycles can erase the entire saving.
        const auto& costs = subtarget_.target().cost_model;
        const auto issue = costs.byte_store ? subtarget_.instruction_cost(*costs.byte_store).issue : 1U;
        const auto join = costs.shifted_operand && costs.shifted_operand(subtarget_) ? 1U : 2U;
        const auto unit = access_cost(*dest, 8, true);
        if (!unit || unit * pieces_.size() * issue >=
            access_cost(*dest, bits, true) * issue + join * (pieces_.size() - 1)) return false;

        auto& before = before_[sink->value];
        const auto base = append(before, wide_address(store.operands.front(), byte), store);
        for (unsigned i = 0; i < pieces_.size(); ++i) {
            auto address = base;
            if (i) {
                const auto offset = append(before, integer(*module_.builtin(BuiltinType::Iptr), i), store);
                ManagedValue at;
                at.kind = K::IndexedAddress;
                at.type = function_.values[base.value].type;
                at.operands = {base, offset};
                address = append(before, std::move(at), store);
            }
            auto write = store;
            widen(write, address, 1);
            write.operands[1] = function_.values[bytes[i].value].type == byte ? bytes[i] :
                append(before, make_cast(function_, module_, byte, C::Reinterpret, bytes[i]), store);
            if (i + 1 == pieces_.size()) function_.values[sink->value] = std::move(write);
            else {
                write.effect_input.reset();
                write.effect_output.reset();
                append(before, std::move(write), store);
            }
        }
        return true;
    }

    // Require one contiguous input for either transformation. Holding
    // independent reads until the store can extend several live ranges.
    unsigned load_width() {
        if (pieces_.size() < 2) return 0;
        unsigned bits = 0;
        for (const auto& part : pieces_) {
            if (!same_storage(part.memory.address, pieces_.front().memory.address)) return 0;
            bits += part.bits;
        }
        order(pieces_);
        if (!std::has_single_bit(bits) || bits > 64 || adjacent(pieces_, 0, bits) != pieces_.size()) return 0;
        return bits;
    }

    std::optional<ValueId> widen_loads(ManagedBlock& block, std::size_t at, unsigned bits) {
        unsigned old = static_cast<unsigned>(pieces_.size() - 1);
        for (const auto& part : pieces_) old += access_cost(part, part.bits, false);
        const auto form = arrange(pieces_);
        const auto low = pieces_.front();
        const auto cost = access_cost(low, bits, false);
        if (!form || !cost || cost + (form->swap ? *swap_cost(bits) : 0) + (form->shift != 0) >= old) return std::nullopt;

        // Every piece is read where the lowest one is, so nothing between
        // the first and the last may write them.
        std::size_t found = 0, position = 0;
        for (auto i = at; i-- > 0 && found < pieces_.size();) {
            const auto id = block.values[i];
            const auto& value = function_.values[id.value];
            if (std::ranges::any_of(pieces_, [&](const Piece& piece) { return piece.access == id; })) {
                if (id == low.access) position = i;
                ++found;
                continue;
            }
            if (!effectful(value) || !found) continue;
            const auto access = plain(value) ? analysis().access(value) : std::nullopt;
            if (!access || (!loads(value) && std::ranges::any_of(pieces_, [&](const Piece& piece) {
                    return analysis().may_alias(piece.memory, *access);
                }))) return std::nullopt;
        }

        const auto root = function_.values[block.values[at].value];
        const auto type = unsigned_type(bits);
        std::vector<ValueId> address, result;
        const auto pointer = append(address, wide_address(function_.values[low.access.value].operands.front(), type), root);
        widen(function_.values[low.access.value], pointer, low.alignment);
        function_.values[low.access.value].type = type;
        auto value = low.access;
        if (form->swap) value = append(result, swapped(type, value), root);
        const auto width = integer_bits(module_, root.type);
        if (form->shift) {
            const auto full = unsigned_type(width);
            value = append(result, make_cast(function_, module_, full, C::ZeroExtend, value), root);
            const auto count = append(result, integer(full, form->shift), root);
            value = append(result, binary(full, B::ShiftLeft, value, count), root);
        }
        auto last = make_cast(function_, module_, root.type,
                              !form->shift && bits < width ? C::ZeroExtend : C::Reinterpret, value);
        last.id = root.id;
        last.location = root.location;
        last.inline_site = root.inline_site;
        function_.values[root.id.value] = std::move(last);
        block.values.insert(block.values.begin() + static_cast<std::ptrdiff_t>(at), result.begin(), result.end());
        block.values.insert(block.values.begin() + static_cast<std::ptrdiff_t>(position), address.begin(), address.end());
        return low.access;
    }

    // What a store writes: a constant, or bits of an integer that shifts,
    // masks and conversions leave where they were.
    std::optional<std::pair<std::optional<ValueId>, Piece>> stored_piece(ValueId id, std::size_t position) {
        const auto& store = function_.values[id.value];
        if (store.kind != K::PointerStore || !plain(store)) return std::nullopt;
        auto source = store.operands[1];
        const auto type = function_.values[source.value].type;
        const auto number = constant(source);
        const auto& stored = module_.type(type);
        const auto bits = number && stored.kind == hir::Type::Kind::Pointer
            ? hir::pointer_bits(module_, stored.address_space)
            : number && stored.kind == hir::Type::Kind::Builtin && stored.builtin == BuiltinType::Bool ? 8U
            : integer_bits(module_, type);
        if (!bits || (!number && bits > 32)) return std::nullopt;
        unsigned shift = 0;
        while (!number) {
            const auto& value = function_.values[source.value];
            if (value.rare->patch_sink) return std::nullopt;
            if (value.kind == K::Cast) {
                const auto from = integer_bits(module_, function_.values[value.operands.front().value].type);
                if (!from || !(value.cast == C::Truncate || value.cast == C::Reinterpret ||
                               ((value.cast == C::ZeroExtend || value.cast == C::SignExtend) && shift + bits <= from))) break;
            } else if (value.kind == K::Binary && value.operands.size() == 2) {
                const auto operand = constant(value.operands[1]);
                if (!operand) break;
                if (value.binary == B::ShiftRightLogical || value.binary == B::ShiftRightArithmetic) {
                    if (*operand % 8 || *operand >= 64 || shift + bits + *operand > integer_bits(module_, value.type)) break;
                    shift += static_cast<unsigned>(*operand);
                } else if (value.binary != B::BitAnd || (*operand >> shift & ones(bits)) != ones(bits)) {
                    break;
                }
            } else {
                break;
            }
            source = value.operands.front();
        }
        auto result = piece(id, bits);
        if (!result) return std::nullopt;
        result->position = position;
        result->shift = shift;
        if (number) result->constant = *number & ones(bits);
        return std::pair{number ? std::nullopt : std::optional{source}, *result};
    }

    // The instructions that form a constant for a store, if it needs any.
    unsigned constant_cost(std::uint64_t number, unsigned bits) const {
        const auto direct = subtarget_.target().cost_model.immediate_store;
        if (direct && direct(bits, number)) return 0;
        return subtarget_.integer_constant_materialization_cost({bits, number, 0, false});
    }

    void close(Run& run) {
        if (run.pieces.size() < 2) return;
        order(run.pieces);
        const std::span<const Piece> all = run.pieces;
        for (std::size_t start = 0; start < all.size();) {
            std::size_t merged = 0;
            for (const auto bits : {64U, 32U, 16U}) {
                const auto count = adjacent(all, start, bits);
                if (count && store_together(run.source, all.subspan(start, count), bits)) {
                    merged = count;
                    break;
                }
            }
            start += std::max<std::size_t>(merged, 1);
        }
    }

    bool store_together(std::optional<ValueId> source, std::span<const Piece> pieces, unsigned bits) {
        const auto cost = access_cost(pieces.front(), bits, true);
        if (!cost) return false;
        unsigned old = 0, fresh = cost;
        std::uint64_t number = 0;
        std::optional<Arrangement> form;
        if (source) {
            form = arrange(pieces);
            if (!form || form->shift + bits > integer_bits(module_, function_.values[source->value].type)) return false;
            fresh += (form->swap ? *swap_cost(bits) : 0) + (form->shift != 0);
        } else {
            std::set<std::uint64_t> formed;
            for (const auto& piece : pieces) {
                const auto at = static_cast<unsigned>(piece.memory.address.offset - pieces.front().memory.address.offset) * 8U;
                number |= piece.constant << (little_ ? at : bits - at - piece.bits);
                if (formed.insert(piece.constant).second) old += constant_cost(piece.constant, piece.bits);
            }
            fresh += constant_cost(number, bits);
        }
        for (const auto& piece : pieces) {
            old += access_cost(piece, piece.bits, true);
            if (piece.shift && uses().uses(function_.values[piece.access.value].operands[1]).size() == 1) ++old;
        }
        // A shared shift gets no credit above. At equal instruction
        // cost prefer a single store, even if it needs a shift.
        if (fresh > old || (fresh == old && !(form && form->shift && !form->swap && cost == 1))) return false;

        const auto last = std::ranges::max(pieces, {}, &Piece::position).access;
        const auto at = function_.values[last.value];
        auto& before = before_[last.value];
        const auto type = unsigned_type(bits);
        ValueId value;
        if (source) {
            value = *source;
            const auto width = integer_bits(module_, function_.values[value.value].type);
            if (form->shift) {
                const auto full = unsigned_type(width);
                value = append(before, make_cast(function_, module_, full, C::Reinterpret, value), at);
                const auto count = append(before, integer(full, form->shift), at);
                value = append(before, binary(full, B::ShiftRightLogical, value, count), at);
            }
            value = append(before, make_cast(function_, module_, type, bits < width ? C::Truncate : C::Reinterpret, value), at);
            if (form->swap) value = append(before, swapped(type, value), at);
        } else {
            value = append(before, integer(type, number), at);
        }
        const auto address = function_.values[pieces.front().access.value].operands.front();
        const auto pointer = append(before, wide_address(address, type), at);
        auto& store = function_.values[last.value];
        widen(store, pointer, pieces.front().alignment);
        store.operands[1] = value;
        for (const auto& piece : pieces)
            if (piece.access != last) removed_.insert(piece.access.value);
        return true;
    }

    ManagedFunction& function_;
    hir::Module& module_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    const bool little_;
    std::optional<AccessAnalysis> analysis_;
    std::optional<UseLists> uses_;
    std::vector<ValueId> tree_;
    std::vector<Piece> pieces_;
    std::vector<Run> runs_;
    std::unordered_map<std::uint32_t, std::vector<ValueId>> before_;
    std::unordered_set<std::uint32_t> removed_;
};

} // namespace

std::vector<ValueId> native_load_pieces(ManagedFunction& function, hir::Module& module,
    const Subtarget& subtarget, const CompilerOptions& options, BlockId block, ValueId root) {
    return AccessMerger{function, module, subtarget, options}.native_pieces(block, root);
}

bool merge_loads(ManagedFunction& function, hir::Module& module, const Subtarget& subtarget,
                 const CompilerOptions& options) {
    return AccessMerger{function, module, subtarget, options}.merge_loads();
}

bool merge_stores(ManagedFunction& function, hir::Module& module, const Subtarget& subtarget,
                  const CompilerOptions& options) {
    return AccessMerger{function, module, subtarget, options}.merge_stores();
}

} // namespace cross::mir
