// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/abi_value.hpp"
#include "middle/mir_call_fields.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "middle/mir_share.hpp"
#include "middle/mir_profile.hpp"

#include "common/sample_profile.hpp"

#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <map>
#include <optional>
#include <queue>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cross::mir {

namespace {

// The alignment that `offset` bytes past an address aligned to `alignment`
// keep.
unsigned aligned_at(unsigned alignment, std::uint64_t offset) {
    while (alignment > 1 && offset % alignment != 0) alignment /= 2;
    return std::max(alignment, 1U);
}

} // namespace

std::vector<MemoryUnit> plan_memory_units(std::uint64_t size,
                                          std::optional<unsigned> load_alignment,
                                          unsigned store_alignment,
                                          const Subtarget& subtarget,
                                          const CompilerOptions& options, MemoryUnitUse use) {
    struct Width {
        unsigned bytes;
        bool vector;
    };
    std::vector<Width> widths;
    const auto register_bytes = std::max(1U, subtarget.integer_register_bits() / 8U);
    const auto vector = use == MemoryUnitUse::ScalarTransfer ? TransferVector{}
                                                             : transfer_vector(subtarget, options, !load_alignment);
    for (auto bytes = vector.bytes; bytes >= 2 * vector.lane_bytes && bytes > register_bytes; bytes /= 2)
        widths.push_back({bytes, true});
    for (auto bytes = register_bytes; bytes >= 1; bytes /= 2) widths.push_back({bytes, false});

    std::vector<MemoryUnit> units;
    for (std::uint64_t offset = 0; offset < size;) {
        const auto store = aligned_at(store_alignment, offset);
        const auto load = load_alignment ? aligned_at(*load_alignment, offset) : 0U;
        std::optional<Width> best;
        unsigned best_cost{};
        bool best_aligned{};
        for (const auto width : widths) {
            if (width.bytes > size - offset) continue;
            const auto stored = subtarget.memory_access_instructions(
                options, {width.bytes, store, true, width.vector, width.vector && use == MemoryUnitUse::Initializer});
            const auto loaded = load_alignment
                ? subtarget.memory_access_instructions(options, {width.bytes, load, false, width.vector})
                : 0U;
            if (stored == 0 || (load_alignment && loaded == 0)) continue;
            const auto cost = stored + loaded;
            const bool natural = store >= width.bytes && (!load_alignment || load >= width.bytes);
            // Fewer instructions per byte first, then natural alignment,
            // then the wider unit (widths come widest first).
            if (best) {
                const auto mine = static_cast<std::uint64_t>(cost) * best->bytes;
                const auto theirs = static_cast<std::uint64_t>(best_cost) * width.bytes;
                if (mine > theirs || (mine == theirs && (best_aligned || !natural))) continue;
            }
            best = width;
            best_cost = cost;
            best_aligned = natural;
        }
        // One byte at a time always has a sequence.
        const auto chosen = best.value_or(Width{1, false});
        units.push_back({offset, chosen.bytes, chosen.vector, false, vector.lane_bytes});
        offset += chosen.bytes;
    }
    return units;
}

unsigned straight_unit_limit(const CompilerOptions& options) {
    // A loop costs about six instructions besides its accesses.
    return options.optimize_for == OptimizationGoal::Size ||
                   options.optimize_for == OptimizationGoal::MinimumSize
               ? 6U : 16U;
}

bool zero_splat(const ManagedFunction& function, ValueId id) {
    while (function.values[id.value].kind == ValueKind::Cast &&
           function.values[id.value].cast == CastOperation::Reinterpret)
        id = function.values[id.value].operands.front();
    const auto& value = function.values[id.value];
    if (value.kind != ValueKind::Splat) return false;
    const auto& lane = function.values[value.operands.front().value];
    return lane.kind == ValueKind::ConstantInteger && lane.integer == 0 && lane.integer_high == 0;
}

hir::TypeId memory_unit_type(hir::Module& module, const MemoryUnit& unit) {
    if (unit.floating) {
        const auto type = unit.bytes == 4 ? BuiltinType::F32 : BuiltinType::F64;
        return module.add_qualifiers(*module.builtin(type), false, false, true);
    }
    const auto integer = [&](unsigned bytes) {
        return *module.builtin(bytes == 1 ? BuiltinType::U8 : bytes == 2 ? BuiltinType::U16
            : bytes == 4 ? BuiltinType::U32 : BuiltinType::U64);
    };
    const auto type = unit.field ? *unit.field
        : unit.vector ? module.vector_of(integer(unit.lane_bytes), unit.bytes / unit.lane_bytes)
                      : integer(unit.bytes);
    return module.add_qualifiers(type, false, false, true);
}

namespace {

// The operand that a store writes.
std::size_t stored_operand(const ManagedValue& store) {
    return store.kind == ValueKind::PointerStore ? 1U : 0U;
}

} // namespace

// Chains the effects of every block again in the order of its operations.
// A load, store or call that a pass added takes its effect here.
void chain_effects(ManagedFunction& function) {
    for (auto& block : function.blocks) {
        auto effect = block.effect;
        for (const auto id : block.values) {
            auto& value = function.values[id.value];
            if ((load_kind(value.kind) || store_kind(value.kind) || value.kind == ValueKind::Call) &&
                !value.effect_output) {
                ManagedEffect added;
                added.id = EffectId{static_cast<std::uint32_t>(function.effects.size())};
                added.kind = EffectKind::Operation;
                added.location = value.location;
                added.operation = id;
                value.effect_output = added.id;
                function.effects.push_back(std::move(added));
            }
            if (!value.effect_output) continue;
            value.effect_input = effect;
            function.effects[value.effect_output->value].input = effect;
            effect = *value.effect_output;
        }
        block.terminator.effect = effect;
    }
    for (auto& effect : function.effects)
        for (auto& incoming : effect.incoming)
            incoming.effect = function.blocks[incoming.predecessor.value].terminator.effect;
}

namespace {

// A complete, non-atomic record of nonzero size: one that units copy.
bool copied_record(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.kind == hir::Type::Kind::Record && type.record &&
           !type.is_atomic && module.record(*type.record).complete &&
           module.record(*type.record).size != 0;
}

bool local_scalar_record(const hir::Module& module, const ManagedSlot& slot,
                         const AccessAnalysis& analysis) {
    return copied_record(module, slot.type) && !slot.source_parameter && !slot.result &&
        !slot.is_volatile && !slot.physical_location && !slot.live_on_return && !analysis.addressed(slot.id);
}

// Marks the bytes that the members of a type occupy. The others are padding,
// whose values are unspecified, so that no copy needs to move them.
void mark_members(const hir::Module& module, const TargetInfo& target, hir::TypeId id, std::uint64_t offset,
                  std::vector<bool>& bytes) {
    const auto& type = module.type(id);
    const auto fill = [&](std::uint64_t from, std::uint64_t count) {
        for (auto at = from; at < from + count && at < bytes.size(); ++at) bytes[at] = true;
    };
    if (type.kind == hir::Type::Kind::Record && type.record) {
        for (const auto& member : module.record(*type.record).members) {
            if (member.bit_width) fill(offset + member.offset, *member.bit_width ? member.unit_bytes : 0);
            else mark_members(module, target, member.type, offset + member.offset, bytes);
        }
    } else if (const auto size = hir::layout_size(module, id, target).value_or(0);
               type.kind == hir::Type::Kind::Array && type.element && size) {
        const auto stride = hir::layout_size(module, *type.element, target).value_or(0);
        for (std::uint64_t at = 0; stride && at < size && offset + at < bytes.size(); at += stride)
            mark_members(module, target, *type.element, offset + at, bytes);
        if (!stride) fill(offset, size);
    } else {
        fill(offset, size);
    }
}

bool floating_copy_type(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    return type.kind == hir::Type::Kind::Builtin && !type.is_atomic &&
        (type.builtin == BuiltinType::F32 || type.builtin == BuiltinType::F64);
}

bool scalar_record_access(const ManagedFunction& function, const ManagedValue& value,
                          const hir::Module& module, hir::TypeId type,
                          const std::optional<MemoryAccess>& memory, std::uint64_t size) {
    const auto& description = module.type(type);
    // Integer cells also carry pointers and ordinary floating representations.
    const bool scalar = description.kind == hir::Type::Kind::Pointer ||
                        description.kind == hir::Type::Kind::Builtin;
    if (!memory || memory->address.index || memory->address.offset < 0 || description.is_atomic)
        return false;
    const bool splat = store_kind(value.kind) && zero_splat(function, value.operands[stored_operand(value)]);
    return ((scalar && memory->size <= 8) || splat) && std::has_single_bit(memory->size) &&
        static_cast<std::uint64_t>(memory->address.offset) + memory->size <= size;
}

// Whether an access reads or writes a whole vector in a record of `size`
// bytes, which then lives in a cell of its own.
bool vector_field_access(const hir::Module& module, hir::TypeId type,
                         const std::optional<MemoryAccess>& memory, std::uint64_t size) {
    return vector_type(module, type) && !module.type(type).is_atomic && memory && !memory->address.index &&
        memory->address.offset >= 0 && memory->size &&
        static_cast<std::uint64_t>(memory->address.offset) + memory->size <= size;
}

// The vector itself, without the qualifiers or the alignment of one access.
hir::TypeId plain_vector(hir::Module& module, hir::TypeId type) {
    const auto element = *module.type(type).element;
    const auto lanes = module.type(type).lanes;
    return module.vector_of(module.unqualified(element), lanes);
}

// The vectors that an object of the type declares, each as the unit that moves
// it. Long arrays of them end the list early.
void vector_members(hir::Module& module, const TargetInfo& target, hir::TypeId id, std::uint64_t offset,
                    std::vector<MemoryUnit>& members) {
    const auto type = module.type(id);
    if (type.kind == hir::Type::Kind::Record && type.record) {
        const auto fields = module.record(*type.record).members;
        for (const auto& member : fields)
            if (!member.bit_width) vector_members(module, target, member.type, offset + member.offset, members);
    } else if (type.kind == hir::Type::Kind::Array && type.element) {
        const auto stride = hir::layout_size(module, *type.element, target).value_or(0);
        for (std::uint64_t i = 0; stride && i < type.lanes && members.size() <= 64; ++i) {
            const auto before = members.size();
            vector_members(module, target, *type.element, offset + i * stride, members);
            if (members.size() == before) break;
        }
    } else if (vector_type(module, id) && !type.is_atomic) {
        const auto bytes = hir::natural_size(module, id, target).value_or(0);
        members.push_back({offset, static_cast<unsigned>(bytes), true, false, 8, plain_vector(module, id)});
    }
}

// The declared vectors of each slot's record, listed when first asked for.
class DeclaredVectors {
public:
    DeclaredVectors(const ManagedFunction& function, hir::Module& module, const TargetInfo& target)
        : function_(function), module_(module), target_(target), members_(function.slots.size()) {}

    const std::vector<MemoryUnit>& of(SlotId slot) {
        auto& members = members_[slot.value];
        if (!members) vector_members(module_, target_, function_.slots[slot.value].type, 0, members.emplace());
        return *members;
    }

    // Scalars that a copy moves together are no vector's lanes.
    bool contains(SlotId slot, std::uint64_t offset, std::uint64_t bytes) {
        return std::ranges::any_of(of(slot), [&](const MemoryUnit& member) {
            return member.offset == offset && member.bytes == bytes;
        });
    }

private:
    const ManagedFunction& function_;
    hir::Module& module_;
    const TargetInfo& target_;
    std::vector<std::optional<std::vector<MemoryUnit>>> members_;
};

// Whether an object of the type has a vector that the target takes apart.
bool divides_vectors(const hir::Module& module, const Subtarget& subtarget, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind == hir::Type::Kind::Record && type.record)
        return std::ranges::any_of(module.record(*type.record).members, [&](const auto& member) {
            return divides_vectors(module, subtarget, member.type);
        });
    if (type.kind == hir::Type::Kind::Array && type.element) return divides_vectors(module, subtarget, *type.element);
    return vector_type(module, id) && vector_home(module, subtarget, id) == VectorHome::Divided;
}

unsigned natural_alignment_of(const hir::Module& module, hir::TypeId type,
                              const TargetInfo& target) {
    return static_cast<unsigned>(std::max<std::uint64_t>(
        1, hir::natural_alignment(module, type, target).value_or(1)));
}

// The alignment proven for the record a load or store accesses.
unsigned access_alignment(const ManagedFunction& function, const hir::Module& module,
                          const TargetInfo& target, const ManagedValue& access,
                          hir::TypeId type) {
    if (access.slot) {
        const auto& slot = function.slots[access.slot->value];
        return std::max({natural_alignment_of(module, slot.type, target), slot.minimum_alignment,
            static_cast<unsigned>(hir::layout_alignment(module, slot.type, target).value_or(1))});
    }
    if (access.object) {
        const auto& object = module.object(*access.object);
        return std::max(natural_alignment_of(module, object.type, target),
                        object.minimum_alignment);
    }
    if (access.memory_alignment != 0) return access.memory_alignment;
    return natural_alignment_of(module, type, target);
}

// Replaces a record load whose value only stores consume, through qualifier
// conversions, with loads and stores of register-wide units, so that no
// temporary holds the record. A copy whose one store immediately follows its
// load, from a source that overlaps the destination exactly or not at all,
// loads each unit just before its store, in address order. Another copy
// loads its units where the record was loaded, which keeps the source's
// value for every store, when the target's registers hold them. A larger
// one whose one store follows its load moves its units in the direction
// that loads each source byte before a store may overwrite it, and any
// other keeps the record.
class AggregateCopyExpansion {
public:
    AggregateCopyExpansion(ManagedFunction& function, hir::Module& module,
                           const Subtarget& subtarget, const CompilerOptions& options,
                           MemoryExpansion mode = MemoryExpansion::Codegen)
        : function_(function), module_(module), subtarget_(subtarget),
          options_(options), target_(subtarget.target()),
          uptr_(*module.builtin(BuiltinType::Uptr)),
          byte_(module.add_qualifiers(*module.builtin(BuiltinType::U8), false, false, true)),
          for_assignment_(mode == MemoryExpansion::Assignment) {
        select_memory_intrinsics_ = module_.address_bits == 64 &&
            target_.cost_model.select_memory_intrinsics &&
            target_.cost_model.select_memory_intrinsics(options_) &&
            std::ranges::none_of(function_.slots, [](const auto& slot) {
                return slot.physical_location.has_value();
            });
        if (select_memory_intrinsics_ &&
            std::ranges::any_of(function_.values, [](const auto& value) {
                return value.kind == ValueKind::SlotAddress;
            })) {
            local_pointers_.emplace(function_, module_, target_);
        }
    }

    bool run(const ManagedModule& managed) {
        const bool joined = join_records();
        const bool dropped = drop_qualifier_conversions();
        // Units beat a record's home only where registers hold them.
        const bool copied = options_.register_allocation && copy_changed_parameters();
        return (options_.register_allocation && expand_copies(&managed)) || joined || dropped || copied;
    }

    // Whole-record joins can survive until the ABI is known, notably at
    // a return. Give the join a private cell so register-result splitting
    // and scalar promotion can build one phi per word.
    bool join_register_results(std::span<const RecordRegisterPiece> returns, const RecordCallPieces& classify) {
        const auto word = subtarget_.integer_register_bits() / 8U;
        const auto pair = [&](std::span<const RecordRegisterPiece> pieces) {
            return pieces.size() == 2 && pieces[0].offset == 0 && pieces[1].offset == word &&
                pieces[0].bytes == word && pieces[1].bytes == word;
        };
        const DominatorTree dominators(function_);
        std::vector<Join> joins;
        for (const auto& block : function_.blocks) for (const auto id : block.values) {
            const auto& phi = function_.values[id.value];
            if (phi.kind != ValueKind::Phi || !record(phi.type) || !word_pair(phi.type)) continue;
            if (!dominators.reachable(block.id)) continue;
            const auto& end = block.terminator;
            const bool returned = end.kind == TerminatorKind::Return && end.value == id;
            if (returned && (end.in_memory || !pair(returns))) continue;
            bool registers = returned;
            if (!std::ranges::all_of(phi.incoming, [&](const auto& path) {
                if (!dominators.reachable(path.predecessor)) return false;
                const auto& value = function_.values[path.value.value];
                if (load_kind(value.kind)) return !value.is_volatile_access;
                if (value.kind != ValueKind::Call || value.must_tail || value.slot ||
                    value.register_record_result()) return false;
                const auto signature = hir::call_signature(module_, value.callee, value.call_signature);
                if (!signature || hir::manual_interface(*signature) ||
                    (value.callee && module_.function(*value.callee).naked)) return false;
                registers = true;
                return pair(classify(value));
            }) || !registers) continue;
            std::vector<bool> members(2 * word);
            mark_members(module_, target_, phi.type, 0, members);
            if (std::ranges::find(members, false) != members.end()) continue;
            joins.push_back({block.id, id});
        }
        if (joins.empty()) return false;
        ValueReplacements replacements;
        std::unordered_set<std::uint32_t> removed;
        for (const auto& join : joins) {
            replacements.add(join.phi, join_slot(join));
            removed.insert(join.phi.value);
        }
        replacements.apply(function_);
        chain_effects(function_);
        remove_effectful_values(function_, removed);
        (void)expand_copies();
        return true;
    }

    bool prepare_arguments(const RecordCallLayout& classify) {
        const auto limits = budget();
        for (const auto& call : function_.values) {
            // A mandatory tail transfer writes into the incoming area. Its
            // sources must all be captured before any of those writes.
            if (call.kind != ValueKind::Call || call.must_tail ||
                std::ranges::none_of(call.call_arguments, &CallArgument::in_memory)) continue;
            const auto layout = classify(call);
            if (!layout || layout->call.arguments.size() != call.call_arguments.size()) continue;
            for (std::size_t i = 0; i < call.call_arguments.size(); ++i) {
                const auto& arg = call.call_arguments[i];
                if (!arg.in_memory || arg.prepared || !copied_record(module_, arg.type)) continue;
                const auto& assignment = layout->call.arguments[i];
                if (assignment.pieces.empty() || !assignment.shadows.empty()) continue;
                const auto size = module_.record(*module_.type(arg.type).record).size;
                const auto alignment = natural_alignment_of(module_, arg.type, target_);
                const auto source = arg.memory_alignment ? arg.memory_alignment : alignment;
                ArgumentCopy plan;
                plan.index = i;
                plan.destination_alignment = alignment;
                auto bytes = size;
                if (assignment.indirect) {
                    const auto& piece = assignment.pieces.front();
                    if (assignment.pieces.size() != 1 || piece.value_bit_offset ||
                        piece.indirect_value_bits != size * 8 || (piece.callee_copies && source >= alignment))
                        continue;
                } else {
                    // ABI words may describe one contiguous stack suffix.
                    const auto& pieces = assignment.pieces;
                    const auto first = std::ranges::find_if(pieces, [](const ValuePiece& piece) {
                        return piece.location.kind == LocationKind::Stack;
                    });
                    if (first == pieces.end()) continue;
                    plan.stack = first->location.stack_offset;
                    plan.offset = first->value_bit_offset / 8;
                    auto next = plan.offset;
                    for (auto it = first; it != pieces.end(); ++it) {
                        if (it->location.kind != LocationKind::Stack || it->indirect_value_bits ||
                            it->value_bit_offset != next * 8 || it->value_bits % 8 ||
                            it->location.stack_offset != *plan.stack + next - plan.offset) break;
                        next += it->value_bits / 8;
                    }
                    if (next != size) continue;
                    bytes -= plan.offset;
                    plan.destination_alignment = aligned_at(
                        static_cast<unsigned>(layout->call.outgoing_area_alignment), *plan.stack);
                }
                plan.source_alignment = aligned_at(source, plan.offset);
                plan.copy.units = plan_memory_units(bytes, plan.source_alignment,
                    plan.destination_alignment, subtarget_, options_);
                plan.copy.large = large_copy(plan.copy, limits);
                // Small straight-line copies already use stack offsets
                // directly. Keep the grouped vector transfers for pairing.
                const bool grouped = !plan.copy.units.empty() && plan.copy.units.front().vector &&
                    plan.copy.units.size() >= straight_unit_limit(options_);
                if (!grouped && (!plan.copy.large || plan.copy.units.size() <= straight_unit_limit(options_)))
                    continue;
                arguments_[call.id.value].push_back(std::move(plan));
            }
        }
        if (arguments_.empty()) return false;
        rebuild();
        chain_effects(function_);
        return true;
    }

    bool run_memory(std::span<const sample::BlockCount> counts) {
        if (std::ranges::none_of(function_.values, [&](const auto& value) {
                return expand_memory_operation(value);
            })) return false;
        rebuild(counts);
        remove_effectful_values(function_, dropped_);
        return true;
    }

private:
    // Each member already occupies a whole register. Smaller fields
    // would require packing. Keep pairs of nested records together for
    // packed transfers, e.g. two points holding two coordinates each.
    bool word_pair(hir::TypeId type) const {
        const auto& layout = module_.record(*module_.type(type).record);
        const auto word = subtarget_.integer_register_bits() / 8U;
        return layout.size == 2 * word && layout.members.size() == 2 && layout.members[1].offset == word &&
            !(copied_record(module_, layout.members[0].type) && copied_record(module_, layout.members[1].type)) &&
            std::ranges::all_of(layout.members, [&](const auto& member) {
                return !member.bit_width && hir::layout_size(module_, member.type, target_) == word;
            });
    }

    bool expand_copies(const ManagedModule* managed = nullptr) {
        plan(managed);
        if (copies_.empty()) return false;
        rebuild();
        // The replaced operations, no longer in any block, and their effects.
        remove_effectful_values(function_, dropped_);
        return true;
    }

    bool expand_memory_operation(const ManagedValue& value) const {
        if (value.kind != ValueKind::Intrinsic || !memory_intrinsic_operation(value.intrinsic))
            return false;
        if (value.intrinsic == IntrinsicOperation::Memmove) return true;
        // Keep the per-cell effects visible to source assignment checking
        // and leave known lengths to the portable straight-line planner.
        const auto local = [&](ValueId pointer) {
            return local_pointers_ && !local_pointers_->targets(pointer).addresses.empty();
        };
        return !select_memory_intrinsics_ ||
               function_.values[value.operands[2].value].kind == ValueKind::ConstantInteger ||
               local(value.operands[0]) ||
               (value.intrinsic == IntrinsicOperation::Memcpy && local(value.operands[1]));
    }

    bool select_memory_intrinsics_{};
    std::optional<LocalPointerAnalysis> local_pointers_;

    // Where a copy's units load: all where the record was loaded, each just
    // before its store in address order, or so in the direction that the
    // addresses of the source and destination choose.
    enum class Strategy : std::uint8_t { Gather, Forward, Overlap };

    struct Copy {
        ValueId load;
        std::vector<ValueId> stores;
        std::vector<MemoryUnit> units;
        Strategy strategy{Strategy::Gather};
        // More units than the registers hold: long runs of them loop.
        bool large{};
        bool price_unit_accesses{};
    };

    struct ArgumentCopy {
        std::size_t index{};
        std::optional<std::size_t> stack;
        std::uint64_t offset{};
        unsigned source_alignment{}, destination_alignment{};
        Copy copy;
    };
    std::unordered_map<std::uint32_t, std::vector<ArgumentCopy>> arguments_;

    static bool large_copy(const Copy& copy, const std::array<unsigned, 2>& limits) {
        std::array<unsigned, 2> counts{};
        for (const auto& unit : copy.units) ++counts[unit.vector || unit.floating ? 1U : 0U];
        return counts[0] > limits[0] || counts[1] > limits[1];
    }

    // Whether a value converts only the qualifiers of a record.
    bool converts_qualifiers(const ManagedValue& value) const {
        return value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
               value.operands.size() == 1 && record(value.type) &&
               module_.type(function_.values[value.operands[0].value].type).record ==
                   module_.type(value.type).record;
    }

    // How the function's interface delivers its parameters.
    const std::vector<ArgumentAssignment>& incoming_parameters() {
        if (incoming_parameters_) return *incoming_parameters_;
        const auto& entity = module_.function(function_.source);
        const auto& abi = *find_abi(target_, entity.abi);
        std::vector<AbiValue> arguments, results;
        for (const auto& parameter : entity.parameters)
            arguments.push_back(hir::abi_value_for(module_, parameter.type, target_, abi,
                parameter.mode == ParameterMode::In ? ValueTransport::Direct : ValueTransport::ByReference));
        const auto& result = module_.type(function_.result_type);
        if (result.kind != hir::Type::Kind::Builtin || result.builtin != BuiltinType::Void)
            results.push_back(hir::abi_value_for(module_, function_.result_type, target_, abi));
        auto classified = classify_signature(abi, arguments, results, subtarget_.abi_features());
        incoming_parameters_.emplace(entity.parameters.size());
        if (classified) *incoming_parameters_ = std::move(classified.layout.call.arguments);
        return *incoming_parameters_;
    }

    // Whether registers deliver at least half of a parameter.
    bool in_registers(std::uint32_t parameter) {
        const auto& assignment = incoming_parameters()[parameter];
        unsigned in_registers = 0, in_memory = 0;
        for (const auto& piece : assignment.pieces)
            (piece.location.kind == LocationKind::Register ? in_registers : in_memory) += piece.value_bits;
        return !assignment.indirect && in_registers && in_registers >= in_memory;
    }

    // The register pieces of an incoming record that goes to memory whole.
    // Wider units would put it together in the frame first.
    std::vector<MemoryUnit> parameter_units(const Copy& copy, const std::optional<MemoryAccess>& source,
                                            std::uint64_t size, unsigned load_alignment, unsigned store_alignment,
                                            const AccessAnalysis& analysis) {
        if (!source || source->address.base != MemoryAddress::Base::Slot || source->address.index ||
            source->address.offset != 0) return {};
        const auto& slot = function_.slots[source->address.id];
        const auto& entity = module_.function(function_.source);
        if (!slot.source_parameter || entity.parameters[*slot.source_parameter].mode != ParameterMode::In ||
            entity.naked || hir::manual_interface(entity) || analysis.addressed(slot.id) ||
            module_.record(*module_.type(slot.type).record).size != size ||
            std::ranges::any_of(copy.stores, [&](ValueId store) {
                const auto dest = analysis.access(function_.values[store.value]);
                return dest && dest->address.base == MemoryAddress::Base::Slot;
            })) return {};
        const auto& assignment = incoming_parameters()[*slot.source_parameter];
        const auto floating_cost = target_.cost_model.floating_copy_access;
        std::vector<MemoryUnit> units;
        if (assignment.indirect) return {};
        for (const auto& piece : assignment.pieces) {
            const auto* view = piece.location.kind == LocationKind::Register ? find_register(target_, piece.location.reg) : nullptr;
            if (!view || view->register_class == "x87" || piece.value_bits % 8 || piece.value_bit_offset % 8 ||
                piece.indirect_value_bits) return {};
            for (std::uint64_t at = piece.value_bit_offset / 8, end = at + piece.value_bits / 8; at < end;) {
                const auto bytes = static_cast<unsigned>(std::bit_floor(end - at));
                const auto from = aligned_at(load_alignment, at), to = aligned_at(store_alignment, at);
                const bool floating = view->register_class != "integer" && floating_cost &&
                    floating_cost(subtarget_, bytes, from) && floating_cost(subtarget_, bytes, to);
                if (!floating && (bytes > 8 || !subtarget_.memory_access_instructions(options_, {bytes, from, false, false}) ||
                                  !subtarget_.memory_access_instructions(options_, {bytes, to, true, false}))) return {};
                units.push_back({at, bytes, false, floating});
                at += bytes;
            }
        }
        return units;
    }

    // A parameter that the body changes by fields and then reads whole lives
    // on as a local record. The incoming one keeps its value, so that its
    // pieces need no home. One in memory changes where it is.
    bool copy_changed_parameters() {
        const auto& entity = module_.function(function_.source);
        if (entity.naked || hir::manual_interface(entity)) return false;
        const auto incoming = [&](const ManagedSlot& slot) {
            return slot.source_parameter && record(slot.type) && !slot.is_volatile && !slot.physical_location &&
                !slot.live_on_return && !slot.rounded_alignment &&
                entity.parameters[*slot.source_parameter].mode == ParameterMode::In &&
                module_.record(*module_.type(slot.type).record).size <=
                    budget()[0] * (subtarget_.integer_register_bits() / 8U);
        };
        if (std::ranges::none_of(function_.slots, incoming)) return false;
        const AccessAnalysis analysis(function_, module_, target_);
        struct Parameter {
            std::optional<ValueId> initialization;
            bool fields{}, whole{}, fixed{};
        };
        std::vector<Parameter> parameters(function_.slots.size());
        // All parameters are defined and stored before anything else runs.
        std::size_t begin = 0;
        const auto from_caller = [&](ValueId id) {
            while (converts_qualifiers(function_.values[id.value])) id = function_.values[id.value].operands[0];
            return function_.values[id.value].kind == ValueKind::Parameter;
        };
        for (const auto& block : function_.blocks) {
            for (std::size_t index = 0; index < block.values.size(); ++index) {
                const auto& value = function_.values[block.values[index].value];
                if (value.kind == ValueKind::Parameter) begin = index + 1;
                for (const auto& argument : value.call_arguments)
                    if (argument.cell) parameters[argument.cell->value].fixed = true;
                if (!load_kind(value.kind) && !store_kind(value.kind)) continue;
                const auto access = analysis.access(value);
                if (!access || access->address.base != MemoryAddress::Base::Slot) continue;
                auto& parameter = parameters[access->address.id];
                if (load_kind(value.kind)) {
                    parameter.whole = parameter.whole || record(value.type);
                } else if (value.kind == ValueKind::Store && from_caller(value.operands[0])) {
                    if (parameter.initialization || block.id != function_.entry) parameter.fixed = true;
                    else begin = index + 1;
                    parameter.initialization = value.id;
                } else {
                    parameter.fields = parameter.fields ||
                        !record(function_.values[value.operands[stored_operand(value)].value].type);
                }
            }
        }
        auto& entry = function_.blocks[function_.entry.value].values;
        for (std::uint32_t index = 0, count = static_cast<std::uint32_t>(parameters.size()); index < count; ++index) {
            const auto& parameter = parameters[index];
            const auto old = function_.slots[index];
            if (!incoming(old) || parameter.fixed || !parameter.initialization || !parameter.fields ||
                !parameter.whole || analysis.addressed(old.id)) continue;
            if (!in_registers(*old.source_parameter)) continue;
            const auto body = [&](const ManagedValue& value) {
                return value.slot == old.id && value.id != *parameter.initialization &&
                    value.kind != ValueKind::LifetimeStart && value.kind != ValueKind::LifetimeEnd;
            };
            if (std::any_of(entry.begin(), entry.begin() + static_cast<std::ptrdiff_t>(begin),
                            [&](ValueId id) { return body(function_.values[id.value]); })) continue;
            auto local = old;
            local.id = SlotId{static_cast<std::uint32_t>(function_.slots.size())};
            local.source_parameter.reset();
            for (auto& value : function_.values)
                if (body(value)) value.slot = local.id;
            for (auto& variable : function_.debug_variables)
                if (variable.slot == old.id) variable.slot = local.id;
            location_ = function_.values[parameter.initialization->value].location;
            inline_site_ = {};
            ManagedValue load;
            load.kind = ValueKind::Load;
            load.type = module_.unqualified(old.type);
            load.slot = old.id;
            ManagedValue store;
            store.kind = ValueKind::Store;
            store.type = *module_.builtin(BuiltinType::Void);
            store.slot = local.id;
            store.operands = {add(std::move(load))};
            (void)add(std::move(store));
            function_.slots.push_back(std::move(local));
        }
        if (current_.empty()) return false;
        entry.insert(entry.begin() + static_cast<std::ptrdiff_t>(begin), current_.begin(), current_.end());
        current_.clear();
        chain_effects(function_);
        return true;
    }

    // A store takes a record of its pointee's type with other qualifiers,
    // so a qualifier conversion that only stores read, which a target would
    // copy to another home, goes.
    bool drop_qualifier_conversions() {
        const UseLists uses(function_);
        ValueReplacements replacements;
        std::unordered_set<std::uint32_t> dropped;
        for (const auto& block : function_.blocks) {
            for (const auto id : block.values) {
                const auto& value = function_.values[id.value];
                if (!converts_qualifiers(value)) continue;
                const auto& users = uses.uses(id);
                if (users.empty() ||
                    !std::all_of(users.begin(), users.end(), [&](const ValueUse& use) {
                        if (!use.user || use.kind != UseKind::Operand) return false;
                        const auto& user = function_.values[use.user->value];
                        return store_kind(user.kind) && use.index == stored_operand(user);
                    })) continue;
                replacements.add(id, value.operands[0]);
                dropped.insert(id.value);
            }
        }
        if (dropped.empty()) return false;
        replacements.apply(function_);
        for (auto& block : function_.blocks)
            std::erase_if(block.values, [&](ValueId id) { return dropped.contains(id.value); });
        compact_managed_values(function_);
        return true;
    }

    // ---- Joins ----

    struct Join {
        BlockId block;
        ValueId phi;
    };

    // Resolve simple joins first. A nested choice can expose another
    // single-use load, so recompute the uses before moving it.
    bool join_records() {
        if (!joins_records(function_, module_)) return false;
        const DominatorTree dominators(function_);
        const bool compact = options_.optimize_for == OptimizationGoal::Size ||
                             options_.optimize_for == OptimizationGoal::MinimumSize;
        const auto held = std::uint64_t{compact ? 1U : budget()[0]} *
                          (subtarget_.integer_register_bits() / 8U);
        bool changed = false;
        for (;;) {
            std::vector<Join> joins;
            for (const auto& block : function_.blocks) {
                if (!dominators.reachable(block.id) || block.predecessors.empty()) continue;
                for (const auto id : block.values) {
                    const auto& value = function_.values[id.value];
                    if (value.kind == ValueKind::Phi && record(value.type) &&
                        !value.incoming.empty() && std::ranges::all_of(value.incoming, [&](const auto& path) {
                            return dominators.reachable(path.predecessor) &&
                                function_.blocks[path.predecessor.value].terminator.kind == TerminatorKind::Branch;
                        })) joins.push_back({block.id, id});
                }
            }
            if (joins.empty()) return changed;
            const UseLists uses(function_);
            ValueReplacements replacements;
            std::unordered_set<std::uint32_t> removed;
            for (const auto& join : joins) {
                auto value = joined_value(join, replacements);
                if (!value) value = join_address(join, held, uses, removed);
                if (!value) continue;
                replacements.add(join.phi, *value);
                removed.insert(join.phi.value);
            }
            const bool simple = !removed.empty();
            if (!simple) {
                for (const auto& join : joins) {
                    // A return already has a home. Another slot for a
                    // value too large to split adds a full copy.
                    if (std::ranges::any_of(uses.uses(join.phi), [](const ValueUse& use) {
                            return use.kind == UseKind::Terminator;
                        })) continue;
                    replacements.add(join.phi, join_slot(join));
                    removed.insert(join.phi.value);
                }
            }
            if (removed.empty()) return changed;
            replacements.apply(function_);
            chain_effects(function_);
            remove_effectful_values(function_, removed);
            changed = true;
            if (!simple) return true;
        }
    }

    // The one record that every path passes on, with whatever qualifiers.
    std::optional<ValueId> joined_value(const Join& join, ValueReplacements& replacements) {
        std::optional<ValueId> joined;
        for (const auto& path : function_.values[join.phi.value].incoming) {
            auto id = path.value;
            while (converts_qualifiers(function_.values[id.value]))
                id = function_.values[id.value].operands[0];
            id = replacements.resolve(id);
            if (id == join.phi) continue;
            if (joined && *joined != id) return std::nullopt;
            joined = id;
        }
        // A constant-folded call may read a const object. Unlike a
        // store, a return or another phi requires the exact result type.
        const auto& phi = function_.values[join.phi.value];
        if (!joined || function_.values[joined->value].type == phi.type) return joined;
        location_ = phi.location;
        inline_site_ = phi.inline_site;
        const auto result = reinterpret(*joined, phi.type);
        place_at_start(join.block);
        return result;
    }

    // Values added at the end of a block, before its terminator.
    template <typename Body>
    auto append_to(BlockId block, const ManagedValue& like, const Body& body) {
        location_ = like.location;
        inline_site_ = like.inline_site;
        current_ = std::move(function_.blocks[block.value].values);
        const auto result = body();
        function_.blocks[block.value].values = std::move(current_);
        current_.clear();
        return result;
    }

    // Moves the values just added to the start of a block, after its phis.
    void place_at_start(BlockId block) {
        auto& values = function_.blocks[block.value].values;
        values.insert(std::ranges::find_if(values, [&](ValueId id) {
            return function_.values[id.value].kind != ValueKind::Phi;
        }), current_.begin(), current_.end());
        current_.clear();
    }

    // Follow the straight-line tail of a folded choice back to its load.
    bool unchanged(ValueId load, BlockId from) const {
        for (;;) {
            const auto& block = function_.blocks[from.value];
            for (const auto id : std::views::reverse(block.values)) {
                if (id == load) return true;
                const auto& value = function_.values[id.value];
                if (value.effect_output && (!load_kind(value.kind) || value.is_volatile_access))
                    return false;
            }
            if (from == function_.entry || block.predecessors.size() != 1) return false;
            from = block.predecessors.front();
            if (function_.blocks[from.value].terminator.kind != TerminatorKind::Branch) return false;
        }
    }

    // The one read that follows the join where every path reads the record
    // from memory that nothing writes from there on: of the same place, or,
    // for more than the `held` bytes, of the address that the paths join.
    std::optional<ValueId> join_address(const Join& join, std::uint64_t held, const UseLists& uses,
                                        std::unordered_set<std::uint32_t>& removed) {
        const auto phi = function_.values[join.phi.value];
        // One address joins where a vector would in every lane.
        if (divides_vectors(module_, subtarget_, phi.type)) held = 0;
        const auto space = [&](const ManagedValue& load) {
            return load.operands.empty() ? 0U
                : module_.type(function_.values[load.operands[0].value].type).address_space;
        };
        std::vector<ManagedValue> loads;
        std::vector<std::uint32_t> conversions;
        for (const auto& path : phi.incoming) {
            auto id = path.value;
            for (auto user = join.phi;; user = std::exchange(id, function_.values[id.value].operands[0])) {
                if (std::ranges::any_of(uses.uses(id), [&](const ValueUse& use) { return use.user != user; }))
                    return std::nullopt;
                if (!converts_qualifiers(function_.values[id.value])) break;
                conversions.push_back(id.value);
            }
            const auto& load = function_.values[id.value];
            if (!load_kind(load.kind) || load.is_volatile_access || !record(load.type) ||
                !unchanged(id, path.predecessor)) return std::nullopt;
            loads.push_back(load);
        }
        auto read = loads.front();
        const bool one = std::ranges::all_of(loads, [&](const ManagedValue& load) {
            return load.kind == read.kind && load.slot == read.slot && load.object == read.object &&
                   load.operands == read.operands;
        });
        if (!one && (module_.record(*module_.type(phi.type).record).size <= held ||
                     std::ranges::any_of(loads, [&](const ManagedValue& load) {
                         return load.slot || space(load) != space(read); }))) return std::nullopt;
        ManagedValue address;
        address.kind = ValueKind::Phi;
        unsigned known = 0;
        auto site = phi.inline_site;
        for (std::size_t index = 0; index < loads.size(); ++index) {
            const auto& load = loads[index];
            const auto from = phi.incoming[index].predecessor;
            const auto same = std::ranges::find(address.incoming, from, &PhiIncoming::predecessor);
            if (!one)
                address.incoming.push_back({from, same != address.incoming.end() ? same->value
                    : append_to(from, load, [&] { return record_bytes(load); })});
            const auto at = alignment(load, load.type);
            known = index == 0 ? at : std::min(known, at);
            // The read keeps the site of an inlined body, whose record can
            // overlap what its caller stores it in.
            if (site == phi.inline_site) site = load.inline_site;
            removed.insert(load.id.value);
        }
        location_ = phi.location;
        inline_site_ = phi.inline_site;
        if (one) {
            read.effect_input.reset();
            read.effect_output.reset();
            read.memory_alignment = known;
            read.type_classes = 0;
            read.access_record.reset();
            read.access_offset.reset();
            read.access_begin = read.access_end = 0;
        } else {
            const auto bytes = function_.values[address.incoming.front().value.value].type;
            address.type = bytes;
            read = {};
            read.kind = ValueKind::PointerLoad;
            read.type = module_.unqualified(phi.type);
            read.operands = {reinterpret(add(std::move(address)), pointer(read.type, bytes))};
            read.memory_alignment = known;
        }
        inline_site_ = site;
        const auto result = reinterpret(add(std::move(read)), phi.type);
        place_at_start(join.block);
        removed.insert(conversions.begin(), conversions.end());
        return result;
    }

    // The read of a slot that every path stores the record in.
    ValueId join_slot(const Join& join) {
        const auto phi = function_.values[join.phi.value];
        ManagedSlot slot;
        slot.id = SlotId{static_cast<std::uint32_t>(function_.slots.size())};
        slot.location = phi.location;
        slot.type = module_.unqualified(phi.type);
        slot.name = "$joined";
        location_ = phi.location;
        inline_site_ = phi.inline_site;
        ManagedValue load;
        load.kind = ValueKind::Load;
        load.type = slot.type;
        load.slot = slot.id;
        const auto result = reinterpret(add(std::move(load)), phi.type);
        // Before any path stores again: records that a loop exchanges keep
        // what the previous iteration left.
        place_at_start(join.block);
        for (const auto& path : phi.incoming) {
            if (path.value == join.phi) continue;
            ManagedValue store;
            store.kind = ValueKind::Store;
            store.type = *module_.builtin(BuiltinType::Void);
            store.slot = slot.id;
            store.operands = {path.value};
            append_to(path.predecessor, phi, [&] { return add(std::move(store)); });
        }
        function_.slots.push_back(std::move(slot));
        return result;
    }

    // ---- Planning ----

    bool record(hir::TypeId id) const { return copied_record(module_, id); }

    // The alignment proven for the record a load or store accesses.
    unsigned alignment(const ManagedValue& access, hir::TypeId type) const {
        return access_alignment(function_, module_, target_, access, type);
    }

    // The register budget of a copy that loads all its units first: half
    // of each bank's allocatable registers.
    std::array<unsigned, 2> budget() const {
        const auto describe = target_.cost_model.register_pressure;
        if (!describe) return {8, 0};
        RegisterPressureQuery query;
        if (function_.interface_registers)
            query.interface_registers = function_.interface_registers(function_, module_, subtarget_, options_);
        query.interfaces.push_back(
            find_abi(target_, module_.function(function_.source).abi));
        const auto model = describe(subtarget_, options_, query);
        const auto half = [&](const RegisterPressureBank& bank) {
            const auto colors = bank.registers.size() > bank.scratch_registers
                ? static_cast<unsigned>(bank.registers.size()) - bank.scratch_registers : 0U;
            return std::max(model.spills_around_loops ? 8U : 2U, colors / 2U);
        };
        return {half(model.integer), model.floating.registers.empty() ? 0U : half(model.floating)};
    }

    // Keep the floating widths that local reads use. A byte range with no
    // such consumer keeps the ordinary integer or vector copy plan.
    void prefer_floating_units(Copy& copy, const std::vector<MemoryUnit>& fields,
                               unsigned load_alignment, unsigned store_alignment) const {
        if (fields.empty()) return;
        const auto floating_cost = target_.cost_model.floating_copy_access;
        std::vector<MemoryUnit> units;
        for (const auto& original : copy.units) {
            std::vector<MemoryUnit> parts;
            auto offset = original.offset;
            const auto end = offset + original.bytes;
            const auto gap = [&](std::uint64_t until) {
                for (auto part : plan_memory_units(until - offset, aligned_at(load_alignment, offset),
                        aligned_at(store_alignment, offset), subtarget_, options_)) {
                    part.offset += offset;
                    parts.push_back(part);
                }
            };
            unsigned saved = 0;
            for (const auto& field : fields) {
                if (field.offset < offset || field.offset >= end ||
                    field.bytes > end - field.offset ||
                    !floating_cost(subtarget_, field.bytes, aligned_at(load_alignment, field.offset)) ||
                    !floating_cost(subtarget_, field.bytes, aligned_at(store_alignment, field.offset)))
                    continue;
                gap(field.offset);
                parts.push_back(field);
                offset = field.offset + field.bytes;
                // The scalar consumer otherwise needs at least one transfer
                // or a separate load of these bytes.
                ++saved;
            }
            if (saved != 0) {
                gap(end);
                const auto cost = [&](const MemoryUnit& unit) {
                    const auto from = aligned_at(load_alignment, unit.offset);
                    const auto to = aligned_at(store_alignment, unit.offset);
                    if (unit.floating)
                        return floating_cost(subtarget_, unit.bytes, from) +
                            floating_cost(subtarget_, unit.bytes, to);
                    return subtarget_.memory_access_instructions(
                        options_, {unit.bytes, from, false, unit.vector}) +
                        subtarget_.memory_access_instructions(
                            options_, {unit.bytes, to, true, unit.vector});
                };
                unsigned total = 0;
                for (const auto& part : parts) total += cost(part);
                // An isolated floating read can be colder than the copy.
                // Keep the original grouping when only that read benefits.
                if ((parts.size() == 1 || saved > 1) && total <= cost(original) + saved) {
                    units.insert(units.end(), parts.begin(), parts.end());
                    continue;
                }
            }
            units.push_back(original);
        }
        copy.units = std::move(units);
    }

    // Use the units of preceding stores where the target can move
    // them, so ordinary forwarding can take the stored values. For a
    // local slot, match fields throughout the block for promotion. For
    // other memory, look only for stores close enough to stall a wider
    // load and leave the rest of the transfer wide.
    std::vector<MemoryUnit> source_units(const ManagedBlock& block, std::size_t position,
                                         const MemoryAccess& source, std::uint64_t size,
                                         unsigned load_alignment, unsigned store_alignment,
                                         const AccessAnalysis& analysis,
                                         const CompilerOptions& options, MemoryUnitUse use = MemoryUnitUse::Transfer,
                                         unsigned window = 0) const {
        struct Extent {
            std::uint64_t first, last;
            bool floating;
        };
        std::vector<std::optional<std::size_t>> writer(size);
        std::vector<Extent> extents;
        const auto mark = [&](std::uint64_t first, std::uint64_t last, bool floating, bool whole = true) {
            // A store that spills past the copy writes bytes of no unit.
            extents.push_back({whole ? first : size, last, floating});
            for (auto at = first; at < last; ++at)
                if (!writer[at]) writer[at] = extents.size() - 1;
        };
        unsigned distance = 0;
        for (auto index = position; index-- > 0;) {
            const auto& value = function_.values[block.values[index].value];
            if (window && value.kind != ValueKind::LifetimeStart && value.kind != ValueKind::LifetimeEnd) {
                if (distance == window || value.is_volatile_access ||
                    (value.effect_output && !store_kind(value.kind) && !load_kind(value.kind))) break;
                // Constants, field offsets and pointer casts usually fold
                // into the memory instruction.
                if (value.kind != ValueKind::ConstantInteger && value.kind != ValueKind::Cast &&
                    value.kind != ValueKind::IndexedAddress) ++distance;
            }
            if ((value.kind == ValueKind::LifetimeStart || value.kind == ValueKind::LifetimeEnd) &&
                value.slot && source.address.base == MemoryAddress::Base::Slot &&
                value.slot->value == source.address.id) break;
            if (!store_kind(value.kind)) continue;
            const auto access = analysis.access(value);
            if (!access || access->address.base != source.address.base ||
                access->address.id != source.address.id ||
                access->address.index != source.address.index || access->address.scale != source.address.scale ||
                (!window && source.address.index)) continue;
            if (window) {
                const auto offset = static_cast<std::uint64_t>(access->address.offset) -
                                    static_cast<std::uint64_t>(source.address.offset);
                if (offset >= size || access->size > size - offset) continue;
                // A record store can itself be a copy split into fields.
                // These are hints for widths only. Intervening stores to
                // other addresses may alias and still prevent forwarding.
                const auto plan = stores_.find(value.id.value);
                if (plan != stores_.end()) {
                    for (const auto& unit : copies_[plan->second].units)
                        mark(offset + unit.offset, offset + unit.offset + unit.bytes, unit.floating);
                } else {
                    const auto type = function_.values[value.operands[stored_operand(value)].value].type;
                    mark(offset, offset + access->size, floating_copy_type(module_, type));
                }
                continue;
            }
            const auto begin = access->address.offset - source.address.offset;
            const auto end = begin + static_cast<std::int64_t>(access->size);
            const auto limit = static_cast<std::int64_t>(size);
            if (end <= 0 || begin >= limit) continue;
            const auto first = static_cast<std::uint64_t>(std::max<std::int64_t>(begin, 0));
            const auto last = static_cast<std::uint64_t>(std::min(end, limit));
            mark(first, last, false, begin >= 0 && end <= limit);
        }
        if (window && extents.empty()) return {};
        if (extents.empty())
            return plan_memory_units(size, load_alignment, store_alignment, subtarget_, options, use);
        const auto register_bytes = std::max(1U, subtarget_.integer_register_bits() / 8U);
        const auto widest = use == MemoryUnitUse::ScalarTransfer ? TransferVector{}
                                                                 : transfer_vector(subtarget_, options);
        std::vector<MemoryUnit> units;
        unsigned matched = 0;
        for (std::uint64_t offset = 0; offset < size;) {
            if (const auto store = writer[offset]; store && extents[*store].first == offset) {
                const auto bytes = extents[*store].last - offset;
                bool whole = true;
                for (auto at = offset; at < offset + bytes; ++at) whole = whole && writer[at] == store;
                const auto width = static_cast<unsigned>(bytes);
                const auto floats = target_.cost_model.floating_copy_access;
                const bool floating = extents[*store].floating && floats &&
                    floats(subtarget_, width, aligned_at(load_alignment, offset)) &&
                    floats(subtarget_, width, aligned_at(store_alignment, offset));
                const bool vector = !floating && bytes > register_bytes;
                const bool movable = floating || (std::has_single_bit(bytes) &&
                    (!vector || (bytes >= 2 * widest.lane_bytes && bytes <= widest.bytes)) &&
                    subtarget_.memory_access_instructions(
                        options, {width, aligned_at(load_alignment, offset), false, vector}) &&
                    subtarget_.memory_access_instructions(
                        options, {width, aligned_at(store_alignment, offset), true, vector}));
                if (whole && movable) {
                    units.push_back({offset, width, vector, floating, widest.lane_bytes});
                    ++matched;
                    offset += bytes;
                    continue;
                }
            }
            // Up to where the next store's bytes begin.
            auto next = offset + 1;
            while (next < size && !(writer[next] && extents[*writer[next]].first == next)) ++next;
            for (auto unit : plan_memory_units(next - offset, aligned_at(load_alignment, offset),
                                               aligned_at(store_alignment, offset), subtarget_, options, use)) {
                unit.offset += offset;
                units.push_back(unit);
            }
            offset = next;
        }
        // Allow at most two extra transfers over a load and a store,
        // counting a matched load as forwarded.
        if (window && (!matched || 2 * units.size() > matched + 4)) return {};
        return units;
    }

    // A record that scalar replacement can split, and the fields that the
    // function reads and writes in it and in the other such records that
    // it shares copies with. Something else may read it whole.
    struct LocalRecord {
        bool splits{}, written{}, whole{}, passed{}, parted{};
        std::vector<MemoryUnit> fields;
        // Where in memory the record came from and went to, and the scalars
        // that loops write.
        std::vector<MemoryAddress> came, went;
        std::vector<std::uint64_t> counted;

        // A copy back to where the record came from stores only what changed.
        bool moves() const {
            return passed || parted || !std::ranges::all_of(went, [&](const MemoryAddress& place) {
                return std::ranges::find(came, place) != came.end();
            });
        }

        // Wide units suit a record that only passes through, but would take
        // apart or put together the vectors that the function uses.
        bool by_field() const {
            return splits && !fields.empty() &&
                (written || !whole || std::ranges::any_of(fields, &MemoryUnit::vector));
        }
    };

    struct Candidate {
        Copy copy;
        std::vector<ValueId> casts;
        BlockId block;
        std::size_t position;
    };

    // More fields than any register file holds leave the record in memory.
    static bool add_field(LocalRecord& local, const MemoryUnit& field) {
        if (!local.splits || std::ranges::any_of(local.fields, [&](const MemoryUnit& other) {
                return field.offset == other.offset && field.bytes == other.bytes &&
                    field.floating == other.floating && field.vector == other.vector;
            })) return false;
        if (local.fields.size() == 64) local.splits = false;
        else local.fields.push_back(field);
        return true;
    }

    MemoryUnit field_unit(std::uint64_t offset, std::uint64_t bytes, hir::TypeId type) const {
        const auto floating_cost = target_.cost_model.floating_copy_access;
        const auto width = static_cast<unsigned>(bytes);
        return {offset, width, false, floating_copy_type(module_, type) && floating_cost &&
            floating_cost(subtarget_, width, width) != 0};
    }

    std::vector<LocalRecord> local_records(const AccessAnalysis& analysis, std::span<const Candidate> copies,
                                           const std::vector<std::optional<BlockId>>& placed,
                                           const std::array<unsigned, 2>& limits,
                                           const DominatorTree& dominators) const {
        std::vector<LocalRecord> locals(function_.slots.size());
        if (!function_.labels.empty()) return locals;
        std::optional<LoopForest> loops;
        DeclaredVectors declared(function_, module_, target_);
        for (const auto& slot : function_.slots)
            locals[slot.id.value].splits = local_scalar_record(module_, slot, analysis);
        std::unordered_set<std::uint32_t> copied;
        for (const auto& candidate : copies) {
            copied.insert(candidate.copy.load.value);
            for (const auto store : candidate.copy.stores) copied.insert(store.value);
        }
        for (const auto& value : function_.values) {
            if (!placed[value.id.value] || copied.contains(value.id.value) ||
                (!load_kind(value.kind) && !store_kind(value.kind))) continue;
            const auto access = analysis.access(value);
            if (!access || access->address.base != MemoryAddress::Base::Slot) continue;
            auto& local = locals[access->address.id];
            if (!local.splits) continue;
            const bool store = store_kind(value.kind);
            const auto type = store ? function_.values[value.operands[stored_operand(value)].value].type : value.type;
            const auto size = module_.record(*module_.type(function_.slots[access->address.id].type).record).size;
            const bool vector = vector_field_access(module_, type, access, size) &&
                declared.contains(SlotId{access->address.id}, static_cast<std::uint64_t>(access->address.offset), access->size);
            if (record(type)) {
                // A call or a return takes it, or a call gives it.
                local.whole = local.whole || !store;
                local.passed = true;
            } else if (!vector && !scalar_record_access(function_, value, module_, type, access, size)) {
                local.splits = false;
            } else if (!store || !zero_splat(function_, value.operands[stored_operand(value)])) {
                const auto offset = static_cast<std::uint64_t>(access->address.offset);
                auto field = field_unit(offset, access->size, type);
                if (vector) {
                    field.vector = true;
                    field.field = plain_vector(module_, type);
                }
                add_field(local, field);
                local.written = local.written || store;
                if (store && !vector) {
                    if (!loops) loops.emplace(function_, dominators);
                    if (loops->innermost_loop(*placed[value.id.value])) local.counted.push_back(offset);
                }
            }
        }
        struct Side { std::uint32_t slot; std::uint64_t offset; };
        struct Flow { Side from, to; std::uint64_t bytes; };
        std::vector<Flow> flows;
        const auto side = [](const std::optional<MemoryAccess>& access) -> std::optional<Side> {
            if (!access || access->address.base != MemoryAddress::Base::Slot || access->address.index ||
                access->address.offset < 0) return std::nullopt;
            return Side{access->address.id, static_cast<std::uint64_t>(access->address.offset)};
        };
        for (const auto& candidate : copies) {
            const auto& load = function_.values[candidate.copy.load.value];
            const auto source = analysis.access(load);
            const auto from = side(source);
            for (const auto store : candidate.copy.stores) {
                const auto dest = analysis.access(function_.values[store.value]);
                const auto to = side(dest);
                if (!source || source->address.base != MemoryAddress::Base::Slot) {
                    if (source && to && to->offset == 0) locals[to->slot].came.push_back(source->address);
                } else if (from && to && locals[to->slot].splits) {
                    flows.push_back({*from, *to, module_.record(*module_.type(load.type).record).size});
                } else {
                    auto& local = locals[source->address.id];
                    local.whole = true;
                    if (dest && from && from->offset == 0) local.went.push_back(dest->address);
                    else local.parted = true;
                }
            }
        }
        // Both sides of a copy, which can be parts of one record, need the
        // same units in the copied bytes. A field that reaches beyond them,
        // or fields that nobody counts any more, need every one of the bytes.
        const auto share = [&](const Side& from, const Side& to, std::uint64_t bytes) {
            bool changed = false;
            auto& target = locals[to.slot];
            const auto merge = [&](bool& mine, bool theirs) {
                changed = changed || (theirs && !mine);
                mine = mine || theirs;
            };
            merge(target.written, locals[from.slot].written);
            merge(target.whole, locals[from.slot].whole || !locals[from.slot].splits);
            const auto fields = locals[from.slot].fields;
            for (auto field : fields) {
                if (field.offset + field.bytes <= from.offset || field.offset >= from.offset + bytes) continue;
                if (field.offset < from.offset || field.offset + field.bytes > from.offset + bytes) {
                    merge(target.whole, true);
                    continue;
                }
                field.offset = field.offset - from.offset + to.offset;
                changed = add_field(target, field) || changed;
            }
            const auto add = [&](auto& list, const auto& one) {
                if (std::ranges::find(list, one) != list.end()) return;
                list.push_back(one);
                changed = true;
            };
            const auto counted = locals[from.slot].counted;
            for (const auto at : counted)
                if (at >= from.offset && at < from.offset + bytes) add(target.counted, at - from.offset + to.offset);
            merge(target.parted, locals[from.slot].parted || from.offset != to.offset);
            if (from.slot != to.slot) {
                for (const auto& place : locals[from.slot].came) add(target.came, place);
                for (const auto& place : locals[from.slot].went) add(target.went, place);
            }
            return changed;
        };
        std::erase_if(flows, [&](const Flow& flow) { return !locals[flow.from.slot].splits; });
        for (bool changed = true; changed;) {
            changed = false;
            for (const auto& flow : flows) {
                changed = share(flow.to, flow.from, flow.bytes) || changed;
                changed = share(flow.from, flow.to, flow.bytes) || changed;
            }
        }
        // What a record moves to another place includes every lane. One that
        // is read or replaced then costs less inside its vector than the
        // pieces around it, unless a loop keeps it.
        for (const auto& slot : function_.slots) {
            auto& local = locals[slot.id.value];
            if (!local.splits || !local.whole || !local.moves()) continue;
            for (const auto& member : declared.of(slot.id)) {
                if (vector_home(module_, subtarget_, *member.field) == VectorHome::Divided) continue;
                const auto inside = [&](std::uint64_t at) { return at >= member.offset && at < member.offset + member.bytes; };
                unsigned lanes = 0;
                for (const auto& field : local.fields)
                    if (!field.vector && inside(field.offset)) lanes += field.bytes;
                if (lanes != 0 && lanes < member.bytes && std::ranges::none_of(local.counted, inside))
                    add_field(local, member);
            }
        }
        // Lanes narrower than a word cost more than words where they only
        // pass through: a call would put them together and take them apart,
        // and a copy of more lanes than the registers hold spills them.
        for (auto& local : locals) {
            std::array<unsigned, 2> lanes{};
            for (const auto& field : local.fields) {
                if (!field.vector || vector_home(module_, subtarget_, *field.field) != VectorHome::Divided) continue;
                const auto element = *module_.type(*field.field).element;
                if (type_bits(module_, element) < subtarget_.integer_register_bits())
                    lanes[limits[1] && floating_type(module_, element)] += module_.type(*field.field).lanes;
            }
            if ((local.passed && lanes[0] + lanes[1] != 0) ||
                (local.whole && (lanes[0] > 2 * limits[0] || lanes[1] > 2 * limits[1])))
                local.splits = false;
        }
        return locals;
    }

    // The units of a copy into or out of records in registers, one for each
    // field: a wider unit would only have to be taken apart or put together.
    // Members between the fields move only if the record is also copied
    // whole; otherwise nothing reads them.
    std::vector<MemoryUnit> split_units(const Copy& copy, const std::optional<MemoryAccess>& source,
                                        std::uint64_t size, unsigned load_alignment, unsigned store_alignment,
                                        const AccessAnalysis& analysis, std::span<const LocalRecord> locals,
                                        const std::array<unsigned, 2>& limits) const {
        std::vector<MemoryUnit> fields;
        bool whole = false;
        const auto collect = [&](const std::optional<MemoryAccess>& access) {
            if (!access || access->address.base != MemoryAddress::Base::Slot || access->address.index ||
                access->address.offset < 0) return false;
            const auto& local = locals[access->address.id];
            if (!local.by_field()) return false;
            whole = whole || local.whole;
            const auto base = static_cast<std::uint64_t>(access->address.offset);
            for (auto field : local.fields) {
                if (field.offset + field.bytes <= base || field.offset >= base + size) continue;
                if (field.offset < base || field.offset + field.bytes > base + size) {
                    whole = true;
                    continue;
                }
                field.offset -= base;
                fields.push_back(field);
            }
            return true;
        };
        if (!collect(source) && !std::ranges::all_of(copy.stores, [&](ValueId store) {
                return collect(analysis.access(function_.values[store.value]));
            })) return {};
        if (fields.empty()) return {};
        std::ranges::sort(fields, [](const MemoryUnit& a, const MemoryUnit& b) {
            return a.offset != b.offset ? a.offset < b.offset : a.bytes > b.bytes;
        });
        const auto register_bytes = std::max(1U, subtarget_.integer_register_bits() / 8U);
        const auto floating_cost = target_.cost_model.floating_copy_access;
        std::vector<MemoryUnit> units;
        std::array<unsigned, 2> counts{};
        std::uint64_t offset = 0;
        // Beside a vector in a register the other bytes may have one too.
        const bool registers = std::ranges::any_of(fields, [&](const MemoryUnit& field) {
            return field.vector && vector_home(module_, subtarget_, *field.field) != VectorHome::Divided;
        });
        const auto use = registers ? MemoryUnitUse::Transfer : MemoryUnitUse::ScalarTransfer;
        const auto ordinary = [&](std::uint64_t until) {
            for (auto unit : plan_memory_units(until - offset, aligned_at(load_alignment, offset),
                    aligned_at(store_alignment, offset), subtarget_, options_, use)) {
                unit.offset += offset;
                units.push_back(unit);
                ++counts[unit.vector];
            }
            offset = until;
        };
        std::vector<bool> members;
        const auto gap = [&](std::uint64_t until) {
            if (whole && offset < until) {
                if (members.empty()) {
                    members.resize(size);
                    mark_members(module_, target_, function_.values[copy.load.value].type, 0, members);
                }
                while (offset < until) {
                    auto end = offset;
                    while (end < until && members[end]) ++end;
                    if (end > offset) ordinary(end);
                    else ++offset;
                }
            }
            offset = until;
        };
        for (std::size_t i = 0; i < fields.size(); ++i) {
            auto field = fields[i];
            if (field.offset + field.bytes <= offset) continue;
            if (field.offset < offset) return {};
            gap(field.offset);
            // A float is a unit of its own unless something reads its bits.
            for (auto j = i + 1; j < fields.size() && fields[j].offset < field.offset + field.bytes; ++j)
                field.floating &= fields[j].floating && fields[j].bytes == field.bytes;
            const auto from = aligned_at(load_alignment, offset), to = aligned_at(store_alignment, offset);
            field.floating = field.floating && floating_cost(subtarget_, field.bytes, from) &&
                floating_cost(subtarget_, field.bytes, to);
            if (field.vector) {
                // Lowering splits the vectors that the target cannot hold,
                // like those of plain variables.
                units.push_back(field);
                offset += field.bytes;
                ++counts[1];
            } else if (field.floating || (field.bytes <= register_bytes &&
                    subtarget_.memory_access_instructions(options_, {field.bytes, from, false, false}) &&
                    subtarget_.memory_access_instructions(options_, {field.bytes, to, true, false}))) {
                units.push_back(field);
                offset += field.bytes;
                ++counts[field.floating];
            } else {
                ordinary(field.offset + field.bytes);
            }
        }
        gap(size);
        if (counts[0] > limits[0] || counts[1] > std::max(limits[1], 8U)) return {};
        return units;
    }

    // Whether each unit of a copy can load just before its store: nothing
    // between the load and its one store writes the source, and the two
    // overlap exactly or not at all. The language promises the latter for an
    // assignment or initialization that copies an object, and no pass before
    // this one forwards a record, so such a copy is a load and a store of the
    // same inlined body. A record that an inlined call returns and its caller
    // stores is not; the analysis must show the two apart or identical.
    bool forward(const Copy& copy, const ManagedValue& load,
                 const std::optional<MemoryAccess>& source, const AccessAnalysis& analysis) const {
        if (copy.stores.size() != 1) return false;
        const auto& store = function_.values[copy.stores.front().value];
        if (store.effect_input != load.effect_output) return false;
        if (store.inline_site == load.inline_site) return true;
        const auto to = analysis.access(store);
        return source && to && (!analysis.may_alias(*source, *to) || source->address == to->address);
    }

    // Initializers and short memory moves may already be vector transfers.
    // Look through the record copies just planned: their units, not the
    // aggregate types, are the accesses scalar replacement will see.
    void lane_copies(const AccessAnalysis& analysis, const UseLists& uses,
                     std::span<const std::optional<BlockId>> placed,
                     const std::array<unsigned, 2>& limits) {
        struct Transfer { ValueId load, store; MemoryAccess from, to; };
        std::vector<Transfer> transfers;
        std::unordered_map<std::uint32_t, LocalRecord> layouts;
        const auto local = [&](const std::optional<MemoryAccess>& access) {
            if (!access || access->address.base != MemoryAddress::Base::Slot ||
                access->address.index || access->address.offset < 0) return false;
            const auto& slot = function_.slots[access->address.id];
            return local_scalar_record(module_, slot, analysis) &&
                static_cast<std::uint64_t>(access->address.offset) + access->size <=
                    module_.record(*module_.type(slot.type).record).size;
        };
        for (const auto& load : function_.values) {
            if (!load_kind(load.kind) || !load.effect_output || !placed[load.id.value] ||
                module_.type(load.type).kind != hir::Type::Kind::Vector) continue;
            const auto users = uses.uses(load.id);
            if (users.size() != 1 || !users[0].user || users[0].kind != UseKind::Operand) continue;
            const auto& store = function_.values[users[0].user->value];
            if (store.kind != ValueKind::PointerStore || users[0].index != 1 ||
                !placed[store.id.value] || !store.effect_output) continue;
            const auto from = analysis.access(load), to = analysis.access(store);
            if (!local(from) || !local(to) || from->size != to->size) continue;
            transfers.push_back({load.id, store.id, *from, *to});
            layouts[from->address.id].splits = layouts[to->address.id].splits = true;
        }
        if (transfers.empty()) return;
        for (const auto& v : function_.values) {
            if (!placed[v.id.value] || (!load_kind(v.kind) && !store_kind(v.kind))) continue;
            const auto access = analysis.access(v);
            if (!access || access->address.base != MemoryAddress::Base::Slot ||
                !layouts.contains(access->address.id)) continue;
            auto& layout = layouts.at(access->address.id);
            const auto offset = static_cast<std::uint64_t>(access->address.offset);
            const auto& plans = load_kind(v.kind) ? loads_ : stores_;
            if (access->address.index || access->address.offset < 0) {
                layout.splits = false;
            } else if (const auto it = plans.find(v.id.value); it != plans.end()) {
                for (auto unit : copies_[it->second].units) {
                    unit.offset += offset;
                    if (!unit.vector) add_field(layout, unit);
                }
            } else {
                const auto type = load_kind(v.kind) ? v.type :
                    function_.values[v.operands[stored_operand(v)].value].type;
                if (module_.type(type).kind == hir::Type::Kind::Builtin &&
                    std::has_single_bit(access->size) && access->size <= 8)
                    add_field(layout, field_unit(offset, access->size, type));
            }
        }
        const auto partition = [&](const MemoryAccess& access) {
            std::vector<MemoryUnit> units;
            const auto& layout = layouts.at(access.address.id);
            if (!layout.splits) return units;
            auto start = static_cast<std::uint64_t>(access.address.offset);
            for (auto field : layout.fields) {
                if (field.offset + field.bytes <= start || field.offset >= start + access.size) continue;
                field.offset -= start;
                units.push_back(field);
            }
            std::ranges::sort(units, {}, &MemoryUnit::offset);
            return units;
        };
        for (const auto& [load, store, from, to] : transfers) {
            auto fields = partition(from);
            if (fields.size() < 2 || fields.size() * fields.front().bytes != from.size ||
                fields.size() > (fields.front().floating ? std::max(8U, limits[1]) : limits[0])) continue;
            const auto complete = [&](const auto& units) {
                if (units.size() != fields.size()) return false;
                for (std::size_t i = 0; i < units.size(); ++i)
                    if (units[i].bytes != fields.front().bytes || units[i].offset != i * fields.front().bytes ||
                        units[i].floating != fields.front().floating) return false;
                return true;
            };
            if (!complete(fields) || !complete(partition(to))) continue;
            // A byte copy need not obey the overlap rule for assignments.
            loads_[load.value] = stores_[store.value] = copies_.size();
            copies_.push_back({load, {store}, std::move(fields), Strategy::Gather});
        }
    }

    void plan(const ManagedModule* managed) {
        std::vector<std::uint64_t> visits;
        const auto& entity = module_.function(function_.source);
        if (entity.naked) return;
        const UseLists uses(function_);
        const AccessAnalysis analysis(function_, module_, target_);
        const auto limits = budget();
        const DominatorTree dominators(function_);
        std::vector<std::optional<BlockId>> placed(function_.values.size());
        for (const auto& block : function_.blocks)
            if (dominators.reachable(block.id))
                for (const auto id : block.values) placed[id.value] = block.id;
        struct FloatingRead {
            MemoryUnit unit;
            BlockId block;
        };
        bool vector_reads = false;
        std::vector<bool> scalar_reads(function_.slots.size());
        std::vector<std::vector<FloatingRead>> floating_fields(function_.slots.size());
        for (const auto& value : function_.values) {
            if (!placed[value.id.value] || !load_kind(value.kind)) continue;
            const auto kind = module_.type(value.type).kind;
            vector_reads |= kind == hir::Type::Kind::Vector;
            if (kind != hir::Type::Kind::Builtin && kind != hir::Type::Kind::Pointer) continue;
            const auto access = analysis.access(value);
            if (!access || access->address.base != MemoryAddress::Base::Slot ||
                access->address.index || access->address.offset < 0 ||
                !record(function_.slots[access->address.id].type)) continue;
            if (!value.is_volatile_access && access->size <= 8)
                scalar_reads[access->address.id] = true;
            if (target_.cost_model.floating_copy_access && floating_copy_type(module_, value.type)) {
                floating_fields[access->address.id].push_back({{
                    static_cast<std::uint64_t>(access->address.offset),
                    static_cast<unsigned>(access->size), false, true}, *placed[value.id.value]});
            }
        }
        std::vector<Candidate> candidates;
        for (const auto& block : function_.blocks) {
            for (std::size_t position = 0; position < block.values.size(); ++position) {
                const auto id = block.values[position];
                const auto& value = function_.values[id.value];
                if (!load_kind(value.kind) || value.is_volatile_access || !placed[id.value] ||
                    !value.effect_output || !record(value.type)) continue;
                Candidate candidate{{id, {}, {}, Strategy::Gather}, {}, block.id, position};
                auto& copy = candidate.copy;
                auto& casts = candidate.casts;
                std::vector<ValueId> pending{id};
                bool valid = true;
                while (valid && !pending.empty()) {
                    const auto current = pending.back();
                    pending.pop_back();
                    for (const auto& use : uses.uses(current)) {
                        const auto* user = use.user ? &function_.values[use.user->value] : nullptr;
                        if (!user || use.kind != UseKind::Operand || !placed[use.user->value]) {
                            valid = false;
                        } else if (user->kind == ValueKind::Cast &&
                                   user->cast == CastOperation::Reinterpret &&
                                   record(user->type) &&
                                   module_.type(user->type).record == module_.type(value.type).record) {
                            casts.push_back(*use.user);
                            pending.push_back(*use.user);
                        } else if (store_kind(user->kind) && !user->is_volatile_access &&
                                   use.index == stored_operand(*user) &&
                                   std::find(copy.stores.begin(), copy.stores.end(), *use.user) ==
                                       copy.stores.end()) {
                            copy.stores.push_back(*use.user);
                        } else {
                            valid = false;
                        }
                    }
                }
                if (valid && !copy.stores.empty()) candidates.push_back(std::move(candidate));
            }
        }
        const auto locals = local_records(analysis, candidates, placed, limits, dominators);
        const bool vector_registers = transfer_vector(subtarget_, options_).in_register;
        for (auto& candidate : candidates) {
            auto& copy = candidate.copy;
            const auto& casts = candidate.casts;
            const auto& block = function_.blocks[candidate.block.value];
            const auto position = candidate.position;
            const auto id = copy.load;
            const auto& value = function_.values[id.value];
            const auto size = module_.record(*module_.type(value.type).record).size;
            unsigned store_alignment = 0;
            for (const auto store : copy.stores) {
                const auto& access = function_.values[store.value];
                const auto at = alignment(access, value.type);
                store_alignment = store_alignment == 0 ? at : std::min(store_alignment, at);
            }
            const auto source = analysis.access(value);
            auto load_alignment = alignment(value, value.type);
            // If a local copy feeds field reads, widening just because
            // the parent is aligned can force the fields to be extracted
            // and repacked. Keep the record's own units in that case.
            if (value.access_record && load_alignment > 1 &&
                std::ranges::any_of(copy.stores, [&](ValueId store) {
                    const auto dest = analysis.access(function_.values[store.value]);
                    return dest && dest->address.base == MemoryAddress::Base::Slot &&
                        scalar_reads[dest->address.id];
                }))
                load_alignment = std::min(load_alignment, natural_alignment_of(module_, value.type, target_));
            // Integer cells can feed scalar reads of the destination.
            // Values only ever copied whole can still use wide units.
            const auto local = [&](const std::optional<MemoryAccess>& access) {
                return access && access->address.base == MemoryAddress::Base::Slot && !access->address.index &&
                    local_scalar_record(module_, function_.slots[access->address.id], analysis);
            };
            const bool scalar_copy = function_.labels.empty() &&
                size <= limits[0] * (subtarget_.integer_register_bits() / 8U) && local(source) &&
                std::ranges::all_of(copy.stores, [&](ValueId store) {
                    const auto dest = analysis.access(function_.values[store.value]);
                    return local(dest) && scalar_reads[dest->address.id];
                });
            // Without a register of its own a vector moves only memory, and
            // not what a call passes.
            const auto passed = [&](const std::optional<MemoryAccess>& access) {
                return access && access->address.base == MemoryAddress::Base::Slot && locals[access->address.id].passed;
            };
            const auto use = scalar_copy || (!vector_registers && (passed(source) ||
                    std::ranges::any_of(copy.stores, [&](ValueId store) {
                        return passed(analysis.access(function_.values[store.value]));
                    })))
                ? MemoryUnitUse::ScalarTransfer : MemoryUnitUse::Transfer;
            // Two words stored separately cannot forward to a wider read.
            // Split where one instruction moves both. At speed split also
            // where integer operations can read spills, and in dispatchers
            // where scalar_copy above excludes the whole function. Two
            // word-sized members then keep their own units across handler
            // entries and partial updates. Vectors that the function uses
            // are not words.
            const auto& costs = target_.cost_model;
            const auto vectors = [&](const std::optional<MemoryAccess>& access) {
                return access && access->address.base == MemoryAddress::Base::Slot &&
                    std::ranges::any_of(locals[access->address.id].fields, &MemoryUnit::vector);
            };
            const bool pair = word_pair(value.type) && !vectors(source) &&
                std::ranges::none_of(copy.stores, [&](ValueId store) {
                    return vectors(analysis.access(function_.values[store.value]));
                }) &&
                ((costs.word_pair_access && options_.peephole2) ||
                 (options_.optimize_for == OptimizationGoal::Speed &&
                  (costs.integer_spill_operand || !function_.labels.empty())));
            if (pair)
                copy.units = plan_memory_units(size, load_alignment, store_alignment, subtarget_, options_,
                                              MemoryUnitUse::ScalarTransfer);
            else
                copy.units = split_units(copy, source, size, load_alignment, store_alignment, analysis, locals, limits);
            if (copy.units.empty())
                copy.units = parameter_units(copy, source, size, load_alignment, store_alignment, analysis);
            const bool split = !copy.units.empty();
            if (!split) copy.units = source && source->address.base == MemoryAddress::Base::Slot
                ? source_units(block, position, *source, size, load_alignment,
                               store_alignment, analysis, options_, use)
                : plan_memory_units(size, load_alignment, store_alignment,
                                    subtarget_, options_, use);
            bool recent = false;
            if (managed && !split && source && (source->address.base != MemoryAddress::Base::Slot ||
                source->address.index) && options_.optimize_for == OptimizationGoal::Speed && options_.tree_fre &&
                copy.units.size() == 1 && size >= 4 && copy.stores.size() == 1) {
                if (visits.empty()) visits = block_frequencies(*managed, function_, module_, 1U << 20);
                const auto frequency = visits[block.id.value];
                const auto entry = visits[function_.entry.value];
                if (frequency && frequency >= entry / 4) {
                    // Look farther back on paths traversed repeatedly.
                    auto parts = source_units(block, position, *source, size, load_alignment, store_alignment,
                                              analysis, options_, MemoryUnitUse::Transfer, frequency > entry ? 12 : 8);
                    if (parts.size() > 1 && (parts.size() == 2 || frequency >= entry)) {
                        copy.units = std::move(parts);
                        recent = true;
                    }
                }
            }
            if (!split && !recent && target_.cost_model.floating_copy_access && limits[1] != 0 &&
                copy.units.size() <= straight_unit_limit(options_)) {
                std::vector<MemoryUnit> fields;
                const auto collect = [&](const std::optional<MemoryAccess>& access, BlockId at) {
                    if (!access || access->address.base != MemoryAddress::Base::Slot ||
                        access->address.index || access->address.offset < 0) return;
                    const auto base = static_cast<std::uint64_t>(access->address.offset);
                    const bool addressed = analysis.addressed(SlotId{access->address.id});
                    const auto& exit = function_.blocks[at.value].terminator;
                    for (const auto& read : floating_fields[access->address.id]) {
                        // For a slot that remains in memory, only count reads reached
                        // directly by the copy. A conditional reader might never run.
                        if (addressed && read.block != at &&
                            (exit.kind != TerminatorKind::Branch ||
                             exit.successors.front() != read.block)) continue;
                        auto field = read.unit;
                        if (field.offset < base || field.offset - base >= size ||
                            field.bytes > size - (field.offset - base)) continue;
                        field.offset -= base;
                        fields.push_back(field);
                    }
                };
                collect(source, block.id);
                for (const auto store : copy.stores)
                    collect(analysis.access(function_.values[store.value]), *placed[store.value]);
                std::sort(fields.begin(), fields.end(), [](const auto& left, const auto& right) {
                    return left.offset != right.offset ? left.offset < right.offset
                                                      : left.bytes > right.bytes;
                });
                prefer_floating_units(copy, fields, load_alignment, store_alignment);
            }
            copy.large = !split && !recent && large_copy(copy, limits);
            // Gather matching loads before a possibly aliasing store
            // so that it cannot hide the other fields from forwarding.
            if (!recent && forward(copy, value, source, analysis)) {
                copy.strategy = Strategy::Forward;
            } else if (copy.large) {
                // A value that may overlap its destination partially,
                // which no store changes before the copy's own.
                if (copy.stores.size() != 1 ||
                    function_.values[copy.stores.front().value].effect_input !=
                        value.effect_output)
                    continue;
                copy.strategy = Strategy::Overlap;
            }
            for (const auto cast : casts) casts_.insert(cast.value);
            for (const auto store : copy.stores) stores_[store.value] = copies_.size();
            loads_[id.value] = copies_.size();
            copies_.push_back(std::move(copy));
        }
        if (vector_reads && function_.labels.empty()) lane_copies(analysis, uses, placed, limits);
    }

    // ---- Rewriting ----

    // Blocks are rebuilt in order. `add` appends to the block being rebuilt,
    // `chained` follows the current effect, and a loop splits the block,
    // whose remaining values then go to its continuation.

    ValueId add(ManagedValue value) {
        value.id = ValueId{static_cast<std::uint32_t>(function_.values.size())};
        value.location = location_;
        value.inline_site = inline_site_;
        function_.values.push_back(std::move(value));
        current_.push_back(function_.values.back().id);
        return function_.values.back().id;
    }

    EffectId new_effect(EffectKind kind) {
        ManagedEffect effect;
        effect.id = EffectId{static_cast<std::uint32_t>(function_.effects.size())};
        effect.location = location_;
        effect.kind = kind;
        function_.effects.push_back(effect);
        return effect.id;
    }

    ValueId chained(ManagedValue value) {
        const auto effect = new_effect(EffectKind::Operation);
        value.effect_input = effect_;
        value.effect_output = effect;
        const auto id = add(std::move(value));
        function_.effects[effect.value].input = effect_;
        function_.effects[effect.value].operation = id;
        effect_ = effect;
        return id;
    }

    void redirect(EffectId from, EffectId to) {
        for (auto& value : function_.values)
            if (value.effect_input == from) value.effect_input = to;
        for (auto& effect : function_.effects) {
            if (effect.input == from) effect.input = to;
            for (auto& incoming : effect.incoming)
                if (incoming.effect == from) incoming.effect = to;
        }
        for (auto& block : function_.blocks)
            if (block.terminator.effect == from) block.terminator.effect = to;
    }

    // remove_effectful_values forwards the removed operation's output
    // to its input. Point that input at the end of the replacement, so
    // all expansions redirect their readers in one walk.
    void finish(const ManagedValue& original) {
        if (original.effect_output)
            function_.values[original.id.value].effect_input = effect_;
        dropped_.insert(original.id.value);
    }

    // A block, empty, whose entry effect joins what its predecessors leave.
    BlockId new_block() {
        ManagedBlock block;
        block.id = BlockId{static_cast<std::uint32_t>(function_.blocks.size())};
        block.location = location_;
        block.effect = new_effect(EffectKind::Phi);
        function_.blocks.push_back(std::move(block));
        return function_.blocks.back().id;
    }

    // Ends the block being rebuilt here: what follows, with its terminator,
    // moves to a new block, which is returned.
    BlockId split() {
        const auto head = block_;
        function_.blocks[head.value].values = std::move(current_);
        current_.clear();
        const auto after = new_block();
        auto& rest = function_.blocks[after.value];
        auto& from = function_.blocks[head.value];
        rest.terminator = std::exchange(from.terminator, ManagedTerminator{});
        for (const auto successor : rest.terminator.successors) {
            auto& target = function_.blocks[successor.value];
            std::replace(target.predecessors.begin(), target.predecessors.end(), head, after);
            for (auto& incoming : function_.effects[target.effect.value].incoming)
                if (incoming.predecessor == head) incoming.predecessor = after;
            for (const auto id : target.values)
                for (auto& incoming : function_.values[id.value].incoming)
                    if (incoming.predecessor == head) incoming.predecessor = after;
        }
        const auto entry = function_.blocks[after.value].effect;
        if (rest.terminator.effect == effect_) rest.terminator.effect = entry;
        redirect(effect_, entry);
        return after;
    }

    void terminate(TerminatorKind kind, std::optional<ValueId> condition,
                   std::vector<BlockId> successors) {
        auto& block = function_.blocks[block_.value];
        block.values = std::move(current_);
        current_.clear();
        for (const auto successor : successors) {
            auto& target = function_.blocks[successor.value];
            target.predecessors.push_back(block_);
            function_.effects[target.effect.value].incoming.push_back({block_, effect_});
        }
        block.terminator = {kind, location_, condition, std::move(successors), effect_, inline_site_};
    }

    void open(BlockId block) {
        block_ = block;
        effect_ = function_.blocks[block.value].effect;
        current_.clear();
    }

    ValueId constant(hir::TypeId type, std::uint64_t integer) {
        ManagedValue value;
        value.kind = ValueKind::ConstantInteger;
        value.type = type;
        value.integer = integer;
        return add(std::move(value));
    }

    ValueId constant(std::uint64_t integer) { return constant(uptr_, integer); }

    ValueId binary(BinaryOperation operation, hir::TypeId type, ValueId left, ValueId right) {
        ManagedValue value;
        value.kind = ValueKind::Binary;
        value.binary = operation;
        value.type = type;
        value.operands = {left, right};
        return add(std::move(value));
    }

    // A pointer to `pointee` in the address space of `like`.
    hir::TypeId pointer(hir::TypeId pointee, hir::TypeId like) {
        return module_.pointer_to(pointee, module_.type(like).address_space);
    }

    ValueId reinterpret(ValueId source, hir::TypeId type) {
        if (function_.values[source.value].type == type) return source;
        return add(make_cast(function_, module_, type, CastOperation::Reinterpret, source));
    }

    ValueId indexed(ValueId base, ValueId index) {
        ManagedValue address;
        address.kind = ValueKind::IndexedAddress;
        address.type = function_.values[base.value].type;
        address.operands = {base, index};
        return add(std::move(address));
    }

    // The bytes of the record that a load or store accesses.
    ValueId record_bytes(const ManagedValue& access) {
        ValueId address;
        if (access.slot) {
            auto& slot = function_.slots[access.slot->value];
            slot.address_taken = true;
            ManagedValue value;
            value.kind = ValueKind::SlotAddress;
            value.type = module_.pointer_to(slot.type);
            value.slot = access.slot;
            address = add(std::move(value));
        } else if (access.object) {
            ManagedValue value;
            value.kind = ValueKind::GlobalAddress;
            value.type = module_.pointer_to(module_.object(*access.object).type);
            value.object = access.object;
            address = add(std::move(value));
        } else if (access.kind == ValueKind::IndexedLoad) {
            address = indexed(access.operands[0], access.operands[1]);
        } else {
            address = access.operands[0];
        }
        return reinterpret(address, pointer(byte_, function_.values[address.value].type));
    }

    // A pointer to the unit type at `offset` bytes into `bytes`.
    ValueId unit_pointer(ValueId bytes, std::uint64_t offset, hir::TypeId type) {
        const auto at = offset == 0 ? bytes : indexed(bytes, constant(offset));
        return reinterpret(at, pointer(type, function_.values[bytes.value].type));
    }

    unsigned unit_alignment(const ManagedValue& access, hir::TypeId record_type,
                            const MemoryUnit& unit) const {
        const auto at = aligned_at(alignment(access, record_type), unit.offset);
        return at >= unit.bytes ? 0U : at;
    }

    ValueId load_unit(ValueId address, const MemoryUnit& unit, unsigned alignment) {
        ManagedValue load;
        load.kind = ValueKind::PointerLoad;
        load.type = memory_unit_type(module_, unit);
        load.operands = {address};
        load.memory_alignment = alignment;
        const auto loaded = chained(std::move(load));
        // Hand on a vector in the type that the function's other accesses have.
        return unit.field ? reinterpret(loaded, *unit.field) : loaded;
    }

    void store_unit(ValueId address, ValueId source, unsigned alignment) {
        ManagedValue store;
        store.kind = ValueKind::PointerStore;
        store.type = *module_.builtin(BuiltinType::Void);
        store.operands = {address, source};
        store.memory_alignment = alignment;
        (void)chained(std::move(store));
    }

    // Runs `body(index)` for each index below `count`, in a loop of its own
    // block.
    template <typename Body>
    void loop(std::uint64_t count, const Body& body) {
        const auto head = block_;
        const auto start = constant(0);
        const auto after = split();
        const auto repeat = new_block();
        current_ = std::move(function_.blocks[head.value].values);
        terminate(TerminatorKind::Branch, std::nullopt, {repeat});
        open(repeat);
        ManagedValue phi;
        phi.kind = ValueKind::Phi;
        phi.type = uptr_;
        phi.incoming = {{head, start}};
        const auto index = add(std::move(phi));
        body(index);
        const auto next = binary(BinaryOperation::Add, uptr_, index, constant(1));
        const auto more = binary(BinaryOperation::NotEqual, *module_.builtin(BuiltinType::Bool),
                                 next, constant(count));
        function_.values[index.value].incoming.push_back({repeat, next});
        terminate(TerminatorKind::ConditionalBranch, more, {repeat, after});
        open(after);
    }

    // Runs `body(source, destination)` `count` times in a loop of its own
    // block, with two unit pointers that start at `source` and `destination`
    // and move by `step` units after each pass.
    template <typename Body>
    void pointer_loop(std::uint64_t count, ValueId source, ValueId destination,
                      std::uint64_t step, bool descending, const Body& body) {
        const auto head = block_;
        const auto start = constant(0);
        const auto after = split();
        const auto repeat = new_block();
        current_ = std::move(function_.blocks[head.value].values);
        terminate(TerminatorKind::Branch, std::nullopt, {repeat});
        open(repeat);
        const auto phi = [&](hir::TypeId type, ValueId first) {
            ManagedValue value;
            value.kind = ValueKind::Phi;
            value.type = type;
            value.incoming = {{head, first}};
            return add(std::move(value));
        };
        const auto index = phi(uptr_, start);
        const auto from = phi(function_.values[source.value].type, source);
        const auto to = phi(function_.values[destination.value].type, destination);
        body(from, to);
        const auto bits = module_.address_bits;
        const auto delta = constant((descending ? 0 - step : step) &
            (bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1U));
        const auto next_from = indexed(from, delta);
        const auto next_to = indexed(to, delta);
        const auto next = binary(BinaryOperation::Add, uptr_, index, constant(1));
        const auto more = binary(BinaryOperation::NotEqual, *module_.builtin(BuiltinType::Bool),
                                 next, constant(count));
        function_.values[index.value].incoming.push_back({repeat, next});
        function_.values[from.value].incoming.push_back({repeat, next_from});
        function_.values[to.value].incoming.push_back({repeat, next_to});
        terminate(TerminatorKind::ConditionalBranch, more, {repeat, after});
        open(after);
    }

    // Runs `upward` or `downward`, as `condition` holds or not, each in a
    // block of its own before the rest.
    template <typename Upward, typename Downward>
    void choose(ValueId condition, const Upward& upward, const Downward& downward) {
        const auto head = block_;
        const auto after = split();
        const auto yes = new_block();
        const auto no = new_block();
        current_ = std::move(function_.blocks[head.value].values);
        terminate(TerminatorKind::ConditionalBranch, condition, {yes, no});
        open(yes);
        upward();
        terminate(TerminatorKind::Branch, std::nullopt, {after});
        open(no);
        downward();
        terminate(TerminatorKind::Branch, std::nullopt, {after});
        open(after);
    }

    // Copies the units of `copy` from `source` to `destination` in address
    // order, or in reverse order when `descending`, in groups of up to four
    // whose loads precede their stores; in a large copy, a run of equal
    // units longer than the straight-line limit becomes a loop that moves a
    // group in each pass, or one unit for size.
    void move_units(const Copy& copy, const ManagedValue& load, ValueId source,
                    const ManagedValue& store, ValueId destination,
                    const CompilerOptions& options, bool descending = false, std::optional<ValueId> fill = {}) {
        constexpr std::uint64_t group = 4;
        const std::uint64_t pass_units =
            options.optimize_for == OptimizationGoal::Size ||
                    options.optimize_for == OptimizationGoal::MinimumSize
                ? 1U : group;
        const auto record_type = load.type;
        const auto limit = straight_unit_limit(options);
        struct Run {
            std::size_t first, last;
        };
        std::vector<Run> runs;
        for (std::size_t first = 0; first < copy.units.size();) {
            auto last = first;
            while (last + 1 < copy.units.size() &&
                   copy.units[last + 1].bytes == copy.units[first].bytes &&
                   copy.units[last + 1].floating == copy.units[first].floating &&
                   copy.units[last + 1].vector == copy.units[first].vector) ++last;
            runs.push_back({first, last});
            first = last + 1;
        }
        if (descending) std::reverse(runs.begin(), runs.end());
        for (const auto& run : runs) {
            const auto& unit = copy.units[run.first];
            const auto type = memory_unit_type(module_, unit);
            const auto filled = fill ? std::optional(broadcast_byte(*fill, unit)) : std::nullopt;
            const auto from = unit_alignment(load, record_type, unit);
            const auto to = unit_alignment(store, record_type, unit);
            const auto count = run.last - run.first + 1;
            // The units of the run from `first`, `size` of them, in order.
            const auto straight = [&](std::uint64_t first, std::uint64_t size) {
                for (std::uint64_t start = 0; start < size; start += group) {
                    const auto members = std::min(group, size - start);
                    const auto begin = descending ? size - start - members : start;
                    std::vector<std::pair<const MemoryUnit*, ValueId>> values;
                    for (std::uint64_t step = 0; step < members; ++step) {
                        const auto& at = copy.units[run.first + first + begin + step];
                        values.push_back({&at, filled ? *filled : load_unit(
                            unit_pointer(source, at.offset, memory_unit_type(module_, at)), at,
                            unit_alignment(load, record_type, at))});
                    }
                    for (const auto& [at, value] : values)
                        store_unit(unit_pointer(destination, at->offset, memory_unit_type(module_, *at)), value,
                                   unit_alignment(store, record_type, *at));
                }
            };
            auto straight_limit = limit;
            if (copy.price_unit_accesses && pass_units == 1) {
                const auto cost = subtarget_.memory_access_instructions(
                    options, {unit.bytes, to == 0 ? unit.bytes : to, true, unit.vector}) +
                    (fill ? 0U : subtarget_.memory_access_instructions(
                        options, {unit.bytes, from == 0 ? unit.bytes : from, false, unit.vector}));
                straight_limit = std::min(limit, 1U + 6U / std::max(1U, cost));
            }
            if (!copy.large || count <= straight_limit) {
                straight(0, count);
                continue;
            }
            const auto passes = count / pass_units;
            const auto rest = count % pass_units;
            // Call placement runs after induction variable optimization.
            // Give each unrolled group constant displacements directly.
            if (descending || (!arguments_.empty() && pass_units > 1)) {
                if (descending) straight(passes * pass_units, rest);
                const auto start = unit.offset + (descending ? (passes - 1) * pass_units * unit.bytes : 0);
                const auto source_start = unit_pointer(source, start, type);
                const auto destination_start = unit_pointer(destination, start, type);
                pointer_loop(passes, source_start, destination_start, pass_units, descending,
                          [&](ValueId from_pass, ValueId to_pass) {
                    std::vector<ValueId> values;
                    for (std::uint64_t step = 0; step < pass_units; ++step) {
                        values.push_back(filled ? *filled : load_unit(
                            step == 0 ? from_pass : indexed(from_pass, constant(step)), unit, from));
                    }
                    for (std::uint64_t step = 0; step < pass_units; ++step) {
                        store_unit(step == 0 ? to_pass : indexed(to_pass, constant(step)),
                                   values[step], to);
                    }
                });
                if (!descending) straight(passes * pass_units, rest);
                continue;
            }
            const auto source_run = unit_pointer(source, unit.offset, type);
            const auto destination_run = unit_pointer(destination, unit.offset, type);
            loop(passes, [&](ValueId pass) {
                const auto first = pass_units == 1 ? pass
                    : binary(BinaryOperation::ShiftLeft, uptr_, pass,
                             constant(static_cast<std::uint64_t>(std::countr_zero(pass_units))));
                std::vector<ValueId> values;
                for (std::uint64_t step = 0; step < pass_units; ++step) {
                    const auto index = step == 0
                        ? first : binary(BinaryOperation::Add, uptr_, first, constant(step));
                    values.push_back(filled ? *filled : load_unit(indexed(source_run, index), unit, from));
                }
                for (std::uint64_t step = 0; step < pass_units; ++step) {
                    const auto index = step == 0
                        ? first : binary(BinaryOperation::Add, uptr_, first, constant(step));
                    store_unit(indexed(destination_run, index), values[step], to);
                }
            });
            // The units no whole pass takes are last in the run.
            straight(passes * pass_units, rest);
        }
    }

    ValueId broadcast_byte(ValueId byte, const MemoryUnit& unit) {
        const auto type = memory_unit_type(module_, unit);
        const auto scalar = unit.vector ? *module_.type(type).element : type;
        const auto bytes = unit.vector ? unit.lane_bytes : unit.bytes;
        const auto op = bytes == 1 ? CastOperation::Reinterpret : CastOperation::ZeroExtend;
        auto result = add(make_cast(function_, module_, scalar, op, byte));
        if (bytes > 1) {
            std::uint64_t repeated = 0;
            for (unsigned at = 0; at < bytes; ++at) repeated |= std::uint64_t{1} << (8 * at);
            result = binary(BinaryOperation::Multiply, scalar, result, constant(scalar, repeated));
        }
        if (unit.vector) {
            ManagedValue splat;
            splat.kind = ValueKind::Splat;
            splat.type = type;
            splat.operands = {result};
            result = add(std::move(splat));
        }
        return result;
    }

    template<class Body>
    void runtime_loop(ValueId count, const Body& body) {
        const auto head = block_;
        const auto start = constant(0);
        const auto nonzero = binary(BinaryOperation::NotEqual, *module_.builtin(BuiltinType::Bool), count, start);
        const auto after = split();
        const auto repeat = new_block();
        current_ = std::move(function_.blocks[head.value].values);
        terminate(TerminatorKind::ConditionalBranch, nonzero, {repeat, after});
        open(repeat);
        ManagedValue phi;
        phi.kind = ValueKind::Phi;
        phi.type = uptr_;
        phi.incoming = {{head, start}};
        const auto index = add(std::move(phi));
        body(index);
        const auto next = binary(BinaryOperation::Add, uptr_, index, constant(1));
        const auto more = binary(BinaryOperation::NotEqual, *module_.builtin(BuiltinType::Bool), next, count);
        function_.values[index.value].incoming.push_back({repeat, next});
        terminate(TerminatorKind::ConditionalBranch, more, {repeat, after});
        open(after);
    }

    unsigned pointer_alignment(ValueId pointer, const AccessAnalysis& analysis) const {
        const auto& type = module_.type(function_.values[pointer.value].type);
        const auto natural = natural_alignment_of(module_, *type.pointee, target_);
        const auto requested = module_.type(*type.pointee).alignment;
        const auto declared = requested ? std::min(natural, requested) : natural;
        if (for_assignment_) return declared;
        const auto address = analysis.decompose(pointer);
        unsigned base_alignment;
        if (address.base == MemoryAddress::Base::Slot) {
            const auto& slot = function_.slots[address.id];
            base_alignment = std::max(slot.minimum_alignment, static_cast<unsigned>(
                hir::layout_alignment(module_, slot.type, target_).value_or(1)));
        } else if (address.base == MemoryAddress::Base::Object) {
            const auto& object = module_.object(hir::ObjectId{address.id});
            base_alignment = std::max(object.minimum_alignment, static_cast<unsigned>(
                hir::layout_alignment(module_, object.type, target_).value_or(1)));
        } else {
            return declared;
        }
        auto proven = aligned_at(base_alignment, static_cast<std::uint64_t>(address.offset));
        if (address.index) proven = aligned_at(proven, address.scale);
        return std::max(declared, proven);
    }

    void expand_memory(const ManagedValue& value, const ManagedBlock& block,
                       std::size_t position, const CompilerOptions& options) {
        const bool set = value.intrinsic == IntrinsicOperation::Memset;
        const AccessAnalysis analysis(function_, module_, target_);
        const auto destination_alignment = pointer_alignment(value.operands[0], analysis);
        const auto source_alignment = set ? destination_alignment : pointer_alignment(value.operands[1], analysis);
        const auto bytes_pointer = [&](ValueId pointer_value) {
            return reinterpret(pointer_value, pointer(byte_, function_.values[pointer_value.value].type));
        };
        const auto destination = bytes_pointer(value.operands[0]);
        const auto source = set ? destination : bytes_pointer(value.operands[1]);
        const auto count = value.operands[2];
        const auto fill = set ? std::optional(value.operands[1]) : std::nullopt;
        const auto amount = function_.values[count.value];
        const auto direction = [&](bool descending, unsigned width,
                                   unsigned from_alignment, unsigned to_alignment) {
            if (amount.kind == ValueKind::ConstantInteger) {
                ManagedValue load;
                load.type = byte_;
                load.memory_alignment = source_alignment;
                ManagedValue store;
                store.memory_alignment = destination_alignment;
                const auto widest = std::max(subtarget_.integer_register_bits() / 8U,
                    transfer_vector(subtarget_, options, set).bytes);
                if (amount.integer > static_cast<std::uint64_t>(straight_unit_limit(options)) * widest) {
                    // Plan one repeating group, rather than a range-sized list.
                    const auto unit = plan_memory_units(widest,
                        set ? std::nullopt : std::optional(source_alignment), destination_alignment,
                        subtarget_, options).front();
                    const auto members = options.optimize_for == OptimizationGoal::Size ||
                        options.optimize_for == OptimizationGoal::MinimumSize ? 1U : 4U;
                    const auto span = static_cast<std::uint64_t>(unit.bytes) * members;
                    const auto passes = amount.integer / span;
                    const auto rest = amount.integer % span;
                    Copy group;
                    group.units.assign(members, unit);
                    for (unsigned at = 0; at < members; ++at)
                        group.units[at].offset = static_cast<std::uint64_t>(at) * unit.bytes;
                    const auto tail = [&] {
                        Copy copy;
                        copy.units = plan_memory_units(rest,
                            set ? std::nullopt : std::optional(source_alignment), destination_alignment,
                            subtarget_, options);
                        const auto offset = constant(passes * span);
                        const auto source_tail = indexed(source, offset);
                        const auto destination_tail = indexed(destination, offset);
                        move_units(copy, load, source_tail, store, destination_tail, options,
                                   descending, fill);
                    };
                    if (descending && rest) tail();
                    loop(passes, [&](ValueId pass) {
                        if (descending)
                            pass = binary(BinaryOperation::Subtract, uptr_, constant(passes - 1), pass);
                        const auto offset = binary(BinaryOperation::Multiply, uptr_, pass, constant(span));
                        const auto source_group = indexed(source, offset);
                        const auto destination_group = indexed(destination, offset);
                        move_units(group, load, source_group, store, destination_group, options,
                                   descending, fill);
                    });
                    if (!descending && rest) tail();
                    return;
                }
                Copy copy;
                ManagedValue access;
                access.kind = ValueKind::PointerLoad;
                access.type = byte_;
                access.operands = {value.operands[1]};
                const auto memory = set ? std::nullopt : analysis.access(access);
                copy.units = memory && memory->address.base == MemoryAddress::Base::Slot
                    ? source_units(block, position, *memory, amount.integer, source_alignment,
                                   destination_alignment, analysis, options)
                    : plan_memory_units(amount.integer, set ? std::nullopt : std::optional(source_alignment),
                                        destination_alignment, subtarget_, options);
                copy.large = true;
                copy.price_unit_accesses = !for_assignment_;
                move_units(copy, load, source, store, destination, options, descending, fill);
                return;
            }
            const auto shift = constant(static_cast<unsigned>(std::countr_zero(width)));
            const auto whole = width == 1 ? count : binary(BinaryOperation::ShiftRightLogical, uptr_, count, shift);
            const auto tail = width == 1 ? constant(0) : binary(BinaryOperation::BitAnd, uptr_, count, constant(width - 1));
            const auto boundary = width == 1 ? count : binary(BinaryOperation::ShiftLeft, uptr_, whole, shift);
            const auto units = [&](bool remainder) {
                const auto size = remainder ? 1U : width;
                const MemoryUnit unit{0, size, false};
                const auto type = memory_unit_type(module_, unit);
                const auto filled = fill ? std::optional(broadcast_byte(*fill, unit)) : std::nullopt;
                const auto passes = remainder ? tail : whole;
                runtime_loop(passes, [&](ValueId index) {
                    if (descending)
                        index = binary(BinaryOperation::Subtract, uptr_,
                            binary(BinaryOperation::Subtract, uptr_, passes, constant(1)), index);
                    auto offset = size == 1 ? index : binary(BinaryOperation::ShiftLeft, uptr_, index, shift);
                    if (remainder) offset = binary(BinaryOperation::Add, uptr_, boundary, offset);
                    const auto address = [&](ValueId base) {
                        return reinterpret(indexed(base, offset), pointer(type, function_.values[base.value].type));
                    };
                    const auto assumed = [&](unsigned alignment) {
                        return size <= alignment ? 0U : alignment;
                    };
                    const auto data = filled ? *filled :
                        load_unit(address(source), unit, assumed(from_alignment));
                    store_unit(address(destination), data, assumed(to_alignment));
                });
            };
            if (descending && width > 1) units(true);
            units(false);
            if (!descending && width > 1) units(true);
        };
        const auto move = [&](unsigned width, unsigned from, unsigned to) {
            if (value.intrinsic != IntrinsicOperation::Memmove) {
                direction(false, width, from, to);
                return;
            }
            const auto destination_integer = reinterpret(destination, uptr_);
            const auto source_integer = reinterpret(source, uptr_);
            const auto upward = binary(BinaryOperation::UnsignedLessEqual, *module_.builtin(BuiltinType::Bool),
                                       destination_integer, source_integer);
            choose(upward, [&] { direction(false, width, from, to); },
                           [&] { direction(true, width, from, to); });
        };
        if (amount.kind == ValueKind::ConstantInteger || module_.function(function_.source).naked) {
            move(1, source_alignment, destination_alignment);
            return;
        }
        const auto largest = std::bit_floor(std::max(1U, subtarget_.integer_register_bits() / 8U));
        const auto access_cost = [&](unsigned width, unsigned from, unsigned to) {
            const auto stored = subtarget_.memory_access_instructions(options, {width, to, true, false});
            const auto loaded = set ? 0U :
                subtarget_.memory_access_instructions(options, {width, from, false, false});
            return stored == 0 || (!set && loaded == 0) ? 0U : stored + loaded;
        };
        const bool speed = !for_assignment_ && options.optimize_for == OptimizationGoal::Speed;
        const auto width_for = [&](unsigned from, unsigned to) {
            const auto byte_cost = access_cost(1, from, to);
            auto width = speed ? largest : std::bit_floor(std::min({largest, from, to}));
            while (width > 1) {
                const auto cost = access_cost(width, from, to);
                if (cost != 0 && cost <= byte_cost) break;
                width /= 2;
            }
            return width;
        };
        const auto direct = width_for(source_alignment, destination_alignment);
        const auto aligned = width_for(largest, largest);
        // Price the dispatch against the loop iterations it saves over four
        // aligned units. The narrow path already handles every byte count.
        if (!speed || aligned <= direct ||
            4U * (aligned / direct - 1U) <= 4U) {
            move(direct, source_alignment, destination_alignment);
            return;
        }
        const auto address_bits = [&](ValueId address, unsigned alignment) {
            return alignment >= aligned ? constant(0) : reinterpret(address, uptr_);
        };
        ValueId addresses;
        if (set) {
            addresses = address_bits(destination, destination_alignment);
        } else {
            const auto source_bits = address_bits(source, source_alignment);
            addresses = binary(BinaryOperation::BitOr, uptr_, source_bits,
                               address_bits(destination, destination_alignment));
        }
        const auto masked = binary(BinaryOperation::BitAnd, uptr_, addresses, constant(aligned - 1));
        const auto bool_type = *module_.builtin(BuiltinType::Bool);
        const auto can_widen = binary(BinaryOperation::Equal, bool_type, masked, constant(0));
        choose(can_widen, [&] { move(aligned, aligned, aligned); },
                         [&] { move(direct, source_alignment, destination_alignment); });
    }

    void prepare_argument(const ManagedValue& call, const ArgumentCopy& plan) {
        const auto& arg = call.call_arguments[plan.index];
        auto source = reinterpret(*arg.value, pointer(byte_, function_.values[arg.value->value].type));
        if (plan.offset) source = indexed(source, constant(plan.offset));
        ValueId destination;
        ManagedValue base;
        if (plan.stack) {
            base.kind = ValueKind::StackAddress;
            base.type = uptr_;
            destination = reinterpret(chained(std::move(base)), module_.pointer_to(byte_));
            if (*plan.stack) destination = indexed(destination, constant(*plan.stack));
        } else {
            auto& slot = function_.slots.emplace_back();
            slot.id = SlotId{static_cast<std::uint32_t>(function_.slots.size() - 1)};
            slot.type = arg.type;
            slot.name = "$argument.copy";
            slot.location = location_;
            slot.address_taken = true;
            base.kind = ValueKind::SlotAddress;
            base.type = module_.pointer_to(slot.type);
            base.slot = slot.id;
            const auto address = add(std::move(base));
            auto& updated = function_.values[call.id.value];
            auto operand = call.call_signature ? 1U : 0U;
            for (unsigned i = 0; i < plan.index; ++i)
                if (call.call_arguments[i].value) operand += std::max(1U, call.call_arguments[i].native_piece_count);
            updated.operands[operand] = address;
            updated.call_arguments[plan.index].value = address;
            updated.call_arguments[plan.index].memory_alignment = plan.destination_alignment;
            destination = reinterpret(address, module_.pointer_to(byte_));
        }
        ManagedValue load, store;
        load.type = arg.type;
        load.memory_alignment = plan.source_alignment;
        store.memory_alignment = plan.destination_alignment;
        move_units(plan.copy, load, source, store, destination, options_);
        function_.values[call.id.value].call_arguments[plan.index].prepared = true;
    }

    void expand_load(const ManagedValue& value, const Copy& copy) {
        const auto bytes = record_bytes(value);
        auto& units = unit_values_[value.id.value];
        for (const auto& unit : copy.units) {
            const auto type = memory_unit_type(module_, unit);
            units.push_back(load_unit(unit_pointer(bytes, unit.offset, type), unit,
                                      unit_alignment(value, value.type, unit)));
        }
    }

    void expand_store(const ManagedValue& value, const Copy& copy) {
        // A copy: adding values moves the function's values.
        const auto load = function_.values[copy.load.value];
        const auto destination = record_bytes(value);
        if (copy.strategy == Strategy::Gather) {
            const auto& units = unit_values_[copy.load.value];
            for (std::size_t index = 0; index < copy.units.size(); ++index) {
                const auto type = memory_unit_type(module_, copy.units[index]);
                store_unit(unit_pointer(destination, copy.units[index].offset, type), units[index],
                           unit_alignment(value, load.type, copy.units[index]));
            }
            return;
        }
        const auto source = record_bytes(load);
        if (copy.strategy == Strategy::Overlap) {
            // Upward when the destination does not lie above the source.
            const auto bool_type = *module_.builtin(BuiltinType::Bool);
            const auto destination_integer = reinterpret(destination, uptr_);
            const auto source_integer = reinterpret(source, uptr_);
            const auto upward = binary(BinaryOperation::UnsignedLessEqual, bool_type,
                                       destination_integer, source_integer);
            choose(upward,
                   [&] { move_units(copy, load, source, value, destination, options_); },
                   [&] { move_units(copy, load, source, value, destination, options_, true); });
            return;
        }
        move_units(copy, load, source, value, destination, options_);
    }

    // The blocks in order, but each after the one that dominates it: a store
    // follows the load of its record.
    std::vector<std::uint32_t> dominators_first() const {
        const DominatorTree dominators(function_);
        const auto count = static_cast<std::uint32_t>(function_.blocks.size());
        std::priority_queue<std::uint32_t, std::vector<std::uint32_t>, std::greater<>> ready;
        for (const auto root : dominators.roots()) ready.push(root.value);
        std::vector<std::uint32_t> order;
        while (!ready.empty()) {
            order.push_back(ready.top());
            ready.pop();
            for (const auto child : dominators.children(BlockId{order.back()})) ready.push(child.value);
        }
        for (std::uint32_t index = 0; index < count; ++index)
            if (!dominators.reachable(BlockId{index})) order.push_back(index);
        return order;
    }

    void rebuild(std::span<const sample::BlockCount> counts = {}) {
        const bool cold = module_.function(function_.source).temperature ==
                          hir::FunctionTemperature::Cold;
        const bool can_shrink = !for_assignment_ &&
            options_.optimize_for != OptimizationGoal::Size &&
            options_.optimize_for != OptimizationGoal::MinimumSize;
        std::optional<CompilerOptions> compact;
        const auto memory_options = [&](std::uint32_t index) -> const CompilerOptions& {
            if (!can_shrink || (!cold && (counts.empty() || counts[index].executions != 0)))
                return options_;
            if (!compact) {
                compact.emplace(options_);
                compact->optimize_for = OptimizationGoal::Size;
            }
            return *compact;
        };
        for (const auto index : dominators_first()) {
            open(BlockId{index});
            const auto original_block = function_.blocks[index];
            const auto& original = original_block.values;
            for (std::size_t position = 0; position < original.size(); ++position) {
                const auto id = original[position];
                const auto value = function_.values[id.value];
                location_ = value.location;
                inline_site_ = value.inline_site;
                if (!arguments_.empty()) {
                    if (const auto found = arguments_.find(id.value); found != arguments_.end())
                        for (const auto& plan : found->second) prepare_argument(value, plan);
                } else if (expand_memory_operation(value)) {
                    expand_memory(value, original_block, position, memory_options(index));
                    finish(value);
                    continue;
                }
                if (casts_.contains(id.value)) continue;
                if (const auto found = loads_.find(id.value); found != loads_.end()) {
                    if (copies_[found->second].strategy == Strategy::Gather)
                        expand_load(value, copies_[found->second]);
                    finish(value);
                    continue;
                }
                if (const auto found = stores_.find(id.value); found != stores_.end()) {
                    expand_store(value, copies_[found->second]);
                    finish(value);
                    continue;
                }
                // A loop that copies an earlier parameter in ends the entry block.
                if (value.kind == ValueKind::Parameter && block_.value != index && !value.effect_output) {
                    function_.blocks[index].values.push_back(id);
                    continue;
                }
                current_.push_back(id);
                if (value.effect_output) effect_ = *value.effect_output;
            }
            function_.blocks[block_.value].values = std::move(current_);
            current_.clear();
        }
        // A record operation may expand into many loads and stores.
        // Recover the boundary from the following operation while
        // the detached original is still the first anchor. Compaction
        // would instead make an earlier address the first anchor.
        refresh_debug_bindings(function_);
    }

    ManagedFunction& function_;
    hir::Module& module_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    const TargetInfo& target_;
    hir::TypeId uptr_;
    hir::TypeId byte_;
    bool for_assignment_;
    std::vector<Copy> copies_;
    std::unordered_map<std::uint32_t, std::size_t> loads_;
    std::unordered_map<std::uint32_t, std::size_t> stores_;
    std::unordered_map<std::uint32_t, std::vector<ValueId>> unit_values_;
    std::unordered_set<std::uint32_t> casts_;
    std::unordered_set<std::uint32_t> dropped_;
    std::optional<std::vector<ArgumentAssignment>> incoming_parameters_;
    BlockId block_;
    EffectId effect_;
    std::vector<ValueId> current_;
    SourceLocation location_;
    std::optional<InlineSiteId> inline_site_;
};

// Lets calls and returns move records through memory: a call reads a record
// argument where the source loaded it and delivers a record result into the
// slot the source stores it to, a return reads its record where the source
// loaded it, and a slot that every return reads becomes the function's
// result object. The targets then copy each record once at the boundary.
class RecordBoundaries {
public:
    RecordBoundaries(ManagedFunction& function, hir::Module& module, const TargetInfo& target,
                     const RecordArgumentFilter& reads)
        : function_(function), module_(module), target_(target), reads_(reads) {}

    bool read_parameters() {
        parameters_only_ = true;
        return run();
    }

    bool run(const GroupEffects* effects = nullptr, bool result_object = true) {
        const auto& entity = module_.function(function_.source);
        if (entity.naked || hir::manual_interface(entity)) return false;
        const UseLists uses(function_);
        const AccessAnalysis analysis(function_, module_, target_);
        positions_.assign(function_.values.size(), std::nullopt);
        for (const auto& block : function_.blocks)
            for (std::size_t index = 0; index < block.values.size(); ++index)
                positions_[block.values[index].value] = Position{block.id, index};
        for (const auto& value : function_.values) {
            if (value.kind == ValueKind::Call && value.callee &&
                module_.function(*value.callee).returns_twice())
                returns_twice_ = true;
        }
        if (!parameters_only_) deliver_results(uses, analysis, effects);
        read_arguments(uses, analysis);
        read_returns(uses, analysis);
        if (!parameters_only_ && result_object) place_result(analysis);
        if (!changed_) return false;
        finish();
        return true;
    }

private:
    struct Position {
        BlockId block;
        std::size_t index{};
    };

    // A record load and the qualifier conversions that pass it on.
    struct Chain {
        ValueId load;
        std::vector<ValueId> casts;
    };

    bool same_record(hir::TypeId left, hir::TypeId right) const {
        return copied_record(module_, left) && copied_record(module_, right) &&
               module_.type(left).record == module_.type(right).record;
    }

    // A call whose record boundaries the targets place through memory: not a
    // tail transfer, and not a call of a naked function or through manual
    // locations, whose endpoints the call fixes itself.
    bool placeable(const ManagedValue& call) const {
        if (call.kind != ValueKind::Call || call.must_tail) return false;
        if (call.callee && module_.function(*call.callee).naked) return false;
        const auto signature = hir::call_signature(module_, call.callee, call.call_signature);
        return signature && !hir::manual_interface(*signature);
    }

    // The record load that `id` passes on through qualifier conversions.
    std::optional<Chain> chain(ValueId id) const {
        Chain result;
        for (;;) {
            const auto& value = function_.values[id.value];
            if (value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
                value.operands.size() == 1 &&
                same_record(function_.values[value.operands[0].value].type, value.type)) {
                result.casts.push_back(id);
                id = value.operands[0];
                continue;
            }
            if (!load_kind(value.kind) || value.is_volatile_access || !value.effect_output ||
                !copied_record(module_, value.type) || !placed(id))
                return std::nullopt;
            if (parameters_only_ && (value.kind != ValueKind::PointerLoad ||
                !function_.values[value.operands.front().value].parameter_address))
                return std::nullopt;
            result.load = id;
            return result;
        }
    }

    // Whether `id` was placed in a block when the pass began.
    bool placed(ValueId id) const {
        return id.value < positions_.size() && positions_[id.value].has_value();
    }

    // Whether nothing uses the chain's values but each other and `consumer`,
    // which reads the outermost one. Another argument of a call can pass
    // the same load without the cast.
    template <typename Consumer>
    bool consumed_by(const Chain& chain, const UseLists& uses, const Consumer& consumer) const {
        const auto outer = chain.casts.empty() ? chain.load : chain.casts.front();
        std::unordered_set<std::uint32_t> members{chain.load.value};
        for (const auto cast : chain.casts) members.insert(cast.value);
        for (const auto member : members) {
            const auto& list = uses.uses(ValueId{member});
            if (list.empty() ||
                !std::all_of(list.begin(), list.end(), [&](const ValueUse& use) {
                    return (use.user && use.kind == UseKind::Operand &&
                            members.contains(use.user->value)) ||
                           (member == outer.value && consumer(use));
                }))
                return false;
        }
        return true;
    }

    // Whether nothing between positions `from` and `to` of `block` may write
    // the record that `load` reads. The ends of its slot's lifetime there go
    // to `ends` when given; otherwise they are writes, as the start or end
    // of any lifetime it may read is.
    bool unwritten(const ManagedBlock& block, std::size_t from, std::size_t to,
                   const ManagedValue& load, const AccessAnalysis& analysis,
                   std::vector<ValueId>* ends) const {
        const auto source = analysis.access(load);
        for (auto index = from; index < to; ++index) {
            const auto& value = function_.values[block.values[index].value];
            // A volatile access keeps its place among the record's reads.
            if (value.is_volatile_access) return false;
            if (!value.effect_output || load_kind(value.kind)) continue;
            if (value.kind == ValueKind::LifetimeStart || value.kind == ValueKind::LifetimeEnd) {
                if (!value.slot) continue;
                const bool own = (load.slot && value.slot == load.slot) ||
                    (source && source->address.base == MemoryAddress::Base::Slot &&
                     source->address.id == value.slot->value);
                if (own) {
                    if (!ends || value.kind != ValueKind::LifetimeEnd) return false;
                    ends->push_back(value.id);
                } else if (!source || analysis.may_touch(*value.slot, *source)) {
                    return false;
                }
                continue;
            }
            if (store_kind(value.kind)) {
                const auto written = analysis.access(value);
                if (!source || !written || analysis.may_alias(*source, *written)) return false;
                continue;
            }
            // No callee reaches a slot whose address no pointer holds, but
            // a call may deliver its result there.
            if (value.kind == ValueKind::Call && load.slot && value.slot == load.slot) return false;
            if (value.kind == ValueKind::Call && source &&
                source->address.base == MemoryAddress::Base::Slot && !source->address.addressed)
                continue;
            return false;
        }
        return true;
    }

    // Adds `value` to be placed before `anchor`.
    ValueId add_before(ManagedValue value, ValueId anchor) {
        value.id = ValueId{static_cast<std::uint32_t>(function_.values.size())};
        function_.values.push_back(std::move(value));
        inserted_[anchor.value].push_back(function_.values.back().id);
        return function_.values.back().id;
    }

    ManagedValue slot_address_value(SlotId slot) {
        auto& object = function_.slots[slot.value];
        object.address_taken = true;
        ManagedValue address;
        address.kind = ValueKind::SlotAddress;
        address.type = module_.pointer_to(object.type);
        address.slot = slot;
        return address;
    }

    ValueId slot_address(SlotId slot, ValueId anchor) {
        auto address = slot_address_value(slot);
        address.location = function_.values[anchor.value].location;
        address.inline_site = function_.values[anchor.value].inline_site;
        return add_before(std::move(address), anchor);
    }

    // The address of the record that `load` reads, placed before it.
    ValueId address_of(ValueId load_id) {
        if (const auto found = addresses_.find(load_id.value); found != addresses_.end())
            return found->second;
        const auto load = function_.values[load_id.value];
        ValueId result;
        if (load.kind == ValueKind::PointerLoad) {
            result = load.operands[0];
        } else if (load.kind == ValueKind::Load) {
            result = slot_address(*load.slot, load_id);
        } else {
            ManagedValue address;
            address.location = load.location;
            address.inline_site = load.inline_site;
            if (load.kind == ValueKind::GlobalLoad) {
                address.kind = ValueKind::GlobalAddress;
                address.type = module_.pointer_to(module_.object(*load.object).type);
                address.object = load.object;
            } else {
                address.kind = ValueKind::IndexedAddress;
                address.type = function_.values[load.operands[0].value].type;
                address.operands = load.operands;
            }
            result = add_before(std::move(address), load_id);
        }
        addresses_.emplace(load_id.value, result);
        return result;
    }

    void remove(const Chain& chain) {
        removed_.insert(chain.load.value);
        for (const auto cast : chain.casts) removed_.insert(cast.value);
    }

    // `T x = f();` and `x = f();` into a local that nothing else can reach:
    // the call delivers its record into the slot, so that a hidden result
    // pointer addresses the slot itself. `return f();` is planned for the
    // result object.
    void deliver_results(const UseLists& uses, const AccessAnalysis& analysis,
                         const GroupEffects* effects) {
        std::optional<AccessAnalysis> captures;
        for (const auto& block : function_.blocks) {
            for (std::size_t position = 0; position < block.values.size(); ++position) {
                const auto id = block.values[position];
                const auto& call = function_.values[id.value];
                if (!placeable(call) || call.slot || !copied_record(module_, call.type)) continue;
                const auto& list = uses.uses(id);
                if (list.size() != 1) continue;
                const auto& use = list.front();
                if (use.kind == UseKind::Terminator) {
                    if (block.terminator.kind != TerminatorKind::Return ||
                        use.block != block.id ||
                        !same_record(call.type, function_.result_type) ||
                        !std::all_of(block.values.begin() + static_cast<std::ptrdiff_t>(position) + 1,
                                     block.values.end(), [&](ValueId later) {
                                         return function_.values[later.value].kind ==
                                                ValueKind::LifetimeEnd;
                                     }))
                        continue;
                    result_calls_.push_back(id);
                    continue;
                }
                if (returns_twice_ || !use.user || use.kind != UseKind::Operand || use.index != 0)
                    continue;
                const auto& store = function_.values[use.user->value];
                if (store.kind != ValueKind::Store || store.is_volatile_access ||
                    store.effect_input != call.effect_output)
                    continue;
                const auto& slot = function_.slots[store.slot->value];
                if (slot.is_volatile || slot.physical_location || slot.live_on_return ||
                    !same_record(slot.type, call.type))
                    continue;
                if (analysis.addressed(slot.id)) {
                    // A later borrow need not expose the destination to
                    // the producer. Check all arguments, even read-only
                    // ones, and captures reaching this trip of the loop.
                    if (!effects || slot.source_parameter || slot.result || slot.provides_storage ||
                        slot.rounded_alignment || slot.variadic_binding || !function_.labels.empty() ||
                        store.partial_update_read || store.copy_out_read) continue;
                    if (!captures) captures.emplace(function_, module_, target_, effects);
                    const auto access = captures->access(store);
                    if (!access || captures->call_may_reach(call, *access)) continue;
                }
                function_.values[id.value].slot = slot.id;
                removed_.insert(store.id.value);
                changed_ = true;
            }
        }
    }

    // A record argument that a load produces only for the call, with
    // nothing writing its source between them, is read at the call.
    void read_arguments(const UseLists& uses, const AccessAnalysis& analysis) {
        for (const auto& block : function_.blocks) {
            for (std::size_t position = 0; position < block.values.size(); ++position) {
                const auto id = block.values[position];
                if (!placeable(function_.values[id.value])) continue;
                const auto signature = *hir::call_signature(
                    module_, function_.values[id.value].callee,
                    function_.values[id.value].call_signature);
                for (std::size_t index = 0; index < signature.parameters.size() &&
                                            index < function_.values[id.value].call_arguments.size();
                     ++index) {
                    const auto argument = function_.values[id.value].call_arguments[index];
                    if (!argument.value || argument.in_memory || argument.native_piece_count ||
                        signature.parameters[index].mode != ParameterMode::In ||
                        !copied_record(module_, argument.type) ||
                        (reads_ && !reads_(function_.values[id.value], index)))
                        continue;
                    const auto found = chain(*argument.value);
                    // A load that several arguments pass stays their value.
                    const auto& arguments = function_.values[id.value].call_arguments;
                    if (!found || std::count_if(arguments.begin(), arguments.end(), [&](const auto& each) {
                            return each.value == argument.value;
                        }) > 1) continue;
                    const auto load = function_.values[found->load.value];
                    const auto at = *positions_[found->load.value];
                    // An argument cannot be read in place from the
                    // result slot, including through a borrowed pointer.
                    if (const auto dest = function_.values[id.value].slot) {
                        if (load.slot == dest) continue;
                        if (analysis.addressed(*dest)) {
                            const auto access = analysis.access(load);
                            if (!access || analysis.may_touch(*dest, *access)) continue;
                        }
                    }
                    if (at.block != block.id || at.index >= position ||
                        !consumed_by(*found, uses, [&](const ValueUse& use) {
                            return use.user == id;
                        }) ||
                        !unwritten(block, at.index + 1, position, load, analysis, nullptr))
                        continue;
                    const auto address = address_of(found->load);
                    auto& call = function_.values[id.value];
                    auto& updated = call.call_arguments[index];
                    updated.value = address;
                    updated.in_memory = true;
                    updated.memory_alignment =
                        access_alignment(function_, module_, target_, load, load.type);
                    std::vector<ValueId> operands;
                    if (call.call_signature) operands.push_back(call.operands.front());
                    std::size_t first = call.call_signature ? 1U : 0U;
                    for (const auto& each : call.call_arguments) {
                        if (!each.value) continue;
                        if (each.native_piece_count) {
                            const auto begin = call.operands.begin() + static_cast<std::ptrdiff_t>(first);
                            operands.insert(operands.end(), begin,
                                            begin + static_cast<std::ptrdiff_t>(each.native_piece_count));
                        }
                        else operands.push_back(*each.value);
                        first += std::max(1U, each.native_piece_count);
                    }
                    call.operands = std::move(operands);
                    remove(*found);
                    changed_ = true;
                }
            }
        }
    }

    // A returned record that a load produces only for the return, with
    // nothing writing its source between them, is read by the return.
    void read_returns(const UseLists& uses, const AccessAnalysis& analysis) {
        if (!copied_record(module_, function_.result_type)) return;
        for (auto& block : function_.blocks) {
            if (block.terminator.kind != TerminatorKind::Return || !block.terminator.value ||
                block.terminator.in_memory)
                continue;
            const auto found = chain(*block.terminator.value);
            if (!found) continue;
            const auto load = function_.values[found->load.value];
            const auto at = *positions_[found->load.value];
            std::vector<ValueId> ends;
            if (at.block != block.id ||
                !consumed_by(*found, uses, [&](const ValueUse& use) {
                    return use.kind == UseKind::Terminator && use.block == block.id;
                }) ||
                !unwritten(block, at.index + 1, block.values.size(), load, analysis, &ends))
                continue;
            block.terminator.value = address_of(found->load);
            block.terminator.in_memory = true;
            block.terminator.memory_alignment =
                access_alignment(function_, module_, target_, load, load.type);
            remove(*found);
            for (const auto end : ends) removed_.insert(end.value);
            changed_ = true;
        }
    }

    // A slot that every return reads, which nothing else can reach, is the
    // result object itself; a call whose result is returned delivers it
    // there.
    void place_result(const AccessAnalysis& analysis) {
        if (!copied_record(module_, function_.result_type)) return;
        const auto returned_call = [&](const ManagedBlock& block) {
            return block.terminator.value &&
                   std::find(result_calls_.begin(), result_calls_.end(), *block.terminator.value) !=
                       result_calls_.end();
        };
        std::optional<SlotId> object;
        bool every = true;
        for (const auto& block : function_.blocks) {
            if (block.terminator.kind != TerminatorKind::Return || returned_call(block)) continue;
            const auto* address = block.terminator.in_memory
                ? &function_.values[block.terminator.value->value] : nullptr;
            if (!address || address->kind != ValueKind::SlotAddress ||
                (object && *object != *address->slot)) {
                every = false;
                break;
            }
            object = address->slot;
        }
        if (every && object && result_object(*object, analysis)) {
            make_result(*object, analysis);
        } else if (!result_calls_.empty()) {
            const SlotId slot{static_cast<std::uint32_t>(function_.slots.size())};
            ManagedSlot result;
            result.id = slot;
            result.location = function_.location;
            result.type = function_.result_type;
            result.name = "$result";
            result.result = true;
            function_.slots.push_back(std::move(result));
            object = slot;
        } else {
            return;
        }
        for (const auto id : result_calls_) {
            function_.values[id.value].slot = *object;
            auto& block = function_.blocks[positions_[id.value]->block.value];
            block.terminator.value = slot_address(*object, block.values.back());
            block.terminator.in_memory = true;
            block.terminator.memory_alignment = 0;
            // The address follows the call and its lifetime ends.
            auto& placed = inserted_[block.values.back().value];
            after_.insert(placed.back().value);
        }
        changed_ = true;
    }

    // Whether `slot` can be the function's result object: a local of the
    // result's type that nothing else can reach, which no call takes as an
    // output channel, and from which no call that delivers into the result
    // object reads an argument.
    bool result_object(SlotId slot, const AccessAnalysis& analysis) const {
        const auto& object = function_.slots[slot.value];
        if (object.source_parameter || object.type != function_.result_type || object.is_volatile ||
            object.physical_location || object.live_on_return || analysis.addressed(slot))
            return false;
        for (const auto& value : function_.values) {
            if (value.kind != ValueKind::Call) continue;
            const bool delivers =
                std::find(result_calls_.begin(), result_calls_.end(), value.id) != result_calls_.end();
            for (const auto& argument : value.call_arguments) {
                if (argument.cell == slot) return false;
                if (delivers && argument.in_memory && argument.value &&
                    function_.values[argument.value->value].kind == ValueKind::SlotAddress &&
                    function_.values[argument.value->value].slot == slot)
                    return false;
            }
        }
        return true;
    }

    // Makes `slot` the result object, which only its address reaches: its
    // loads and stores go through the address, its lifetime spans the
    // function, and no access relies on more alignment than the result
    // type's own, which is all that a caller's result memory has.
    void make_result(SlotId slot, const AccessAnalysis& analysis) {
        function_.slots[slot.value].result = true;
        const auto guaranteed = natural_alignment_of(module_, function_.result_type, target_);
        const auto count = positions_.size();
        std::optional<ValueId> entry_address;
        for (std::size_t index = 0; index < count; ++index) {
            const ValueId id{static_cast<std::uint32_t>(index)};
            if (removed_.contains(id.value) || !placed(id)) continue;
            const auto access = analysis.access(function_.values[index]);
            if (function_.values[index].slot == slot) {
                const auto kind = function_.values[index].kind;
                if (kind == ValueKind::LifetimeStart || kind == ValueKind::LifetimeEnd) {
                    removed_.insert(id.value);
                    continue;
                }
                if (kind != ValueKind::Load && kind != ValueKind::Store) continue;
                if (!entry_address) {
                    auto address = slot_address_value(slot);
                    address.location = function_.location;
                    address.id = ValueId{static_cast<std::uint32_t>(function_.values.size())};
                    function_.values.push_back(std::move(address));
                    entry_address = function_.values.back().id;
                    entry_added_.push_back(*entry_address);
                }
                auto& value = function_.values[index];
                value.operands.insert(value.operands.begin(), *entry_address);
                value.kind = value.kind == ValueKind::Load ? ValueKind::PointerLoad
                                                           : ValueKind::PointerStore;
                value.slot.reset();
                value.memory_alignment = 0;
                continue;
            }
            auto& value = function_.values[index];
            if (!access || access->address.base != MemoryAddress::Base::Slot ||
                access->address.id != slot.value)
                continue;
            if (value.kind != ValueKind::PointerLoad && value.kind != ValueKind::PointerStore &&
                value.kind != ValueKind::IndexedLoad)
                continue;
            auto proven = aligned_at(guaranteed, static_cast<std::uint64_t>(access->address.offset));
            if (access->address.index) proven = aligned_at(proven, access->address.scale);
            const auto type = value.kind == ValueKind::PointerStore
                ? function_.values[value.operands[1].value].type : value.type;
            const auto required = value.memory_alignment != 0
                ? value.memory_alignment : natural_alignment_of(module_, type, target_);
            if (required > proven) value.memory_alignment = proven;
        }
        // Arguments and returns that read the slot.
        const auto reads = [&](std::optional<ValueId> address) {
            return address && function_.values[address->value].kind == ValueKind::SlotAddress &&
                   function_.values[address->value].slot == slot;
        };
        for (auto& value : function_.values) {
            for (auto& argument : value.call_arguments) {
                if (argument.in_memory && reads(argument.value))
                    argument.memory_alignment = std::min(argument.memory_alignment, guaranteed);
            }
        }
        for (auto& block : function_.blocks) {
            if (block.terminator.in_memory && reads(block.terminator.value))
                block.terminator.memory_alignment = std::min(
                    block.terminator.memory_alignment == 0 ? guaranteed
                                                           : block.terminator.memory_alignment,
                    guaranteed);
        }
    }

    // Places the added values and removes the replaced ones.
    void finish() {
        for (auto& block : function_.blocks) {
            std::vector<ValueId> values;
            values.reserve(block.values.size() + entry_added_.size());
            auto leading = block.values.begin();
            if (block.id == function_.entry) {
                // After the parameters.
                while (leading != block.values.end() &&
                       function_.values[leading->value].kind == ValueKind::Parameter)
                    values.push_back(*leading++);
                values.insert(values.end(), entry_added_.begin(), entry_added_.end());
            }
            for (auto item = leading; item != block.values.end(); ++item) {
                const auto id = *item;
                const auto found = inserted_.find(id.value);
                if (found != inserted_.end()) {
                    for (const auto added : found->second)
                        if (!after_.contains(added.value)) values.push_back(added);
                }
                values.push_back(id);
                if (found != inserted_.end()) {
                    for (const auto added : found->second)
                        if (after_.contains(added.value)) values.push_back(added);
                }
            }
            block.values = std::move(values);
        }
        remove_effectful_values(function_, removed_);
    }

    ManagedFunction& function_;
    hir::Module& module_;
    const TargetInfo& target_;
    const RecordArgumentFilter& reads_;
    bool parameters_only_{};
    std::vector<std::optional<Position>> positions_;
    bool returns_twice_{};
    bool changed_{};
    std::vector<ValueId> result_calls_;
    std::unordered_map<std::uint32_t, ValueId> addresses_;
    std::unordered_map<std::uint32_t, std::vector<ValueId>> inserted_;
    std::unordered_set<std::uint32_t> after_;
    std::vector<ValueId> entry_added_;
    std::unordered_set<std::uint32_t> removed_;
};

} // namespace

bool expand_memory_intrinsics(ManagedFunction& function, hir::Module& module,
                              const Subtarget& subtarget, const CompilerOptions& options,
                              MemoryExpansion mode, std::span<const sample::BlockCount> counts) {
    return AggregateCopyExpansion(function, module, subtarget, options, mode).run_memory(counts);
}

bool joins_records(const ManagedFunction& function, const hir::Module& module) {
    const auto& entity = module.function(function.source);
    if (entity.naked || entity.returns_twice()) return false;
    bool found = false;
    for (const auto& value : function.values) {
        if (value.kind == ValueKind::Call && value.callee && module.function(*value.callee).returns_twice())
            return false;
        if (value.kind == ValueKind::Phi && copied_record(module, value.type)) found = true;
    }
    return found;
}

bool copy_records_by_units(ManagedFunction& function, const ManagedModule& managed, hir::Module& module,
                           const Subtarget& subtarget, const CompilerOptions& options) {
    return AggregateCopyExpansion(function, module, subtarget, options).run(managed);
}

bool prepare_record_arguments(ManagedFunction& function, hir::Module& module,
                              const Subtarget& subtarget, const CompilerOptions& options,
                              const RecordCallLayout& classify) {
    if (!options.tree_sra || !options.register_allocation ||
        std::ranges::none_of(function.values, [](const auto& call) {
            return std::ranges::any_of(call.call_arguments, &CallArgument::in_memory);
        })) return false;
    return AggregateCopyExpansion(function, module, subtarget, options).prepare_arguments(classify);
}

bool split_record_arguments(ManagedFunction& function, hir::Module& module,
                            const Subtarget& subtarget, const RecordArgumentPieces& pieces,
                            bool split_memory_loads) {
    const auto& target = subtarget.target();
    const auto& entity = module.function(function.source);
    if (entity.naked || hir::manual_interface(entity) || !function.labels.empty()) return false;
    const AccessAnalysis analysis(function, module, target);
    const UseLists uses(function);
    const auto original_size = function.values.size();
    std::vector<bool> volatile_storage(function.slots.size());
    for (const auto& value : function.values) {
        if (!value.is_volatile_access) continue;
        auto access = value;
        access.is_volatile_access = false;
        const auto memory = analysis.access(access);
        if (memory && memory->address.base == MemoryAddress::Base::Slot)
            volatile_storage[memory->address.id] = true;
    }
    std::unordered_map<std::uint32_t, std::vector<ValueId>> before;
    std::unordered_set<std::uint32_t> removed;
    bool changed = false;
    const auto unsigned_type = [&](unsigned bytes) {
        return *module.builtin(bytes == 1 ? BuiltinType::U8 : bytes == 2 ? BuiltinType::U16
            : bytes == 4 ? BuiltinType::U32 : BuiltinType::U64);
    };
    std::unordered_set<std::uint32_t> scalar_reads;
    std::vector<bool> scalar_slots(function.slots.size());
    // First find the record reads that can disappear. The remaining accesses
    // must all permit scalar replacement before any argument is split.
    for (const bool assemble : {false, true}) {
        if (!assemble && split_memory_loads) continue;
        for (std::size_t call_id = 0; call_id < original_size; ++call_id) {
            const auto call = function.values[call_id];
            if (call.kind != ValueKind::Call || call.must_tail ||
                std::any_of(call.call_arguments.begin(), call.call_arguments.end(),
                    [](const CallArgument& argument) { return argument.native_piece_count != 0; })) continue;
            const auto signature = hir::call_signature(module, call.callee, call.call_signature);
            if (!signature || hir::manual_interface(*signature) ||
                (call.callee && module.function(*call.callee).naked)) continue;
            std::vector<ValueId> operands;
            if (call.call_signature) operands.push_back(call.operands.front());
            for (std::size_t index = 0; index < call.call_arguments.size(); ++index) {
                const auto argument = call.call_arguments[index];
                std::vector<ValueId> carriers;
                if (argument.value && !argument.in_memory && !argument.native_piece_count &&
                    std::count_if(call.call_arguments.begin(), call.call_arguments.end(),
                        [&](const CallArgument& other) { return other.value == argument.value; }) == 1 &&
                    copied_record(module, argument.type) &&
                    (index >= signature->parameters.size() ||
                     signature->parameters[index].mode == ParameterMode::In)) {
                    auto id = *argument.value;
                    std::vector<ValueId> chain;
                    bool sole_use = true;
                    for (;;) {
                        // A second argument may use the same load without
                        // the qualifier cast. Only the outermost value may
                        // reach the call directly.
                        const auto user = chain.empty() ? call.id : chain.back();
                        chain.push_back(id);
                        for (const auto& use : uses.uses(id))
                            sole_use &= use.user == user;
                        const auto& value = function.values[id.value];
                        if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret ||
                            value.operands.size() != 1 ||
                            module.type(function.values[value.operands[0].value].type).record !=
                                module.type(argument.type).record) break;
                        id = value.operands.front();
                    }
                    const auto load = function.values[id.value];
                    const auto access = load_kind(load.kind) ? analysis.access(load) : std::nullopt;
                    const auto layout = pieces(call, index);
                    const auto* slot = access && access->address.base == MemoryAddress::Base::Slot
                        ? &function.slots[access->address.id] : nullptr;
                    const bool local = slot && !slot->source_parameter && !slot->result &&
                        !slot->is_volatile && !volatile_storage[slot->id.value] &&
                        !slot->physical_location && !slot->live_on_return &&
                        !analysis.addressed(slot->id) && !access->address.index &&
                        access->address.offset >= 0;
                    const bool split_load = split_memory_loads && load_kind(load.kind) &&
                        (!slot || !slot->physical_location);
                    if (sole_use && !removed.contains(id.value) && !load.is_volatile_access &&
                        !layout.empty() && (split_load || (local && (!assemble || scalar_slots[slot->id.value])))) {
                        if (!assemble) {
                            scalar_reads.insert(id.value);
                            continue;
                        }
                        auto& inserted = before[id.value];
                        const auto add = [&](ManagedValue value) {
                            value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                            value.location = load.location;
                            value.inline_site = load.inline_site;
                            inserted.push_back(value.id);
                            function.values.push_back(std::move(value));
                            return function.values.back().id;
                        };
                        const auto constant = [&](hir::TypeId type, std::uint64_t bits) {
                            ManagedValue value;
                            value.kind = ValueKind::ConstantInteger;
                            value.type = type;
                            value.integer = bits;
                            return add(std::move(value));
                        };
                        const auto binary = [&](BinaryOperation operation, hir::TypeId type,
                                                ValueId left, ValueId right) {
                            ManagedValue value;
                            value.kind = ValueKind::Binary;
                            value.type = type;
                            value.binary = operation;
                            value.operands = {left, right};
                            return add(std::move(value));
                        };
                        auto offset_in_object = std::uint64_t{0};
                        auto alignment = access_alignment(function, module, target, load, load.type);
                        ValueId object;
                        if (!split_load || load.kind == ValueKind::Load) {
                            auto& storage = function.slots[(split_load ? *load.slot : slot->id).value];
                            ManagedValue base;
                            base.kind = ValueKind::SlotAddress;
                            base.type = module.pointer_to(storage.type);
                            base.slot = storage.id;
                            storage.address_taken = true;
                            alignment = storage.minimum_alignment;
                            if (!split_load) offset_in_object = static_cast<std::uint64_t>(access->address.offset);
                            object = add(std::move(base));
                        } else if (load.kind == ValueKind::PointerLoad) {
                            object = load.operands.front();
                        } else {
                            ManagedValue base;
                            if (load.kind == ValueKind::GlobalLoad) {
                                base.kind = ValueKind::GlobalAddress;
                                base.type = module.pointer_to(module.object(*load.object).type);
                                base.object = load.object;
                            } else {
                                base.kind = ValueKind::IndexedAddress;
                                base.type = function.values[load.operands.front().value].type;
                                base.operands = load.operands;
                            }
                            object = add(std::move(base));
                        }
                        ManagedValue bytes_pointer;
                        bytes_pointer.kind = ValueKind::Cast;
                        bytes_pointer.cast = CastOperation::Reinterpret;
                        bytes_pointer.type = module.pointer_to(unsigned_type(1));
                        bytes_pointer.operands = {object};
                        const auto address = add(std::move(bytes_pointer));
                        for (const auto& piece : layout) {
                            const auto carrier_bytes = piece.carrier_bits / 8U;
                            const auto type = unsigned_type(std::bit_ceil(carrier_bytes));
                            const auto bytes = piece.value_bits / 8U;
                            std::optional<ValueId> assembled;
                            for (unsigned at = 0; at < bytes;) {
                                const auto width = std::bit_floor(bytes - at);
                                const auto offset = offset_in_object + piece.value_bit_offset / 8U + at;
                                auto pointer = address;
                                if (offset != 0) {
                                    ManagedValue indexed;
                                    indexed.kind = ValueKind::IndexedAddress;
                                    indexed.type = module.pointer_to(unsigned_type(1));
                                    indexed.operands = {address, constant(*module.builtin(BuiltinType::Uptr), offset)};
                                    pointer = add(std::move(indexed));
                                }
                                ManagedValue cast;
                                cast.kind = ValueKind::Cast;
                                cast.cast = CastOperation::Reinterpret;
                                cast.type = module.pointer_to(unsigned_type(width));
                                cast.operands = {pointer};
                                pointer = add(std::move(cast));
                                ManagedValue unit;
                                unit.kind = ValueKind::PointerLoad;
                                unit.type = unsigned_type(width);
                                unit.operands = {pointer};
                                unit.memory_alignment = aligned_at(alignment, offset);
                                auto part = add(std::move(unit));
                                if (width != std::bit_ceil(carrier_bytes)) {
                                    ManagedValue extend;
                                    extend.kind = ValueKind::Cast;
                                    extend.cast = CastOperation::ZeroExtend;
                                    extend.type = type;
                                    extend.operands = {part};
                                    part = add(std::move(extend));
                                }
                                const auto shift = (target.data_layout.byte_order == ByteOrder::Big
                                    ? carrier_bytes - at - width : at) * 8U;
                                if (shift != 0)
                                    part = binary(BinaryOperation::ShiftLeft, type, part, constant(type, shift));
                                assembled = assembled ? binary(BinaryOperation::BitOr, type, *assembled, part) : part;
                                at += width;
                            }
                            carriers.push_back(*assembled);
                        }
                        for (const auto member : chain) removed.insert(member.value);
                        auto& updated = function.values[call_id].call_arguments[index];
                        updated.value = carriers.front();
                        updated.native_piece_count = static_cast<unsigned>(carriers.size());
                        changed = true;
                    }
                }
                if (!carriers.empty()) operands.insert(operands.end(), carriers.begin(), carriers.end());
                else if (argument.value) operands.push_back(*argument.value);
            }
            if (assemble) function.values[call_id].operands = std::move(operands);
        }
        if (assemble) continue;
        for (const auto& slot : function.slots)
            scalar_slots[slot.id.value] = local_scalar_record(module, slot, analysis) &&
                !volatile_storage[slot.id.value];
        for (const auto& value : function.values) {
            if (value.slot && value.kind != ValueKind::SlotAddress &&
                value.kind != ValueKind::LifetimeStart && value.kind != ValueKind::LifetimeEnd &&
                value.kind != ValueKind::Load && value.kind != ValueKind::Store)
                scalar_slots[value.slot->value] = false;
            if (!load_kind(value.kind) && !store_kind(value.kind)) continue;
            const auto address = value.slot
                ? MemoryAddress{MemoryAddress::Base::Slot, value.slot->value, std::nullopt, 0, 0}
                : !value.operands.empty() ? analysis.decompose(value.operands[0]) : MemoryAddress{};
            if (address.base != MemoryAddress::Base::Slot || !scalar_slots[address.id]) continue;
            const auto memory = analysis.access(value);
            const auto size = module.record(*module.type(function.slots[address.id].type).record).size;
            if (scalar_reads.contains(value.id.value) && memory && !memory->address.index &&
                memory->address.offset >= 0 &&
                static_cast<std::uint64_t>(memory->address.offset) + memory->size <= size) continue;
            const auto type = store_kind(value.kind)
                ? function.values[value.operands[stored_operand(value)].value].type : value.type;
            if (!scalar_record_access(function, value, module, type, memory, size)) scalar_slots[address.id] = false;
        }
    }
    if (!changed) return false;
    for (auto& block : function.blocks) {
        std::vector<ValueId> values;
        for (const auto id : block.values) {
            if (const auto found = before.find(id.value); found != before.end())
                values.insert(values.end(), found->second.begin(), found->second.end());
            if (!removed.contains(id.value)) values.push_back(id);
        }
        block.values = std::move(values);
    }
    chain_effects(function);
    remove_effectful_values(function, removed);
    return true;
}

namespace {

hir::TypeId unsigned_cell_type(const hir::Module& module, unsigned bytes) {
    return *module.builtin(bytes == 1 ? BuiltinType::U8 : bytes == 2 ? BuiltinType::U16
        : bytes == 4 ? BuiltinType::U32 : BuiltinType::U64);
}

struct RecordReturnRead {
    BlockId block;
    SlotId slot;
    std::uint64_t offset;
    std::vector<ValueId> conversions;
};

struct RecordCallWrite {
    ValueId call;
    SlotId slot;
    std::vector<ValueId> conversions;
    std::vector<RecordRegisterPiece> pieces;
};

std::unordered_map<std::uint32_t, RecordCallWrite> record_call_writes(
    const ManagedFunction& function, const hir::Module& module, const AccessAnalysis& analysis,
    const RecordCallPieces& classify) {
    const UseLists uses(function);
    std::unordered_map<std::uint32_t, RecordCallWrite> writes;
    for (const auto& call : function.values) {
        if (call.kind != ValueKind::Call || call.must_tail || call.slot ||
            call.register_record_result() || !copied_record(module, call.type)) continue;
        const auto signature = hir::call_signature(module, call.callee, call.call_signature);
        if (!signature || hir::manual_interface(*signature) ||
            (call.callee && module.function(*call.callee).naked)) continue;
        auto id = call.id;
        std::vector<ValueId> conversions;
        for (;;) {
            const auto users = uses.uses(id);
            if (users.size() != 1 || users.front().kind != UseKind::Operand ||
                !users.front().user) break;
            const auto& value = function.values[users.front().user->value];
            if (value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
                module.type(value.type).record == module.type(call.type).record) {
                id = value.id;
                conversions.push_back(id);
                continue;
            }
            if (value.kind != ValueKind::Store || !value.slot || value.is_volatile_access) break;
            const auto& slot = function.slots[value.slot->value];
            if (!local_scalar_record(module, slot, analysis) ||
                module.type(slot.type).record != module.type(call.type).record) break;
            auto pieces = classify(call);
            if (!pieces.empty())
                writes.emplace(value.id.value, RecordCallWrite{
                    call.id, slot.id, std::move(conversions), std::move(pieces)});
            break;
        }
    }
    return writes;
}

// Keep the snapshot at its original read, including when the return follows
// a lifetime end. The load and its qualifier conversions must have sole uses.
std::unordered_map<std::uint32_t, RecordReturnRead> record_return_reads(
    const ManagedFunction& function, const hir::Module& module, const AccessAnalysis& analysis) {
    const UseLists uses(function);
    std::unordered_map<std::uint32_t, RecordReturnRead> reads;
    for (const auto& block : function.blocks) {
        const auto& end = block.terminator;
        if (end.kind != TerminatorKind::Return || !end.value || end.in_memory) continue;
        auto id = *end.value;
        std::vector<ValueId> conversions;
        for (;;) {
            const auto users = uses.uses(id);
            if (users.size() != 1 ||
                (conversions.empty()
                    ? users.front().kind != UseKind::Terminator || users.front().block != block.id
                    : users.front().user != conversions.back())) break;
            const auto& value = function.values[id.value];
            if (value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
                value.operands.size() == 1 &&
                module.type(function.values[value.operands.front().value].type).record ==
                    module.type(function.result_type).record) {
                conversions.push_back(id);
                id = value.operands.front();
                continue;
            }
            if (!load_kind(value.kind) || !copied_record(module, value.type)) break;
            const auto access = analysis.access(value);
            if (!access || access->address.base != MemoryAddress::Base::Slot ||
                access->address.index || access->address.offset < 0) break;
            const auto& slot = function.slots[access->address.id];
            if (!local_scalar_record(module, slot, analysis)) break;
            const auto offset = static_cast<std::uint64_t>(access->address.offset);
            if (offset + access->size > module.record(*module.type(slot.type).record).size) break;
            reads.emplace(id.value, RecordReturnRead{block.id, slot.id, offset, std::move(conversions)});
            break;
        }
    }
    return reads;
}

struct RecordArgumentRead {
    struct Argument {
        ValueId call;
        std::size_t index;
        std::vector<RecordRegisterPiece> pieces;
    };
    std::optional<SlotId> slot;
    std::uint64_t offset;
    std::unordered_set<std::uint32_t> conversions;
    std::vector<Argument> arguments;
};

std::unordered_map<std::uint32_t, RecordArgumentRead> record_argument_reads(
    const ManagedFunction& function, const hir::Module& module, const AccessAnalysis& analysis,
    const RecordCallArgumentPieces& classify, const RecordCallPieces& results) {
    std::unordered_map<std::uint32_t, RecordArgumentRead> reads;
    for (const auto& call : function.values) {
        if (call.kind != ValueKind::Call || call.must_tail ||
            std::ranges::any_of(call.call_arguments, [](const CallArgument& arg) { return arg.native_piece_count; }))
            continue;
        const auto signature = hir::call_signature(module, call.callee, call.call_signature);
        if (!signature || hir::manual_interface(*signature) ||
            (call.callee && module.function(*call.callee).naked)) continue;
        for (std::size_t index = 0; index < call.call_arguments.size(); ++index) {
            const auto& argument = call.call_arguments[index];
            if (!argument.value || argument.in_memory || !copied_record(module, argument.type) ||
                (index < signature->parameters.size() && signature->parameters[index].mode != ParameterMode::In))
                continue;
            auto id = *argument.value;
            std::vector<std::uint32_t> conversions;
            while (true) {
                const auto& value = function.values[id.value];
                if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret ||
                    value.operands.size() != 1 || module.type(function.values[value.operands.front().value].type).record !=
                        module.type(argument.type).record) break;
                conversions.push_back(id.value);
                id = value.operands.front();
            }
            const auto& load = function.values[id.value];
            RecordArgumentRead candidate{};
            if (load_kind(load.kind)) {
                const auto access = analysis.access(load);
                if (!access || access->address.base != MemoryAddress::Base::Slot || access->address.index ||
                    access->address.offset < 0) continue;
                const auto& slot = function.slots[access->address.id];
                if (!local_scalar_record(module, slot, analysis)) continue;
                candidate.slot = slot.id;
                candidate.offset = static_cast<std::uint64_t>(access->address.offset);
                if (candidate.offset + access->size > module.record(*module.type(slot.type).record).size) continue;
            } else if (load.kind == ValueKind::Call && !load.must_tail && !load.slot && !load.register_record_result()) {
                const auto producer = hir::call_signature(module, load.callee, load.call_signature);
                if (!producer || hir::manual_interface(*producer) ||
                    (load.callee && module.function(*load.callee).naked)) continue;
            } else {
                continue;
            }
            auto pieces = classify(call, index);
            if (pieces.empty() || (!candidate.slot && results(load) != pieces)) continue;
            auto& read = reads.try_emplace(id.value, std::move(candidate)).first->second;
            read.conversions.insert(conversions.begin(), conversions.end());
            read.arguments.push_back({call.id, index, std::move(pieces)});
        }
    }
    if (reads.empty()) return reads;
    const UseLists uses(function);
    std::erase_if(reads, [&](const auto& entry) {
        const auto& [id, read] = entry;
        const auto rewritten = [&](std::uint32_t member) {
            return std::ranges::all_of(uses.uses(ValueId{member}), [&](const ValueUse& use) {
                if (!use.user) return false;
                if (read.conversions.contains(use.user->value)) return true;
                const auto& call = function.values[use.user->value];
                return std::ranges::any_of(read.arguments, [&](const RecordArgumentRead::Argument& arg) {
                    if (arg.call != *use.user) return false;
                    if (use.kind == UseKind::CallArgument) return arg.index == use.index;
                    // A call also lists its value arguments in the ordinary operand array.
                    if (use.kind != UseKind::Operand) return false;
                    std::size_t operand = call.call_signature.has_value();
                    for (std::size_t index = 0; index < arg.index; ++index)
                        operand += call.call_arguments[index].value.has_value();
                    return operand == use.index;
                });
            });
        };
        return !rewritten(id) || !std::ranges::all_of(read.conversions, rewritten);
    });
    return reads;
}

bool scalarize_records(ManagedFunction& function, hir::Module& module, const Subtarget& subtarget,
                       std::span<const RecordRegisterPiece> return_pieces,
                       const RecordCallPieces* call_pieces = nullptr,
                       const RecordCallArgumentPieces* argument_pieces = nullptr) {
    const bool abi = call_pieces || argument_pieces || !return_pieces.empty();
    const bool local_only = !function.labels.empty() && !abi && !allows_local_sra(function, module);
    if (local_only && !allows_slot_phis(function, module)) return false;
    const auto& target = subtarget.target();
    const AccessAnalysis analysis(function, module, target);
    const auto returns = return_pieces.empty()
        ? std::unordered_map<std::uint32_t, RecordReturnRead>{}
        : record_return_reads(function, module, analysis);
    const auto calls = call_pieces
        ? record_call_writes(function, module, analysis, *call_pieces)
        : std::unordered_map<std::uint32_t, RecordCallWrite>{};
    const auto arguments = argument_pieces
        ? record_argument_reads(function, module, analysis, *argument_pieces, *call_pieces)
        : std::unordered_map<std::uint32_t, RecordArgumentRead>{};
    if (abi && returns.empty() && calls.empty() && arguments.empty()) return false;
    const auto original_slots = function.slots.size();
    const auto original_values = function.values.size();
    std::vector<bool> eligible(original_slots);
    if (!abi) {
        for (const auto& slot : function.slots)
            eligible[slot.id.value] = local_scalar_record(module, slot, analysis);
    } else {
        for (const auto& [id, returned] : returns) {
            eligible[returned.slot.value] = true;
        }
        for (const auto& [id, received] : calls) {
            eligible[received.slot.value] = true;
        }
        for (const auto& [id, argument] : arguments) {
            if (argument.slot) eligible[argument.slot->value] = true;
        }
    }
    // A vector that an access or a register piece moves whole keeps one cell.
    // Scalar accesses of its bytes read or replace lanes.
    struct VectorField {
        unsigned bytes{};
        std::optional<hir::TypeId> type;
        std::optional<hir::TypeId> lane;
    };
    std::vector<std::map<std::uint64_t, VectorField>> vectors(original_slots);
    const auto vector_field = [&](SlotId slot, std::uint64_t offset, unsigned bytes) -> VectorField& {
        auto& field = vectors[slot.value][offset];
        if (field.bytes && field.bytes != bytes) eligible[slot.value] = false;
        field.bytes = bytes;
        return field;
    };
    // The first vector that the bytes from `first` to `end` touch.
    const auto touched = [&](SlotId slot, std::uint64_t first, std::uint64_t end) {
        auto& fields = vectors[slot.value];
        auto field = fields.upper_bound(first);
        if (field != fields.begin() && std::prev(field)->first + std::prev(field)->second.bytes > first) --field;
        return field != fields.end() && field->first < end ? field : fields.end();
    };
    struct Words { SlotId slot; std::uint64_t first, end; };
    std::vector<Words> words;
    const auto mark_pieces = [&](SlotId slot, std::uint64_t offset, std::span<const RecordRegisterPiece> pieces) {
        for (const auto& piece : pieces) {
            const auto at = offset + piece.offset;
            if (vector_type(module, piece.type)) (void)vector_field(slot, at, piece.bytes);
            else words.push_back({slot, at, at + piece.bytes});
        }
    };
    for (const auto& [id, returned] : returns) mark_pieces(returned.slot, returned.offset, return_pieces);
    for (const auto& [id, received] : calls) mark_pieces(received.slot, 0, received.pieces);
    for (const auto& [id, sent] : arguments)
        if (sent.slot) for (const auto& use : sent.arguments) mark_pieces(*sent.slot, sent.offset, use.pieces);

    struct Access {
        SlotId slot;
        std::uint64_t offset;
        unsigned bytes;
        hir::TypeId type;
        bool store;
        bool zero;
    };
    std::vector<std::optional<Access>> accesses(original_values);
    std::vector<bool> used(original_slots);
    struct Widths {
        unsigned widest{};
        unsigned narrowest{};
        std::optional<hir::TypeId> floating;
        const RecordRegisterPiece* result{};
    };
    std::vector<std::unordered_map<std::uint64_t, Widths>> widths(original_slots);
    const auto floating_cost = target.cost_model.floating_copy_access;
    for (const auto& value : function.values) {
        if (value.slot && value.kind != ValueKind::SlotAddress &&
            value.kind != ValueKind::LifetimeStart && value.kind != ValueKind::LifetimeEnd &&
            value.kind != ValueKind::Load && value.kind != ValueKind::Store)
            eligible[value.slot->value] = false;
        if (!load_kind(value.kind) && !store_kind(value.kind)) continue;
        auto address = value.slot
            ? MemoryAddress{MemoryAddress::Base::Slot, value.slot->value, std::nullopt, 0, 0}
            : !value.operands.empty() ? analysis.decompose(value.operands[0]) : MemoryAddress{};
        if (address.base != MemoryAddress::Base::Slot || !eligible[address.id]) continue;
        if (returns.contains(value.id.value) || calls.contains(value.id.value) ||
            arguments.contains(value.id.value)) {
            // A register result may travel straight to other calls. Record
            // its natural units even when no field access describes them.
            if (const auto write = calls.find(value.id.value); write != calls.end()) {
                for (const auto& piece : write->second.pieces) {
                    if (!piece.low_padding_bits && std::has_single_bit(piece.bytes) &&
                        piece.bytes <= subtarget.integer_register_bits() / 8U &&
                        hir::natural_size(module, piece.type, target) == piece.bytes)
                        widths[address.id][piece.offset].result = &piece;
                }
            }
            used[address.id] = true;
            continue;
        }
        const auto memory = analysis.access(value);
        const bool store = store_kind(value.kind);
        const auto type = store ? function.values[value.operands[stored_operand(value)].value].type
                                : value.type;
        const auto size = module.record(*module.type(function.slots[address.id].type).record).size;
        const bool vector = vector_field_access(module, type, memory, size);
        if (!vector && !scalar_record_access(function, value, module, type, memory, size)) {
            eligible[address.id] = false;
            continue;
        }
        const Access access{SlotId{address.id}, static_cast<std::uint64_t>(memory->address.offset),
            static_cast<unsigned>(memory->size), type, store,
            store && zero_splat(function, value.operands[stored_operand(value)])};
        accesses[value.id.value] = access;
        used[address.id] = true;
        if (!vector || access.zero) continue;
        auto& field = vector_field(access.slot, access.offset, access.bytes);
        // Registers that hold the record pass the vector on as it is.
        if (abi && field.type && module.type(*field.type).element != module.type(plain_vector(module, type)).element)
            eligible[address.id] = false;
        if (!field.type) field.type = plain_vector(module, type);
        if (!vectors_convert(module, subtarget, type, *field.type)) eligible[address.id] = false;
    }
    for (std::size_t slot = 0; slot < original_slots; ++slot) {
        std::uint64_t end = 0;
        for (const auto& [offset, field] : vectors[slot]) {
            if (offset < end) eligible[slot] = false;
            end = offset + field.bytes;
        }
    }
    for (const auto& word : words)
        if (touched(word.slot, word.first, word.end) != vectors[word.slot.value].end()) eligible[word.slot.value] = false;
    DeclaredVectors declared(function, module, target);
    for (std::size_t id = 0; id < original_values; ++id) {
        auto& access = accesses[id];
        if (!access || !eligible[access->slot.value]) continue;
        auto& fields = vectors[access->slot.value];
        if (access->store && !fields.empty()) {
            // Initializers clear a vector in words where no register is wider.
            const auto& value = function.values[id];
            const auto& word = function.values[value.operands[stored_operand(value)].value];
            access->zero |= word.kind == ValueKind::ConstantInteger && !word.integer && !word.integer_high;
        }
        const auto end = access->offset + access->bytes;
        const auto first = touched(access->slot, access->offset, end);
        for (auto field = first; field != fields.end() && field->first < end; ++field) {
            const auto from = std::max(field->first, access->offset);
            const auto bytes = std::min(field->first + field->second.bytes, end) - from;
            if (bytes == field->second.bytes && (access->zero || vector_type(module, access->type))) continue;
            // What is left moves a lane of the vector.
            const auto lane = access->zero ? unsigned_cell_type(module, static_cast<unsigned>(bytes))
                                           : module.unqualified(access->type);
            const bool moves = std::has_single_bit(bytes) && bytes <= 8 && bytes < field->second.bytes &&
                (access->zero || bytes == access->bytes) &&
                field->second.bytes % bytes == 0 && (from - field->first) % bytes == 0 &&
                (abi || declared.contains(access->slot, field->first, field->second.bytes));
            auto& same = field->second.lane;
            if (!moves || (abi && (access->store || (same && *same != lane)))) eligible[access->slot.value] = false;
            same = lane;
        }
        // A zero fill writes every cell it covers without changing how the
        // field accesses can be represented.
        if (first != fields.end() || (access->zero && (!fields.empty() || (abi && access->bytes ==
                module.record(*module.type(function.slots[access->slot.value].type).record).size)))) continue;
        auto& width = widths[access->slot.value][access->offset];
        width.widest = std::max(width.widest, access->bytes);
        width.narrowest = width.narrowest == 0 ? access->bytes : std::min(width.narrowest, access->bytes);
        if (floating_copy_type(module, access->type) &&
            (abi || (floating_cost && !access->store &&
                floating_cost(subtarget, access->bytes, access->bytes)))) {
            width.floating = *module.builtin(access->bytes == 4 ? BuiltinType::F32 : BuiltinType::F64);
        }
    }
    if (local_only) {
        // A field that lives through the dispatch would join there with every
        // other arm's, and its register would be saved on paths that never
        // touch it. Take the records that each arm forms again. Their bytes
        // are read only after a start of their lifetime or a whole store.
        const auto count = function.blocks.size();
        std::vector<std::vector<bool>> live(count, std::vector<bool>(original_slots));
        const auto enter = [&](const ManagedBlock& block, std::vector<bool>& state) {
            for (auto it = block.values.rbegin(); it != block.values.rend(); ++it) {
                const auto& value = function.values[it->value];
                if (value.kind == ValueKind::LifetimeStart && value.slot) state[value.slot->value] = false;
                const auto& access = accesses[it->value];
                if (!access) continue;
                const auto slot = access->slot.value;
                const auto size = module.record(*module.type(function.slots[slot].type).record).size;
                if (!access->store) state[slot] = true;
                else if (!access->offset && access->bytes == size) state[slot] = false;
            }
        };
        std::vector<std::uint32_t> work;
        std::vector<bool> pending(count, true);
        for (std::uint32_t id = 0; id < count; ++id) work.push_back(id);
        while (!work.empty()) {
            const auto id = work.back();
            work.pop_back();
            pending[id] = false;
            const auto& block = function.blocks[id];
            std::vector<bool> state(original_slots);
            for (const auto next : block.terminator.successors)
                for (std::size_t slot = 0; slot < original_slots; ++slot)
                    if (live[next.value][slot]) state[slot] = true;
            enter(block, state);
            if (state == live[id]) continue;
            live[id] = std::move(state);
            for (const auto pred : block.predecessors)
                if (!pending[pred.value]) {
                    pending[pred.value] = true;
                    work.push_back(pred.value);
                }
        }
        for (const auto& label : function.labels)
            for (std::size_t slot = 0; slot < original_slots; ++slot)
                if (live[label.block.value][slot]) eligible[slot] = false;
    }
    for (std::size_t index = 0; index < original_slots; ++index) {
        eligible[index] = eligible[index] && used[index];
        if (abi)
            for (const auto& [offset, field] : vectors[index])
                if (field.type && field.lane && *module.type(*field.type).element != *field.lane) eligible[index] = false;
    }
    if (std::none_of(eligible.begin(), eligible.end(), [](bool x) { return x; }) &&
        std::ranges::none_of(arguments, [](const auto& item) { return !item.second.slot; })) return false;

    struct Cell { SlotId slot; std::uint64_t offset; unsigned bytes; bool floating; bool vector{}; };
    std::vector<std::vector<Cell>> cells(original_slots);
    std::vector<SlotId> vector_cells;
    std::unordered_map<std::uint32_t, DebugVariableId> variables;
    for (std::uint32_t id = 0; id < function.debug_variables.size(); ++id) {
        const auto slot = function.debug_variables[id].slot;
        if (slot) variables.emplace(slot->value, DebugVariableId{id});
    }
    const auto unsigned_type = [&](unsigned bytes) { return unsigned_cell_type(module, bytes); };
    for (std::size_t index = 0; index < original_slots; ++index) {
        if (!eligible[index]) continue;
        const auto source = function.slots[index];
        const auto size = module.record(*module.type(source.type).record).size;
        std::vector<std::pair<std::uint64_t, Widths>> extents(
            widths[index].begin(), widths[index].end());
        std::sort(extents.begin(), extents.end(), [](const auto& left, const auto& right) {
            return left.first < right.first;
        });
        std::size_t next_extent = 0;
        std::uint64_t covered = 0;
        auto vector = vectors[index].begin();
        for (std::uint64_t offset = 0; offset < size;) {
            if (vector != vectors[index].end() && vector->first == offset) {
                const auto& field = (vector++)->second;
                const auto lane = field.lane.value_or(unsigned_type(8));
                ManagedSlot cell;
                cell.id = SlotId{static_cast<std::uint32_t>(function.slots.size())};
                cell.location = source.location;
                cell.type = field.type ? *field.type : module.vector_of(lane, static_cast<std::uint32_t>(
                    field.bytes / hir::natural_size(module, lane, target).value()));
                vector_cells.push_back(cell.id);
                cells[index].push_back({cell.id, offset, field.bytes, false, true});
                if (const auto variable = variables.find(static_cast<std::uint32_t>(index)); variable != variables.end())
                    add_debug_fragment(function, variable->second, cell.type, offset, field.bytes, cell.id);
                function.slots.push_back(std::move(cell));
                offset += field.bytes;
                continue;
            }
            // Keep the units the accesses already move. Combining narrower
            // units would add packing and unpacking around every copy.
            const auto* whole = covered <= offset && next_extent < extents.size() &&
                extents[next_extent].first == offset ? &extents[next_extent].second : nullptr;
            while (next_extent < extents.size() && extents[next_extent].first <= offset) {
                const auto& [start, widths_at_start] = extents[next_extent++];
                covered = std::max(covered, start + widths_at_start.widest);
            }
            // Only fill an otherwise bytewise gap. Never combine a
            // narrower field with a neighbour or reach into the next one.
            if (whole && !whole->widest && whole->result &&
                (next_extent == extents.size() ||
                 extents[next_extent].first >= offset + whole->result->bytes)) {
                auto& extent = extents[next_extent - 1].second;
                extent.widest = extent.narrowest = whole->result->bytes;
                if (floating_copy_type(module, whole->result->type)) extent.floating = whole->result->type;
                covered = offset + extent.widest;
            }
            const auto width = covered > offset ? covered - offset : 1U;
            const auto bytes = static_cast<unsigned>(std::bit_floor(std::min<std::uint64_t>(
                size - offset, std::min<std::uint64_t>(width, subtarget.integer_register_bits() / 8U))));
            ManagedSlot cell;
            cell.id = SlotId{static_cast<std::uint32_t>(function.slots.size())};
            cell.location = source.location;
            // An FPR cell must be read or written whole by every access.
            const bool floating = whole && whole->floating && whole->narrowest == bytes &&
                whole->widest == bytes && (next_extent == extents.size() ||
                                           extents[next_extent].first >= offset + bytes);
            cell.type = floating ? *whole->floating : unsigned_type(bytes);
            cells[index].push_back({cell.id, offset, bytes, floating});
            if (const auto variable = variables.find(static_cast<std::uint32_t>(index));
                covered > offset && variable != variables.end()) {
                add_debug_fragment(function, variable->second, cell.type, offset, bytes, cell.id);
            }
            function.slots.push_back(std::move(cell));
            offset += bytes;
        }
    }
    // Retain a register result's whole piece while it survives. The
    // narrower promoted cells can still describe parts after it is lost.
    struct DebugCarrier {
        unsigned offset, bytes;
        hir::TypeId type;
        DebugVariableId variable;
    };
    std::vector<std::vector<DebugCarrier>> debug_carriers(original_slots);
    if (!variables.empty() && !calls.empty()) {
        for (const auto& block : function.blocks) for (const auto id : block.values) {
            const auto write = calls.find(id.value);
            if (write == calls.end()) continue;
            const auto slot = write->second.slot.value;
            const auto variable = variables.find(slot);
            if (!eligible[slot] || variable == variables.end()) continue;
            auto& carriers = debug_carriers[slot];
            for (const auto& piece : write->second.pieces) {
                if (piece.low_padding_bits ||
                    hir::natural_size(module, piece.type, target) != piece.bytes) continue;
                // Avoid overlapping a scalar cell at either boundary.
                const auto begin = std::ranges::find(cells[slot], piece.offset, &Cell::offset);
                if (begin == cells[slot].end() || begin->bytes >= piece.bytes) continue;
                const auto end = std::ranges::find(cells[slot], piece.offset + piece.bytes, &Cell::offset);
                if (end == cells[slot].end() &&
                    cells[slot].back().offset + cells[slot].back().bytes != piece.offset + piece.bytes) continue;
                if (std::ranges::any_of(carriers, [&](const DebugCarrier& carrier) {
                        return carrier.offset == piece.offset && carrier.bytes == piece.bytes &&
                               carrier.type == piece.type;
                    })) continue;
                const auto fragment = add_debug_fragment(function, variable->second, piece.type,
                                                         piece.offset, piece.bytes, {});
                carriers.push_back({piece.offset, piece.bytes, piece.type, fragment});
            }
        }
    }
    const bool big = target.data_layout.byte_order == ByteOrder::Big;
    std::unordered_set<std::uint32_t> removed;
    for (const auto& [id, returned] : returns) {
        if (!eligible[returned.slot.value]) continue;
        for (auto conversion : returned.conversions) removed.insert(conversion.value);
    }
    for (const auto& [id, received] : calls) {
        if (!eligible[received.slot.value]) continue;
        function.values[received.call.value].integer = received.pieces.size();
        for (auto conversion : received.conversions) removed.insert(conversion.value);
    }
    for (const auto& [id, argument] : arguments) {
        if (argument.slot && !eligible[argument.slot->value]) continue;
        removed.insert(argument.conversions.begin(), argument.conversions.end());
    }
    // Edits are applied after every snapshot has been packed. Calls can
    // consume snapshots from different blocks or repeat one argument value.
    std::map<std::pair<std::uint32_t, std::size_t>, std::vector<ValueId>> argument_carriers;
    ValueReplacements replacements;
    // New cell operations join the effect chain below, before promotion.
    const auto append = [&](std::vector<ValueId>& list, const ManagedValue& anchor, ManagedValue value) {
        value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        value.location = anchor.location;
        value.inline_site = anchor.inline_site;
        list.push_back(value.id);
        function.values.push_back(std::move(value));
        return function.values.back().id;
    };
    const auto constant = [](hir::TypeId type, std::uint64_t bits) {
        ManagedValue value;
        value.kind = ValueKind::ConstantInteger;
        value.type = type;
        value.integer = bits;
        return value;
    };
    const auto load = [&](const Cell& cell) {
        ManagedValue value;
        value.kind = ValueKind::Load;
        value.type = function.slots[cell.slot.value].type;
        value.slot = cell.slot;
        return value;
    };
    const auto store = [&](const Cell& cell, ValueId source) {
        ManagedValue value;
        value.kind = ValueKind::Store;
        value.type = *module.builtin(BuiltinType::Void);
        value.slot = cell.slot;
        value.operands = {source};
        return value;
    };
    const auto cell_zero = [&](std::vector<ValueId>& list, const ManagedValue& anchor, const Cell& cell) {
        const auto type = function.slots[cell.slot.value].type;
        if (module.type(type).kind == hir::Type::Kind::Vector) {
            const auto lane = *module.type(type).element;
            auto zero = constant(lane, 0);
            if (floating_copy_type(module, lane)) zero.kind = ValueKind::ConstantFloating;
            ManagedValue vector;
            vector.kind = ValueKind::Splat;
            vector.type = type;
            vector.operands = {append(list, anchor, std::move(zero))};
            return append(list, anchor, std::move(vector));
        }
        auto zero = constant(type, 0);
        if (cell.floating) zero.kind = ValueKind::ConstantFloating;
        return append(list, anchor, std::move(zero));
    };
    const auto initialize = [&](std::vector<ValueId>& list, const ManagedValue& anchor, std::size_t slot) {
        // Unassigned bytes (including padding) may start at zero. Full writes
        // replace this value; partial writes can then merge without an
        // uninitialized read of the rest of the register unit.
        // Lanes need no such start: a vector without a value has any.
        for (const auto& cell : cells[slot])
            if (!cell.vector) append(list, anchor, store(cell, cell_zero(list, anchor, cell)));
    };
    for (auto& block : function.blocks) {
        std::vector<ValueId> values;
        struct PendingBinding {
            DebugVariableId variable;
            std::optional<ValueId> value;
            std::size_t at;
        };
        std::vector<PendingBinding> bindings;
        const auto overwrite = [&](SlotId slot, std::uint64_t offset, std::uint64_t bytes) {
            for (const auto& carrier : debug_carriers[slot.value])
                if (carrier.offset < offset + bytes && offset < carrier.offset + carrier.bytes)
                    bindings.push_back({carrier.variable, {}, values.size()});
        };
        if (block.id == function.entry) {
            ManagedValue anchor;
            anchor.location = block.location;
            // Parameters must remain the leading operations of the entry.
            for (const auto id : block.values)
                if (function.values[id.value].kind == ValueKind::Parameter)
                    values.push_back(id);
            for (std::size_t slot = 0; slot < original_slots; ++slot)
                if (eligible[slot]) initialize(values, anchor, slot);
        }
        const RecordArgumentRead* previous_read = nullptr;
        std::optional<EffectId> previous_effect;
        for (const auto id : block.values) {
            const auto original = function.values[id.value];
            if (removed.contains(id.value)) continue;
            if (block.id == function.entry && original.kind == ValueKind::Parameter) continue;
            if (original.slot && eligible[original.slot->value] &&
                (original.kind == ValueKind::LifetimeStart || original.kind == ValueKind::LifetimeEnd)) {
                const auto& slot = function.slots[original.slot->value];
                overwrite(slot.id, 0, module.record(*module.type(slot.type).record).size);
                if (original.kind == ValueKind::LifetimeStart)
                    initialize(values, original, original.slot->value);
                removed.insert(id.value);
                continue;
            }
            const auto address = analysis.decompose(id);
            if (address.base == MemoryAddress::Base::Slot && eligible[address.id]) {
                removed.insert(id.value);
                continue;
            }
            const auto returned = returns.find(id.value);
            const bool pack = returned != returns.end() && eligible[returned->second.slot.value];
            const auto sent = arguments.find(id.value);
            const bool pack_argument = sent != arguments.end() &&
                (!sent->second.slot || eligible[sent->second.slot->value]);
            const auto received = calls.find(id.value);
            const bool unpack = received != calls.end() && eligible[received->second.slot.value];
            if (!pack && !pack_argument && !unpack &&
                (!accesses[id.value] || !eligible[accesses[id.value]->slot.value])) {
                values.push_back(id);
                continue;
            }
            const auto add = [&](ManagedValue value) { return append(values, original, std::move(value)); };
            const auto cast = [&](ValueId source, hir::TypeId type, CastOperation operation) {
                if (function.values[source.value].type == type) return source;
                return add(make_cast(function, module, type, operation, source));
            };
            const auto binary = [&](BinaryOperation operation, hir::TypeId type, ValueId left, ValueId right) {
                ManagedValue value;
                value.kind = ValueKind::Binary;
                value.type = type;
                value.binary = operation;
                value.operands = {left, right};
                return add(std::move(value));
            };
            const auto shift = [&](ValueId source, unsigned bits, hir::TypeId type, bool left) {
                return bits == 0 ? source : binary(left ? BinaryOperation::ShiftLeft
                    : BinaryOperation::ShiftRightLogical, type, source, add(constant(type, bits)));
            };
            const auto resize = [&](ValueId source, unsigned from, unsigned to) {
                return cast(source, unsigned_type(to), from > to ? CastOperation::Truncate
                    : from < to ? CastOperation::ZeroExtend : CastOperation::Reinterpret);
            };
            const auto mask = [](unsigned bytes) {
                return bytes == 8 ? ~std::uint64_t{0} : (std::uint64_t{1} << (bytes * 8U)) - 1U;
            };
            const auto extract_bytes = [&](ValueId source, unsigned from, unsigned from_shift,
                                           unsigned size, unsigned to, unsigned to_shift) {
                source = cast(source, unsigned_type(from), CastOperation::Reinterpret);
                source = shift(source, from_shift, unsigned_type(from), false);
                // If the shift discards all extension bits, the original
                // value may already have the sign-extended representation.
                source = from >= 4 && from < to && to_shift >= (to - from) * 8U
                    ? cast(source, unsigned_type(to), CastOperation::SignExtend)
                    : resize(source, from, to);
                if (size * 8U + from_shift < from * 8U && size * 8U + to_shift < to * 8U)
                    source = binary(BinaryOperation::BitAnd, unsigned_type(to),
                                    source, add(constant(unsigned_type(to), mask(size))));
                return shift(source, to_shift, unsigned_type(to), true);
            };
            const auto pack_pieces = [&](SlotId slot, std::uint64_t offset,
                                         std::span<const RecordRegisterPiece> pieces) {
                std::vector<ValueId> operands;
                for (const auto& piece : pieces) {
                    const auto start = offset + piece.offset;
                    if (vector_type(module, piece.type)) {
                        operands.push_back(add(load(*std::ranges::find(cells[slot.value], start, &Cell::offset))));
                        continue;
                    }
                    const auto stop = start + piece.bytes;
                    const auto width = std::bit_ceil(piece.bytes + piece.low_padding_bits / 8U);
                    const auto& source_cells = cells[slot.value];
                    if (piece.packed_floats) {
                        const auto low = std::ranges::lower_bound(source_cells, start, {}, &Cell::offset);
                        if (low != source_cells.end() && low->offset == start && low->floating && low->bytes == 4 &&
                            std::next(low) != source_cells.end() && std::next(low)->floating &&
                            std::next(low)->offset == start + 4 && std::next(low)->bytes == 4) {
                            const auto first = add(load(*low));
                            const auto second = add(load(*std::next(low)));
                            ManagedValue pair;
                            pair.kind = ValueKind::RecordFloatPair;
                            pair.type = *module.builtin(BuiltinType::F64);
                            pair.operands = big ? std::vector{second, first} : std::vector{first, second};
                            operands.push_back(cast(add(std::move(pair)), piece.type, CastOperation::Reinterpret));
                            continue;
                        }
                    }
                    std::optional<ValueId> assembled;
                    for (const auto& cell : source_cells) {
                        const auto first = std::max(cell.offset, start);
                        const auto end = std::min(cell.offset + cell.bytes, stop);
                        if (first >= end) continue;
                        auto part = add(load(cell));
                        if (first == start && end == stop && first == cell.offset &&
                            end == cell.offset + cell.bytes && piece.low_padding_bits == 0 &&
                            function.values[part.value].type == piece.type) {
                            assembled = part;
                            break;
                        }
                        const auto cell_shift = static_cast<unsigned>(
                            big ? cell.offset + cell.bytes - end : first - cell.offset) * 8U;
                        const auto piece_shift = static_cast<unsigned>(big ? stop - end : first - start) * 8U;
                        part = extract_bytes(part, cell.bytes, cell_shift, static_cast<unsigned>(end - first),
                                             width, piece_shift + piece.low_padding_bits);
                        assembled = assembled
                            ? binary(BinaryOperation::BitOr, unsigned_type(width), *assembled, part) : part;
                    }
                    operands.push_back(cast(*assembled, piece.type, CastOperation::Reinterpret));
                }
                return operands;
            };
            if (pack) {
                ManagedValue record;
                record.kind = ValueKind::RecordPieces;
                record.type = function.result_type;
                record.operands = pack_pieces(returned->second.slot, returned->second.offset, return_pieces);
                function.blocks[returned->second.block.value].terminator.value = add(std::move(record));
                removed.insert(id.value);
                continue;
            }
            if (pack_argument) {
                const auto& read = sent->second;
                if (!read.slot) {
                    // A register result can feed matching argument layouts
                    // directly. Capture it before another call can clobber it.
                    const auto& layout = read.arguments.front().pieces;
                    function.values[id.value].integer = layout.size();
                    values.push_back(id);
                    std::vector<ValueId> carriers;
                    for (std::size_t index = 0; index < layout.size(); ++index) {
                        ManagedValue capture;
                        capture.kind = ValueKind::RecordResultPiece;
                        capture.type = layout[index].type;
                        capture.operands = {id};
                        capture.integer = index;
                        carriers.push_back(add(std::move(capture)));
                    }
                    for (const auto& argument : read.arguments)
                        argument_carriers.emplace(std::pair{argument.call.value, argument.index}, carriers);
                    continue;
                }
                const bool same_snapshot = previous_read && previous_effect &&
                    previous_effect == original.effect_input && previous_read->slot == read.slot &&
                    previous_read->offset == read.offset;
                for (auto current = read.arguments.begin(); current != read.arguments.end(); ++current) {
                    const auto matches = [&](const auto& arg) { return arg.pieces == current->pieces; };
                    const auto prior = std::find_if(read.arguments.begin(), current, matches);
                    const RecordArgumentRead::Argument* shared = prior != current ? &*prior : nullptr;
                    if (!shared && same_snapshot) {
                        const auto previous = std::ranges::find_if(previous_read->arguments, matches);
                        if (previous != previous_read->arguments.end()) shared = &*previous;
                    }
                    auto carriers = shared ? argument_carriers.at({shared->call.value, shared->index})
                        : pack_pieces(*read.slot, read.offset, current->pieces);
                    argument_carriers.emplace(std::pair{current->call.value, current->index}, std::move(carriers));
                }
                previous_read = &read;
                previous_effect = original.effect_output;
                removed.insert(id.value);
                continue;
            }
            if (unpack) {
                const auto& write = received->second;
                std::vector<ValueId> carriers;
                for (std::size_t i = 0; i < write.pieces.size(); ++i) {
                    ManagedValue capture;
                    capture.kind = ValueKind::RecordResultPiece;
                    const auto& piece = write.pieces[i];
                    capture.type = vector_type(module, piece.type)
                        ? function.slots[std::ranges::find(cells[write.slot.value], piece.offset, &Cell::offset)->slot.value].type
                        : piece.type;
                    capture.operands = {write.call};
                    capture.integer = i;
                    carriers.push_back(add(std::move(capture)));
                }
                std::vector<std::optional<ValueId>> floating_images(write.pieces.size());
                const auto& slot = function.slots[write.slot.value];
                overwrite(slot.id, 0, module.record(*module.type(slot.type).record).size);
                for (const auto& carrier : debug_carriers[write.slot.value]) {
                    for (std::size_t i = 0; i < write.pieces.size(); ++i) {
                        const auto& piece = write.pieces[i];
                        if (!piece.low_padding_bits && piece.offset == carrier.offset &&
                            piece.bytes == carrier.bytes &&
                            function.values[carriers[i].value].type == carrier.type)
                            bindings.push_back({carrier.variable, carriers[i], values.size()});
                    }
                }
                for (const auto& cell : cells[write.slot.value]) {
                    const auto type = function.slots[cell.slot.value].type;
                    std::optional<ValueId> assembled;
                    for (std::size_t i = 0; i < write.pieces.size(); ++i) {
                        const auto& piece = write.pieces[i];
                        const auto first = std::max<std::uint64_t>(piece.offset, cell.offset);
                        const auto end = std::min<std::uint64_t>(
                            piece.offset + piece.bytes, cell.offset + cell.bytes);
                        if (first >= end) continue;
                        if (first == piece.offset && end == piece.offset + piece.bytes &&
                            first == cell.offset && end == cell.offset + cell.bytes &&
                            piece.low_padding_bits == 0 && function.values[carriers[i].value].type == type) {
                            assembled = carriers[i];
                            break;
                        }
                        const auto cell_shift = static_cast<unsigned>(
                            big ? cell.offset + cell.bytes - end : first - cell.offset) * 8U;
                        const auto piece_shift = static_cast<unsigned>(
                            big ? piece.offset + piece.bytes - end : first - piece.offset) * 8U;
                        if (piece.packed_floats && cell.floating && cell.bytes == 4 &&
                            first == cell.offset && end == first + 4 && piece_shift % 32 == 0) {
                            ManagedValue lane;
                            lane.kind = ValueKind::RecordFloatLane;
                            lane.type = type;
                            auto& image = floating_images[i];
                            if (!image) image = cast(carriers[i], *module.builtin(BuiltinType::F64),
                                                     CastOperation::Reinterpret);
                            lane.operands = {*image};
                            lane.integer = piece_shift / 32U;
                            assembled = add(std::move(lane));
                            break;
                        }
                        const auto width = std::bit_ceil(piece.bytes + piece.low_padding_bits / 8U);
                        const auto part = extract_bytes(carriers[i], width, piece_shift + piece.low_padding_bits,
                                                        static_cast<unsigned>(end - first), cell.bytes, cell_shift);
                        assembled = assembled
                            ? binary(BinaryOperation::BitOr, unsigned_type(cell.bytes), *assembled, part) : part;
                    }
                    auto bits = assembled ? *assembled : add(constant(unsigned_type(cell.bytes), 0));
                    add(store(cell, cast(bits, type, CastOperation::Reinterpret)));
                }
                removed.insert(id.value);
                continue;
            }
            const auto access = *accesses[id.value];
            const bool zero = access.zero;
            std::optional<ValueId> assembled;
            std::optional<ValueId> source;
            for (const auto& cell : cells[access.slot.value]) {
                const auto first = std::max(cell.offset, access.offset);
                const auto end = std::min(cell.offset + cell.bytes, access.offset + access.bytes);
                if (first >= end) continue;
                if (cell.vector) {
                    const auto whole = function.slots[cell.slot.value].type;
                    const auto input = access.store ? original.operands[stored_operand(original)] : ValueId{};
                    if (end - first == cell.bytes) {
                        if (!access.store) assembled = add(load(cell));
                        else if (zero) add(store(cell, cell_zero(values, original, cell)));
                        else add(store(cell, cast(input, whole, CastOperation::Reinterpret)));
                        continue;
                    }
                    // View the vector in lanes of the access.
                    const auto bytes = static_cast<unsigned>(end - first);
                    const auto& scalar = module.type(access.type);
                    const bool same = !zero && module.unqualified(access.type) == *module.type(whole).element;
                    const auto lane = same || (!zero && floating_copy_type(module, access.type))
                        ? *module.builtin(scalar.builtin) : unsigned_type(bytes);
                    const auto view = same ? whole : module.vector_of(lane, cell.bytes / bytes);
                    auto vector = cast(add(load(cell)), view, CastOperation::Reinterpret);
                    const auto index = add(constant(*module.builtin(BuiltinType::Uptr), (first - cell.offset) / bytes));
                    ManagedValue part;
                    part.kind = access.store ? ValueKind::InsertElement : ValueKind::ExtractElement;
                    part.type = access.store ? view : lane;
                    part.operands = {vector, index};
                    if (access.store)
                        part.operands.push_back(zero ? add(constant(lane, 0))
                                                     : cast(input, lane, CastOperation::Reinterpret));
                    vector = add(std::move(part));
                    if (access.store) add(store(cell, cast(vector, whole, CastOperation::Reinterpret)));
                    else assembled = vector;
                    continue;
                }
                if (cell.floating) {
                    if (zero) {
                        auto bits = constant(function.slots[cell.slot.value].type, 0);
                        bits.kind = ValueKind::ConstantFloating;
                        add(store(cell, add(std::move(bits))));
                        // A zero fill can span several floating and integer cells.
                        continue;
                    }
                    if (access.store)
                        add(store(cell, cast(original.operands[stored_operand(original)],
                            function.slots[cell.slot.value].type, CastOperation::Reinterpret)));
                    else
                        assembled = add(load(cell));
                    break;
                }
                const auto bytes = static_cast<unsigned>(end - first);
                const auto position = [&](std::uint64_t offset, unsigned size) {
                    return static_cast<unsigned>(big ? offset + size - end : first - offset) * 8U;
                };
                const auto cell_shift = position(cell.offset, cell.bytes);
                const auto access_shift = position(access.offset, access.bytes);
                const auto type = unsigned_type(cell.bytes);
                if (access.store) {
                    ValueId part;
                    if (zero) {
                        part = add(constant(type, 0));
                    } else {
                        if (!source)
                            source = cast(original.operands[stored_operand(original)],
                                unsigned_type(access.bytes), CastOperation::Reinterpret);
                        part = shift(*source, access_shift, unsigned_type(access.bytes), false);
                        part = resize(part, access.bytes, cell.bytes);
                        if (bytes != cell.bytes)
                            part = binary(BinaryOperation::BitAnd, type, part, add(constant(type, mask(bytes))));
                        part = shift(part, cell_shift, type, true);
                    }
                    if (bytes != cell.bytes) {
                        const auto loaded = add(load(cell));
                        const auto keep = add(constant(type, mask(cell.bytes) ^ (mask(bytes) << cell_shift)));
                        const auto old = binary(BinaryOperation::BitAnd, type, loaded, keep);
                        part = binary(BinaryOperation::BitOr, type, old, part);
                    }
                    add(store(cell, part));
                } else {
                    auto part = shift(add(load(cell)), cell_shift, type, false);
                    part = resize(part, cell.bytes, access.bytes);
                    if (bytes != access.bytes)
                        part = binary(BinaryOperation::BitAnd, unsigned_type(access.bytes), part,
                            add(constant(unsigned_type(access.bytes), mask(bytes))));
                    part = shift(part, access_shift, unsigned_type(access.bytes), true);
                    assembled = assembled ? binary(BinaryOperation::BitOr, unsigned_type(access.bytes),
                        *assembled, part) : part;
                }
            }
            if (access.store) overwrite(access.slot, access.offset, access.bytes);
            else replacements.add(id, cast(*assembled, access.type, CastOperation::Reinterpret));
            removed.insert(id.value);
        }
        for (const auto& marker : bindings) {
            DebugBinding binding{marker.variable, marker.value, block.id, {}, {}};
            for (auto at = marker.at; at > 0 && binding.after.size() < 4; --at)
                binding.after.push_back(values[at - 1]);
            for (auto at = marker.at; at < values.size() && binding.before.size() < 4; ++at)
                binding.before.push_back(values[at]);
            function.debug_bindings.push_back(std::move(binding));
        }
        block.values = std::move(values);
    }
    for (auto next = argument_carriers.begin(); next != argument_carriers.end();) {
        auto& call = function.values[next->first.first];
        std::vector<ValueId> operands;
        if (call.call_signature) operands.push_back(call.operands.front());
        for (std::size_t index = 0; index < call.call_arguments.size(); ++index) {
            auto& argument = call.call_arguments[index];
            if (next != argument_carriers.end() && next->first == std::pair{call.id.value, index}) {
                const auto& carriers = next++->second;
                argument.value = carriers.front();
                argument.native_piece_count = static_cast<unsigned>(carriers.size());
                operands.insert(operands.end(), carriers.begin(), carriers.end());
            } else if (argument.value) {
                operands.push_back(*argument.value);
            }
        }
        call.operands = std::move(operands);
    }
    replacements.apply(function);
    // Replacing a record can detach a whole chain of anchors,
    // including a temporary's lifetime end. Use the following
    // operation to locate the assignment before compacting IDs.
    refresh_debug_bindings(function);
    remove_effectful_values(function, removed);
    chain_effects(function);
    if (!vector_cells.empty()) promote_scalar_slots(function, module, vector_cells);
    return true;
}

} // namespace

static std::vector<RecordRegisterPiece> record_register_pieces(
    hir::Module& module, const Subtarget& subtarget, std::span<const ValuePiece> layout,
    unsigned bits, const RecordPieceBankFor& bank_for) {
    const bool big = subtarget.target().data_layout.byte_order == ByteOrder::Big;
    std::vector<RecordRegisterPiece> pieces;
    for (const auto& piece : layout) {
        if (piece.location.kind != LocationKind::Register || piece.indirect_value_bits != 0 ||
            piece.value_bits == 0 || piece.value_bits % 8 != 0 || piece.value_bit_offset % 8 != 0 ||
            piece.carrier_bits < piece.value_bits || piece.carrier_bits % 8 != 0 ||
            std::uint64_t{piece.value_bit_offset} + piece.value_bits > bits)
            return {};
        const auto bank = bank_for(piece);
        const auto padding = big ? piece.carrier_bits - piece.value_bits : 0U;
        const auto width = std::bit_ceil(piece.value_bits + padding);
        const auto lane = bank == RecordPieceBank::Vector ? register_lane_bytes(subtarget, width / 8U) : 0U;
        hir::TypeId type;
        if ((bank == RecordPieceBank::Floating || bank == RecordPieceBank::PackedFloating) &&
            padding == 0 && (width == 32 || width == 64) &&
            width == piece.value_bits) {
            type = *module.builtin(width == 32 ? BuiltinType::F32 : BuiltinType::F64);
        } else if (lane && padding == 0 && width == 128 &&
                   width == piece.value_bits && width == piece.carrier_bits) {
            type = module.vector_of(unsigned_cell_type(module, lane), width / 8U / lane);
        } else if ((bank == RecordPieceBank::Integer || bank == RecordPieceBank::PackedInteger) &&
                   piece.carrier_bits <= 64 &&
                   width <= subtarget.selected_integer_bits()) {
            type = unsigned_cell_type(module, width / 8U);
        } else {
            return {};
        }
        pieces.push_back({piece.value_bit_offset / 8U, piece.value_bits / 8U, padding, type,
                          (bank == RecordPieceBank::PackedFloating || bank == RecordPieceBank::PackedInteger) &&
                              piece.value_bits == 64});
    }
    return pieces;
}

std::vector<RecordRegisterPiece> record_register_pieces(
    hir::Module& module, const Subtarget& subtarget, const ReturnAssignment& assignment,
    const RecordPieceBankFor& bank_for) {
    if (assignment.indirect) return {};
    return record_register_pieces(module, subtarget, assignment.pieces, assignment.value.mode.bits, bank_for);
}

std::vector<RecordRegisterPiece> record_register_pieces(
    hir::Module& module, const Subtarget& subtarget, const ArgumentAssignment& assignment,
    const RecordPieceBankFor& bank_for) {
    if (assignment.indirect || !assignment.shadows.empty()) return {};
    return record_register_pieces(module, subtarget, assignment.pieces, assignment.value.mode.bits, bank_for);
}

namespace {

// The same slot may supply several arguments, including pointers to
// different members. Only follow arithmetic with a fixed displacement.
const ManagedValue& argument_base(const ManagedFunction& function, const hir::Module& module, ValueId id) {
    using K = ValueKind;
    for (;;) {
        const auto& op = function.values[id.value];
        if ((op.kind == K::Cast && op.cast == CastOperation::Reinterpret &&
             module.type(op.type).kind == hir::Type::Kind::Pointer) ||
            (op.kind == K::IndexedAddress &&
             function.values[op.operands[1].value].kind == K::ConstantInteger)) {
            id = op.operands[0];
        } else {
            return op;
        }
    }
}

// A complete list or no refinement. In particular, a forwarded pointer
// or a merge can have effects the direct memory operations do not show.
std::optional<std::vector<BorrowedRange>> parameter_ranges(
    const ManagedFunction& function, const hir::Module& module,
    const UseLists& uses, const AccessAnalysis& analysis, ValueId parameter) {
    using K = ValueKind;
    std::vector<BorrowedRange> ranges;
    std::optional<DominatorTree> dom;
    std::vector<ValueId> work{parameter};
    while (!work.empty()) {
        const auto id = work.back();
        work.pop_back();
        for (const auto& use : uses.uses(id)) {
            if (!use.user || use.kind != UseKind::Operand) return std::nullopt;
            const auto& op = function.values[use.user->value];
            if (op.kind == K::Binary && is_comparison(op.binary)) continue;
            if (use.index != 0) return std::nullopt;
            if ((op.kind == K::Cast && op.cast == CastOperation::Reinterpret &&
                 module.type(op.type).kind == hir::Type::Kind::Pointer) ||
                op.kind == K::IndexedAddress) {
                work.push_back(op.id);
                continue;
            }
            if (op.kind != K::PointerLoad && op.kind != K::PointerStore && op.kind != K::IndexedLoad)
                return std::nullopt;
            const auto access = analysis.access(op);
            if (!access || access->address.base != MemoryAddress::Base::Value ||
                access->address.id != parameter.value || access->address.index) return std::nullopt;
            // A store on just one arm of a branch might preserve all
            // the old bytes. Require one complete store on every return.
            bool definite = false;
            if (op.kind == K::PointerStore && !op.bit_field_region && !op.lane_access &&
                !op.partial_update_read && !op.rare->patch_sink) {
                const auto writer = uses.definition_block(op.id);
                if (!dom) dom.emplace(function);
                definite = writer && std::ranges::all_of(function.blocks, [&](const ManagedBlock& b) {
                    return b.terminator.kind != TerminatorKind::Return || dom->dominates(*writer, b.id);
                });
            }
            ranges.push_back({access->address.offset, access->size, op.kind == K::PointerStore, definite});
        }
    }
    return ranges;
}

} // namespace

// Snapshot only the possible borrowers, before the parallel function
// passes start to rewrite them. A declaration binds a replaceable body
// but does not give the byte ranges of another definition.
BorrowedFields borrowed_fields(const ManagedModule& managed, const hir::Module& module,
                               const Subtarget& subtarget, const GroupEffects& effects) {
    using K = ValueKind;
    BorrowedFields result;
    auto& table = result.functions;
    table.resize(effects.functions.size());
    result.results.resize(table.size());
    for (const auto& function : managed.functions) {
        if (std::ranges::none_of(function.slots, &ManagedSlot::address_taken)) continue;
        for (const auto& call : function.values) {
            if (call.kind != K::Call || !call.callee) continue;
            const auto id = call.callee->value;
            const auto& effect = effects.functions[id];
            if (!effect.known || module.function(*call.callee).effects) continue;
            for (unsigned i = 0; i < call.call_arguments.size() && i < effect.captures.size(); ++i) {
                const auto value = call.call_arguments[i].value;
                if (!value || effect.captures[i] ||
                    argument_base(function, module, *value).kind != K::SlotAddress) continue;
                if (table[id].empty()) table[id].resize(effect.captures.size());
                table[id][i].emplace();
                auto& bounds = result.results[function.source.value];
                if (bounds.empty() || bounds.back().first != call.id) {
                    if (auto maximum = borrowed_result_maximum(managed, module, effects, function, call))
                        bounds.emplace_back(call.id, *maximum);
                }
            }
        }
    }
    for (const auto& function : managed.functions) {
        auto& fields = table[function.source.value];
        if (fields.empty()) continue;
        std::vector<std::optional<ValueId>> parameters(fields.size());
        for (const auto& value : function.values) {
            if (value.kind != K::Parameter || value.parameter_index >= fields.size()) continue;
            const auto i = value.parameter_index;
            if (parameters[i] || value.parameter_address || value.parameter_memory || value.parameter_byte_offset ||
                module.type(value.type).kind != hir::Type::Kind::Pointer) fields[i].reset();
            parameters[i] = value.id;
        }
        const UseLists uses(function);
        const AccessAnalysis analysis(function, module, subtarget.target());
        for (unsigned i = 0; i < fields.size(); ++i) {
            if (!parameters[i]) fields[i].reset();
            if (fields[i]) fields[i] = parameter_ranges(function, module, uses, analysis, *parameters[i]);
        }
    }
    return result;
}

// Split a local around calls by address. A dominating field definition
// makes each write-back unconditional and supplies an address already
// valid there. Keep all other fields in the real record.
bool promote_call_fields(ManagedFunction& function, const ManagedModule& managed,
                         const hir::Module& module, const Subtarget& subtarget,
                         const CompilerOptions& options, const GroupEffects& effects,
                         const BorrowedFields& borrowers) {
    using K = ValueKind;
    if (!function.labels.empty() || module.function(function.source).naked ||
        std::ranges::none_of(function.slots, &ManagedSlot::address_taken)) return false;
    struct Object {
        std::vector<ValueId> addresses;
        std::vector<ValueId> direct;
        std::vector<ValueId> calls;
        bool rejected{};
    };
    std::vector<Object> objects(function.slots.size());
    bool any = false;
    for (const auto& value : function.values) {
        if (value.kind == K::DynamicAlloca) return false;
        if (value.slot) {
            auto& object = objects[value.slot->value];
            if (value.kind == K::SlotAddress) object.addresses.push_back(value.id);
            else if (value.kind == K::Load || value.kind == K::Store)
                object.direct.push_back(value.id);
            else if (value.kind != K::LifetimeStart && value.kind != K::LifetimeEnd)
                object.rejected = true;
        }
        if (value.kind != K::Call) continue;
        if (value.callee && module.function(*value.callee).returns_twice()) return false;
        for (const auto& argument : value.call_arguments) {
            if (argument.cell) objects[argument.cell->value].rejected = true;
            if (!argument.value) continue;
            const auto& address = argument_base(function, module, *argument.value);
            if (address.kind != K::SlotAddress) continue;
            auto& calls = objects[address.slot->value].calls;
            if (calls.empty() || calls.back() != value.id) calls.push_back(value.id);
            any = true;
        }
    }
    if (!any) return false;
    const auto& target = subtarget.target();
    std::optional<FieldRegisterRoom> registers;
    const auto size_goal = options.optimize_for != OptimizationGoal::Speed;
    std::optional<AccessAnalysis> analysis;
    std::optional<UseLists> uses;
    std::optional<DominatorTree> dom;
    std::vector<std::uint64_t> visits;
    struct Boundary {
        ValueId call;
        SlotId cell;
        ManagedValue write;
        bool reload;
        bool seed{};
        bool zero{};
        bool rebuild{};
    };
    std::vector<Boundary> plans;
    bool changed = false;
    for (std::uint32_t i = 0; i < objects.size(); ++i) {
        auto& object = objects[i];
        if (object.calls.empty() || object.rejected) continue;
        const auto slot = function.slots[i];
        if (slot.is_volatile || slot.result || slot.live_on_return ||
            slot.source_parameter || slot.physical_location || slot.provides_storage ||
            slot.variadic_binding || slot.rounded_alignment || module.type(slot.type).is_atomic) continue;
        if (!uses) uses.emplace(function);
        if (std::ranges::any_of(object.calls, [&](ValueId id) { return !uses->definition_block(id); })) continue;
        // Follow every use. A merge can carry a pointer past a call.
        auto& accesses = object.direct;
        while (!object.addresses.empty() && !object.rejected) {
            const auto address = object.addresses.back();
            object.addresses.pop_back();
            for (const auto& use : uses->uses(address)) {
                if (use.user && function.values[use.user->value].kind == K::Call &&
                    std::ranges::any_of(function.values[use.user->value].call_arguments,
                        [&](const CallArgument& arg) { return arg.value == address; }) &&
                    argument_base(function, module, address).kind == K::SlotAddress) continue;
                if (use.user && use.kind == UseKind::Operand) {
                    const auto& op = function.values[use.user->value];
                    if (op.kind == K::Binary && is_comparison(op.binary)) continue;
                    if (use.index == 0) {
                        if (op.kind == K::PointerLoad || op.kind == K::PointerStore || op.kind == K::IndexedLoad) {
                            accesses.push_back(op.id);
                            continue;
                        }
                        if ((op.kind == K::Cast && op.cast == CastOperation::Reinterpret &&
                             module.type(op.type).kind == hir::Type::Kind::Pointer) ||
                            op.kind == K::IndexedAddress) {
                            object.addresses.push_back(op.id);
                            continue;
                        }
                    }
                }
                object.rejected = true;
                break;
            }
        }
        if (object.rejected || accesses.size() < 3 ||
            std::ranges::count_if(accesses, [&](ValueId id) {
                return store_kind(function.values[id.value].kind);
            }) < 2) continue;
        if (!analysis) analysis.emplace(function, module, target, &effects);
        struct Field {
            hir::TypeId type;
            std::uint64_t bytes{};
            std::vector<ValueId> ops;
            unsigned stores{};
        };
        std::map<std::int64_t, Field> fields;
        bool mixed = false;
        std::vector<ValueId> initializers;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> excluded;
        const auto size = hir::layout_size(module, slot.type, target).value_or(0);
        // Choose the partitions from reads first. A store of one
        // machine word can still initialize several smaller fields.
        std::stable_partition(accesses.begin(), accesses.end(), [&](ValueId id) {
            return !store_kind(function.values[id.value].kind);
        });
        for (auto id : accesses) {
            const auto& op = function.values[id.value];
            auto at = analysis->access(op);
            if (!at || !uses->definition_block(id) || at->address.base != MemoryAddress::Base::Slot || at->address.id != i ||
                at->address.offset < 0 ||
                analysis->captured(slot.id, id) || op.partial_update_read || op.copy_out_read ||
                op.bit_field_region || op.lane_access || op.rare->patch_sink) {
                object.rejected = true;
                break;
            }
            if (at->address.index) {
                // Bound the actual remaining index, which may be an
                // outer subscript after inlining and constant folding.
                // Keep the displacement in one signed address window.
                const auto index = *at->address.index;
                const auto width = hir::natural_size(module, function.values[index.value].type, target);
                const auto scale = at->address.scale;
                const auto start = static_cast<std::uint64_t>(at->address.offset);
                if (!width || *width * 8 != module.address_bits || !module.address_bits ||
                    module.address_bits > 64 || !scale || start >= size || at->size > size - start) {
                    object.rejected = true;
                    break;
                }
                const auto limit = (std::uint64_t{1} << (module.address_bits - 1U)) - 1;
                if (!dom) dom.emplace(function);
                const auto range = borrowed_index_bounds(function, module, *dom, *uses->definition_block(id),
                                                         index, borrowers);
                // Prove disjointness from the actual index, not the
                // declared array extent. A loose upper bound can still
                // exclude every earlier field if no displacement wraps.
                if (!range || size > limit || range->second > (limit - start - at->size) / scale) {
                    object.rejected = true;
                    break;
                }
                excluded.emplace_back(start + scale * range->first, start + scale * range->second + at->size);
                continue;
            }
            const auto store = store_kind(op.kind);
            const auto type = store ? function.values[op.operands.back().value].type : op.type;
            const auto& view = module.type(type);
            if (view.is_atomic || view.is_volatile || view.byte_order) {
                object.rejected = true;
                break;
            }
            const auto from = static_cast<std::uint64_t>(at->address.offset);
            if (from > size || at->size > size - from) {
                object.rejected = true;
                break;
            }
            if (store) {
                const auto read = fields.find(at->address.offset);
                if (at->size > subtarget.integer_register_bits() / 8 ||
                    view.kind == hir::Type::Kind::Record ||
                    (read != fields.end() && read->second.bytes < at->size)) {
                    mixed |= read != fields.end();
                    initializers.push_back(id);
                    continue;
                }
            }
            auto& field = fields[at->address.offset];
            if (!field.ops.empty() && (field.type != type || at->size != field.bytes)) {
                mixed = true;
                // A different view rules out every field it overlaps,
                // but need not interfere with independent fields.
                excluded.emplace_back(from, from + at->size);
                continue;
            }
            field.type = type;
            field.bytes = at->size;
            field.ops.push_back(id);
            field.stores += store;
        }
        if (object.rejected) continue;
        std::uint64_t end = 0;
        for (const auto& [offset, field] : fields) {
            const auto start = static_cast<std::uint64_t>(offset);
            if (start < end || start > size || field.bytes > size - start) object.rejected = true;
            end = start + field.bytes;
        }
        if (object.rejected) continue;
        for (const auto& [offset, field] : fields) {
            const auto start = static_cast<std::uint64_t>(offset);
            if (std::ranges::any_of(excluded, [&](const auto& range) {
                return start < range.second && range.first < start + field.bytes;
            })) continue;
            const auto& type = module.type(field.type);
            if (!field.stores || field.stores == field.ops.size() ||
                (type.kind != hir::Type::Kind::Builtin && type.kind != hir::Type::Kind::Pointer) ||
                type.is_atomic || type.is_volatile || field.bytes > subtarget.integer_register_bits() / 8) continue;
            if (!dom) dom.emplace(function);
            std::vector<Boundary> transfers_at;
            std::uint64_t record_update = 0;
            bool legal = true;
            const auto access = *analysis->access(function.values[field.ops.front().value]);
            // A definition before the first scalar access has no field
            // address in scope. Rebuild only a fixed offset from this slot.
            const auto fixed = std::ranges::find_if(field.ops, [&](ValueId id) {
                const auto& op = function.values[id.value];
                if (op.kind != K::PointerStore) return false;
                const auto pointer = op.operands.front();
                return module.type(function.values[pointer.value].type).pointee == field.type &&
                    argument_base(function, module, pointer).kind == K::SlotAddress;
            });
            // Keep the original store for padding and untouched fields.
            // Split its contribution to each promoted field at the store.
            for (const auto id : initializers) {
                const auto& op = function.values[id.value];
                const auto span = *analysis->access(op);
                const auto from = static_cast<std::uint64_t>(span.address.offset);
                if (from >= start + field.bytes || (from <= start && span.size <= start - from)) continue;
                if (from > start || span.size < start - from + field.bytes || fixed == field.ops.end()) {
                    legal = false;
                    break;
                }
                const auto source = op.operands.back();
                const auto& value = function.values[source.value];
                const bool zero = zero_splat(function, source) ||
                    (value.kind == K::ConstantInteger && !value.object && !value.integer && !value.integer_high);
                transfers_at.push_back({id, {}, function.values[fixed->value], true, true, zero, true});
            }
            if (!legal) continue;
            const auto before = [&](ValueId first, ValueId second) {
                const auto b = *uses->definition_block(first);
                const auto at = *uses->definition_block(second);
                if (b != at) return dom->dominates(b, at);
                const auto& list = function.blocks[b.value].values;
                return std::ranges::find(list, first) < std::ranges::find(list, second);
            };
            for (const auto id : object.calls) {
                const auto& call = function.values[id.value];
                const auto at = *uses->definition_block(id);
                const auto& block = function.blocks[at.value];
                const bool captured = analysis->captured(slot.id, id);
                if (captured && (object.calls.size() != 1 ||
                                 block.terminator.kind != TerminatorKind::Return)) {
                    legal = false;
                    break;
                }
                bool observe = captured;
                bool reload = false;
                bool definite = false;
                for (unsigned arg = 0; arg < call.call_arguments.size(); ++arg) {
                    const auto value = call.call_arguments[arg].value;
                    if (!value) continue;
                    const auto& base = argument_base(function, module, *value);
                    if (base.kind != K::SlotAddress || base.slot != slot.id) continue;
                    const auto root = analysis->decompose(*value);
                    if (!call.callee || root.base != MemoryAddress::Base::Slot || root.id != i || root.index ||
                        arg >= borrowers.functions[call.callee->value].size() ||
                        !borrowers.functions[call.callee->value][arg]) {
                        observe |= analysis->call_may_read(call, access);
                        reload |= analysis->call_may_write(call, access);
                        continue;
                    }
                    for (const auto& span : *borrowers.functions[call.callee->value][arg]) {
                        const auto from = static_cast<__int128_t>(root.offset) + span.offset;
                        // Only use a disjointness proof inside the object.
                        // A larger displacement could wrap on a narrow target.
                        if (from < 0 || from + span.size > size ||
                            (from < start + field.bytes && from + span.size > start)) {
                            observe |= !span.store;
                            reload |= span.store;
                            definite |= span.definite && from >= 0 && from + span.size <= size &&
                                from <= start && from + span.size >= start + field.bytes;
                        }
                    }
                }
                if (!observe && !reload) continue;
                // Read effects of all aliases count, even if another
                // parameter overwrites the complete field on every path.
                if (definite && !observe && fixed != field.ops.end() &&
                    std::ranges::all_of(field.ops, [&](ValueId op) { return before(id, op); })) {
                    transfers_at.push_back({id, {}, function.values[fixed->value], true, true, false, true});
                    continue;
                }
                const auto initial = std::ranges::find_if(field.ops, [&](ValueId op) {
                    return store_kind(function.values[op.value].kind) && before(op, id);
                });
                const bool rebuild = initial == field.ops.end();
                if (rebuild && (fixed == field.ops.end() ||
                    std::ranges::none_of(transfers_at, [&](const Boundary& b) {
                        return b.seed && before(b.call, id);
                    }))) {
                    legal = false;
                    break;
                }
                const auto& write = function.values[(rebuild ? fixed : initial)->value];
                if (!captured && write.kind == K::PointerStore && analysis->call_may_write(call, access)) {
                    if (visits.empty()) visits = block_frequencies(managed, function, module, 1U << 20);
                    record_update = std::max(record_update, visits[at.value]);
                }
                transfers_at.push_back({id, {}, write, reload && !captured, false, false, rebuild});
            }
            const auto seeded = std::ranges::any_of(transfers_at, &Boundary::seed);
            if (!legal || (!seeded && (mixed || field.stores < 2 ||
                (field.stores * 2 >= field.ops.size() && transfers_at.size() == 1 &&
                 transfers_at.front().reload)))) continue;
            if (visits.empty()) visits = block_frequencies(managed, function, module, 1U << 20);
            const auto bytes = static_cast<unsigned>(field.bytes);
            const auto cost = [&](const ManagedValue& value, bool store) {
                return std::max(1U, subtarget.memory_access_instructions(options,
                    {bytes, access_alignment(function, module, target, value, field.type), store}));
            };
            unsigned transfers = 0;
            std::uint64_t seed_frequency = 0;
            __uint128_t updates = 0;
            __uint128_t saved = 0, added = 0;
            for (const auto& boundary : transfers_at) {
                const unsigned count = (boundary.seed ? 0U : cost(boundary.write, true)) +
                    (boundary.reload ? cost(boundary.write, false) : 0U);
                transfers += count;
                const auto frequency = visits[uses->definition_block(boundary.call)->value];
                if (boundary.seed) seed_frequency = std::max(seed_frequency, frequency);
                if (boundary.reload) updates += frequency;
                added += static_cast<__uint128_t>(frequency) * count;
            }
            unsigned removed = 0;
            std::uint64_t busiest = 0, hottest_store = 0;
            for (const auto id : field.ops) {
                const auto& op = function.values[id.value];
                const auto memory = cost(op, store_kind(op.kind));
                removed += memory;
                const auto frequency = visits[uses->definition_block(id)->value];
                if (store_kind(op.kind)) hottest_store = std::max(hottest_store, frequency);
                busiest = std::max(busiest, frequency);
                saved += static_cast<__uint128_t>(frequency) * memory;
            }
            // Split a record updated in place for a hotter use. Without
            // a measurable update, require one eliminated load per home
            // transfer, including reloads on paths rounded to zero.
            if ((seeded && hottest_store <= seed_frequency) || busiest <= record_update ||
                (!updates && field.ops.size() - field.stores < transfers)) continue;
            // Leave room for merge copies at competing definitions.
            if (saved <= added * 2 || (size_goal && removed <= transfers + field.stores + 1)) continue;
            if (!registers) registers = field_register_room(function, module, subtarget, options);
            if (!registers->weight) continue;
            const auto weight = registers->weight(*std::ranges::find_if(field.ops, [&](ValueId op) {
                return !store_kind(function.values[op.value].kind);
            }));
            const unsigned bank = weight[1] ? 1 : 0;
            const auto units = weight[bank];
            if (!units) continue;

            // Walk back from each read to the defining stores. A reload
            // ends a range. Other calls need preserved colors only for
            // a value that actually lives through them.
            std::vector<bool> defines(function.values.size());
            std::vector<bool> live(function.values.size());
            std::vector<bool> past(function.blocks.size());
            std::vector<std::pair<BlockId, std::size_t>> work;
            std::vector<ValueId> points;
            const auto use = [&](ValueId id) {
                const auto b = *uses->definition_block(id);
                const auto& list = function.blocks[b.value].values;
                work.emplace_back(b, std::ranges::find(list, id) - list.begin());
            };
            for (const auto id : field.ops) {
                if (store_kind(function.values[id.value].kind)) defines[id.value] = true;
                else use(id);
            }
            for (const auto& boundary : transfers_at) {
                if (!boundary.seed) use(boundary.call);
                defines[boundary.call.value] = boundary.reload;
            }
            unsigned spills = 0;
            std::uint64_t peak = 0;
            bool crosses_call = false;
            __uint128_t across_calls = 0;
            while (!work.empty()) {
                auto [b, pos] = work.back();
                work.pop_back();
                const auto& bb = function.blocks[b.value];
                bool through = true;
                while (pos) {
                    const auto id = bb.values[--pos];
                    if (defines[id.value] || live[id.value]) {
                        through = false;
                        break;
                    }
                    live[id.value] = true;
                    points.push_back(id);
                    crosses_call |= function.values[id.value].kind == K::Call;
                    if (registers->free[id.value][bank] >= units) continue;
                    if (function.values[id.value].kind == K::Call)
                        across_calls += visits[b.value];
                    else
                        peak = std::max(peak, visits[b.value]);
                }
                if (through) {
                    for (const auto pred : bb.predecessors) {
                        if (past[pred.value]) continue;
                        past[pred.value] = true;
                        work.emplace_back(pred, function.blocks[pred.value].values.size());
                    }
                }
            }
            // One home can span a nested loop without a use. Bound
            // the spill price there by the busiest actual reference.
            // If only calls overflow, the saved copy remains valid
            // through later calls: budget a store and their reloads.
            const bool carried = bank == 0 && target.cost_model.integer_spill_operand &&
                seeded && transfers_at.size() == 1 && field.stores == 1 && field.ops.size() == 2 &&
                before(transfers_at.front().call, field.ops.front()) && before(field.ops.front(), field.ops.back());
            if (peak || across_calls) {
                spills = 2 * units;
                // With one initial supply and no further observer,
                // the update can spill once across all intervening
                // calls. If the next use can take a memory operand,
                // charge at most a spill pair per update. Otherwise
                // keep the full price of the intervening pressure.
                if (carried) added += static_cast<__uint128_t>(hottest_store) * spills;
                else if (peak) added += std::max<__uint128_t>(std::min(peak, busiest), across_calls) * spills;
                else added += (across_calls + std::min<__uint128_t>(across_calls, busiest)) * units;
            }
            // When call saves outnumber observer updates, a mutable
            // value should fit between calls. For an initial store
            // and a single update it suffices to fit at the hottest
            // access: the spill home can span the colder blocks.
            const bool crowded = !carried && peak && (field.stores > 2 || peak >= busiest);
            // A mutable value split at several calls needs a register
            // at its hot accesses between them. Under a size goal also
            // allow for copies into and out of the competing ranges.
            const bool split = transfers_at.size() > 1 && updates;
            const auto copies = (split ? 2 * field.stores : field.stores + 1) +
                                (crosses_call ? 2 * units : 0);
            const bool accept = saved > added && (!updates || !crowded || across_calls <= updates) &&
                (!split || peak < busiest) &&
                (!size_goal || (!spills && removed > transfers + copies));
            if (!accept) continue;
            for (const auto id : points) {
                auto& free = registers->free[id.value][bank];
                free -= std::min(free, units);
            }
            ManagedSlot cell;
            cell.id = {static_cast<std::uint32_t>(function.slots.size())};
            cell.type = field.type;
            cell.location = slot.location;
            changed = true;
            for (auto& boundary : transfers_at) {
                boundary.cell = cell.id;
                plans.push_back(std::move(boundary));
            }
            for (auto id : field.ops) {
                auto& op = function.values[id.value];
                const auto store = store_kind(op.kind);
                if (store && module.type(slot.type).kind != hir::Type::Kind::Record)
                    keep_departing_assignment(function, *uses->definition_block(id), id, slot.id, field.bytes == size);
                ManagedValue scalar;
                scalar.id = id;
                scalar.kind = store ? K::Store : K::Load;
                scalar.type = op.type;
                scalar.location = op.location;
                scalar.inline_site = op.inline_site;
                scalar.slot = cell.id;
                if (store) scalar.operands = {op.operands.back()};
                scalar.effect_input = op.effect_input;
                scalar.effect_output = op.effect_output;
                op = std::move(scalar);
            }
            function.slots.push_back(std::move(cell));
        }
    }
    if (!changed) return false;
    for (auto& plan : plans) {
        auto& list = function.blocks[uses->definition_block(plan.call)->value].values;
        auto pos = std::ranges::find(list, plan.call);
        const auto append = [&](ManagedValue op) {
            op.id = {static_cast<std::uint32_t>(function.values.size())};
            op.location = function.values[plan.call.value].location;
            op.inline_site = function.values[plan.call.value].inline_site;
            op.effect_input.reset();
            op.effect_output.reset();
            pos = list.insert(pos, op.id) + 1;
            function.values.push_back(std::move(op));
            return function.values.back().id;
        };
        ManagedValue load;
        load.kind = K::Load;
        load.slot = plan.cell;
        load.type = function.slots[plan.cell.value].type;
        if (plan.rebuild && !plan.zero) {
            const auto address = [&](auto&& self, ValueId id) -> ValueId {
                auto op = function.values[id.value];
                if (op.kind != K::SlotAddress) {
                    op.operands.front() = self(self, op.operands.front());
                    if (op.kind == K::IndexedAddress)
                        op.operands[1] = append(function.values[op.operands[1].value]);
                }
                return append(std::move(op));
            };
            plan.write.operands.front() = address(address, plan.write.operands.front());
        }
        if (!plan.seed) {
            plan.write.operands.back() = append(load);
            append(plan.write);
        }
        if (plan.reload) {
            ++pos;
            load.slot = plan.write.slot;
            if (plan.zero) {
                const auto& type = module.type(load.type);
                const bool floating = type.kind == hir::Type::Kind::Builtin &&
                    type.builtin >= BuiltinType::F32 && type.builtin <= BuiltinType::Fptr;
                load.kind = floating ? K::ConstantFloating : K::ConstantInteger;
                load.slot.reset();
            } else if (plan.write.kind == K::PointerStore) {
                load.kind = K::PointerLoad;
                load.operands = {plan.write.operands.front()};
                load.memory_alignment = plan.write.memory_alignment;
            }
            ManagedValue store;
            store.kind = K::Store;
            store.type = plan.write.type;
            store.slot = plan.cell;
            store.operands = {append(load)};
            append(store);
        }
    }
    chain_effects(function);
    promote_scalar_slots(function, module);
    return true;
}

bool scalarize_local_records(ManagedFunction& function, hir::Module& module,
                             const Subtarget& subtarget) {
    return scalarize_records(function, module, subtarget, {});
}

namespace {

// A record that a call takes from memory or leaves there passes through a
// local record in the pieces of the interface. Scalar replacement then keeps
// the pieces in the registers where they arrive or belong.
class BoundaryRecords {
public:
    BoundaryRecords(ManagedFunction& function, hir::Module& module, const Subtarget& subtarget,
                    const CompilerOptions& options)
        : function_(function), module_(module), target_(subtarget.target()), subtarget_(subtarget), options_(options) {}

    // `returned_calls`: whether a result that the function returns at once
    // passes through too; a target whose sibling calls carry records keeps it.
    bool run(const RecordCallPieces& results, const RecordCallArgumentPieces& arguments,
             std::span<const RecordRegisterPiece> returns, bool returned_calls) {
        const UseLists uses(function_);
        const AccessAnalysis analysis(function_, module_, target_);
        const auto local = [&](const ManagedValue& access) {
            const auto memory = analysis.access(access);
            return memory && memory->address.base == MemoryAddress::Base::Slot && !memory->address.index &&
                local_scalar_record(module_, function_.slots[memory->address.id], analysis);
        };
        for (std::uint32_t id = 0, count = static_cast<std::uint32_t>(function_.values.size()); id < count; ++id) {
            if (function_.values[id].kind != ValueKind::Call || function_.values[id].must_tail || !uses.definition_block({id}))
                continue;
            const auto signature = hir::call_signature(module_, function_.values[id].callee, function_.values[id].call_signature);
            if (!signature || hir::manual_interface(*signature) ||
                (function_.values[id].callee && module_.function(*function_.values[id].callee).naked)) continue;
            receive({id}, results, uses, local, !returns.empty(), returned_calls);
            for (std::size_t index = 0; index < function_.values[id].call_arguments.size(); ++index) {
                if (index < signature->parameters.size() && signature->parameters[index].mode != ParameterMode::In) continue;
                deliver({id}, index, arguments, uses, analysis, local);
            }
        }
        for (auto& block : function_.blocks) {
            auto& end = block.terminator;
            if (returns.empty() || end.kind != TerminatorKind::Return || !end.value || end.in_memory) continue;
            const auto source = unqualified(*end.value);
            const auto value = function_.values[source.value];
            if (!copied_record(module_, value.type)) continue;
            if (load_kind(value.kind)) {
                if (sole_chain(*end.value, std::nullopt, uses)) split_load(source, returns, local);
                continue;
            }
            if (value.kind != ValueKind::Parameter) continue;
            const auto home = parameter_home(value, uses, analysis);
            if (!home) continue;
            const auto plan = units(returns, slot_alignment(*home), false);
            if (plan.empty()) continue;
            end.value = through_slot(*home, value, plan, function_.result_type, value, last_[block.id.value]);
        }
        if (before_.empty() && after_.empty() && last_.empty()) return false;
        // Rewrite only consumers. The snapshot store still takes the
        // original call and all uses above refer to the old graph.
        if (!forwarded_.empty())
            for (auto& value : function_.values)
                if (value.kind == ValueKind::Call) forwarded_.rewrite(value);
        for (auto& block : function_.blocks) {
            std::vector<ValueId> values;
            for (const auto id : block.values) {
                if (const auto found = before_.find(id.value); found != before_.end())
                    values.insert(values.end(), found->second.begin(), found->second.end());
                if (!removed_.contains(id.value)) values.push_back(id);
                if (const auto found = after_.find(id.value); found != after_.end())
                    values.insert(values.end(), found->second.begin(), found->second.end());
            }
            if (const auto found = last_.find(block.id.value); found != last_.end())
                values.insert(values.end(), found->second.begin(), found->second.end());
            block.values = std::move(values);
        }
        // A call boundary may have replaced a whole record by its
        // parts. Re-anchor assignments before removing the old values.
        refresh_debug_bindings(function_);
        remove_effectful_values(function_, removed_);
        chain_effects(function_);
        return true;
    }

private:
    ValueId unqualified(ValueId id) const {
        for (;;) {
            const auto& value = function_.values[id.value];
            if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret || value.operands.size() != 1 ||
                module_.type(function_.values[value.operands[0].value].type).record != module_.type(value.type).record)
                return id;
            id = value.operands[0];
        }
    }

    // The cell of a record parameter, if the body never changes it.
    std::optional<SlotId> parameter_home(const ManagedValue& parameter, const UseLists& uses,
                                         const AccessAnalysis& analysis) const {
        const auto slot = std::ranges::find_if(function_.slots, [&](const ManagedSlot& candidate) {
            return candidate.source_parameter == parameter.parameter_index;
        });
        if (slot == function_.slots.end() || slot->is_volatile || slot->physical_location || slot->live_on_return ||
            slot->rounded_alignment || parameter.parameter_address || parameter.parameter_memory ||
            parameter.parameter_byte_offset || analysis.addressed(slot->id)) return std::nullopt;
        for (const auto& value : function_.values) {
            if (!uses.definition_block(value.id) || !store_kind(value.kind)) continue;
            const auto access = analysis.access(value);
            if (access && access->address.base == MemoryAddress::Base::Slot && access->address.id == slot->id.value &&
                unqualified(value.operands[stored_operand(value)]) != parameter.id) return std::nullopt;
        }
        return slot->id;
    }

    // Copies a parameter's cell to a local record and reads that.
    ValueId through_slot(SlotId from, const ManagedValue& parameter, std::span<const MemoryUnit> plan, hir::TypeId type,
                         const ManagedValue& like, std::vector<ValueId>& list) {
        const auto& entry = function_.blocks[function_.entry.value].values;
        const bool initialized = std::ranges::any_of(entry, [&](ValueId id) {
            const auto& value = function_.values[id.value];
            return value.kind == ValueKind::Store && value.slot == from;
        });
        if (!initialized && homes_.insert(from.value).second) {
            // No load needed the parameter in its cell before.
            const auto last = std::ranges::find_if(entry | std::views::reverse, [&](ValueId id) {
                return function_.values[id.value].kind == ValueKind::Parameter;
            });
            add(slot_access(from, parameter.id), parameter, after_[last->value]);
        }
        const auto slot = add_slot(type, like);
        const auto source = bytes_of(slot_access(from, std::nullopt), list);
        const auto to = bytes_of(slot_access(slot, std::nullopt), list);
        copy(source, slot_alignment(from), to, slot_alignment(slot), plan, like, list);
        const auto read = add(slot_access(slot, std::nullopt), like, list);
        if (function_.values[read.value].type == type) return read;
        return add(make_cast(function_, module_, type, CastOperation::Reinterpret, read), like, list);
    }

    // One access for each piece, or for each power of two of a piece of
    // another size, if the target has it at the alignment of the memory.
    std::vector<MemoryUnit> units(std::span<const RecordRegisterPiece> pieces, unsigned alignment, bool store) const {
        std::vector<MemoryUnit> result;
        const auto floating_cost = target_.cost_model.floating_copy_access;
        for (const auto& piece : pieces) {
            const bool vector = module_.type(piece.type).kind == hir::Type::Kind::Vector;
            for (unsigned at = 0; at < piece.bytes;) {
                const auto bytes = std::bit_floor(piece.bytes - at);
                const auto known = aligned_at(alignment, piece.offset + at);
                const bool floating = floating_copy_type(module_, piece.type) && floating_cost &&
                    floating_cost(subtarget_, bytes, known) != 0;
                if (!floating && !subtarget_.memory_access_instructions(options_, {bytes, known, store, vector})) return {};
                result.push_back({piece.offset + at, bytes, vector, floating});
                if (vector) result.back().field = piece.type;
                at += bytes;
            }
        }
        return result;
    }

    ValueId add(ManagedValue value, const ManagedValue& like, std::vector<ValueId>& list) {
        value.id = ValueId{static_cast<std::uint32_t>(function_.values.size())};
        value.location = like.location;
        value.inline_site = like.inline_site;
        list.push_back(value.id);
        function_.values.push_back(std::move(value));
        return list.back();
    }

    SlotId add_slot(hir::TypeId type, const ManagedValue& like) {
        ManagedSlot slot;
        slot.id = SlotId{static_cast<std::uint32_t>(function_.slots.size())};
        slot.location = like.location;
        slot.type = module_.unqualified(type);
        slot.name = "$boundary";
        slot.address_taken = true;
        function_.slots.push_back(slot);
        return slot.id;
    }

    // The bytes that a record load or store accesses.
    ValueId bytes_of(const ManagedValue& access, std::vector<ValueId>& list) {
        ManagedValue address;
        if (access.slot) {
            function_.slots[access.slot->value].address_taken = true;
            address.kind = ValueKind::SlotAddress;
            address.type = module_.pointer_to(function_.slots[access.slot->value].type);
            address.slot = access.slot;
        } else if (access.object) {
            address.kind = ValueKind::GlobalAddress;
            address.type = module_.pointer_to(module_.object(*access.object).type);
            address.object = access.object;
        } else if (access.kind == ValueKind::IndexedLoad) {
            address.kind = ValueKind::IndexedAddress;
            address.type = function_.values[access.operands[0].value].type;
            address.operands = access.operands;
        }
        const auto base = address.operands.empty() && !address.slot && !address.object
            ? access.operands[0] : add(std::move(address), access, list);
        return cast(base, *module_.builtin(BuiltinType::U8), access, list);
    }

    ValueId cast(ValueId pointer, hir::TypeId pointee, const ManagedValue& like, std::vector<ValueId>& list) {
        const auto type = module_.pointer_to(pointee, module_.type(function_.values[pointer.value].type).address_space);
        if (function_.values[pointer.value].type == type) return pointer;
        return add(make_cast(function_, module_, type, CastOperation::Reinterpret, pointer), like, list);
    }

    void copy(ValueId from, unsigned from_alignment, ValueId to, unsigned to_alignment,
              std::span<const MemoryUnit> units, const ManagedValue& like, std::vector<ValueId>& list) {
        for (const auto& unit : units) {
            const auto type = memory_unit_type(module_, unit);
            const auto at = [&](ValueId base) {
                if (unit.offset != 0) {
                    ManagedValue offset;
                    offset.kind = ValueKind::ConstantInteger;
                    offset.type = *module_.builtin(BuiltinType::Uptr);
                    offset.integer = unit.offset;
                    ManagedValue address;
                    address.kind = ValueKind::IndexedAddress;
                    address.type = function_.values[base.value].type;
                    address.operands = {base, add(std::move(offset), like, list)};
                    base = add(std::move(address), like, list);
                }
                return cast(base, type, like, list);
            };
            ManagedValue load;
            load.kind = ValueKind::PointerLoad;
            load.type = type;
            load.operands = {at(from)};
            load.memory_alignment = aligned_at(from_alignment, unit.offset);
            const auto value = add(std::move(load), like, list);
            ManagedValue store;
            store.kind = ValueKind::PointerStore;
            store.type = *module_.builtin(BuiltinType::Void);
            store.operands = {at(to), value};
            store.memory_alignment = aligned_at(to_alignment, unit.offset);
            (void)add(std::move(store), like, list);
        }
    }

    unsigned slot_alignment(SlotId slot) const {
        return static_cast<unsigned>(hir::layout_alignment(module_, function_.slots[slot.value].type, target_).value_or(1));
    }

    ManagedValue slot_access(SlotId slot, std::optional<ValueId> stored) const {
        ManagedValue access;
        access.kind = stored ? ValueKind::Store : ValueKind::Load;
        access.type = stored ? *module_.builtin(BuiltinType::Void) : function_.slots[slot.value].type;
        access.slot = slot;
        if (stored) access.operands = {*stored};
        return access;
    }

    // The stores, returns and arguments that share a call's result.
    template <typename Local>
    void receive(ValueId id, const RecordCallPieces& classify, const UseLists& uses, const Local& local,
                 bool returned, bool returned_calls) {
        const auto call = function_.values[id.value];
        if (call.slot || call.register_record_result() || !copied_record(module_, call.type)) return;
        std::vector<ValueId> pending{id}, stores, conversions, forwarded;
        std::vector<BlockId> ends;
        for (std::size_t next = 0; next < pending.size(); ++next) {
            for (const auto& use : uses.uses(pending[next])) {
                if (returned && use.kind == UseKind::Terminator &&
                    function_.blocks[use.block.value].terminator.kind == TerminatorKind::Return) {
                    ends.push_back(use.block);
                    continue;
                }
                if (!use.user) return;
                const auto& user = function_.values[use.user->value];
                if (user.kind == ValueKind::Call && !user.must_tail) {
                    // The operand and the argument describe the same use.
                    if (use.kind == UseKind::Operand) continue;
                    const auto signature = hir::call_signature(module_, user.callee, user.call_signature);
                    if (use.kind != UseKind::CallArgument || !signature || hir::manual_interface(*signature) ||
                        (user.callee && module_.function(*user.callee).naked) ||
                        (use.index < signature->parameters.size() &&
                         signature->parameters[use.index].mode != ParameterMode::In) ||
                        user.call_arguments[use.index].in_memory ||
                        user.call_arguments[use.index].native_piece_count) return;
                    if (forwarded.empty() || forwarded.back() != pending[next]) forwarded.push_back(pending[next]);
                    continue;
                }
                if (use.kind != UseKind::Operand) return;
                if (user.kind == ValueKind::Cast && user.cast == CastOperation::Reinterpret &&
                    module_.type(user.type).record == module_.type(call.type).record) {
                    pending.push_back(user.id);
                    conversions.push_back(user.id);
                } else if (store_kind(user.kind) && use.index == stored_operand(user) && !user.is_volatile_access &&
                           !user.partial_update_read && !user.copy_out_read) {
                    stores.push_back(user.id);
                } else {
                    return;
                }
            }
        }
        if (stores.empty() && ends.empty()) return;
        // A call whose result is only returned can become a sibling call.
        if (stores.empty() && forwarded.empty() && !returned_calls) return;
        // A sole local store already matches record_call_writes.
        if (stores.size() == 1 && ends.empty() && forwarded.empty() &&
            local(function_.values[stores.front().value])) return;
        const auto pieces = classify(call);
        if (pieces.empty()) return;
        std::vector<std::vector<MemoryUnit>> plans;
        std::vector<unsigned> alignments;
        for (const auto store : stores) {
            alignments.push_back(access_alignment(function_, module_, target_, function_.values[store.value], call.type));
            plans.push_back(units(pieces, alignments.back(), true));
            if (plans.back().empty()) return;
        }
        const auto slot = add_slot(call.type, call);
        auto& capture = after_[id.value];
        add(slot_access(slot, id), call, capture);
        // The argument shares the captured pieces even when evaluating
        // another argument calls a function or changes the destination.
        if (!forwarded.empty()) {
            const auto read = add(slot_access(slot, std::nullopt), call, capture);
            for (const auto source : forwarded) {
                const auto type = function_.values[source.value].type;
                forwarded_.add(source, type == function_.values[read.value].type ? read :
                    add(make_cast(function_, module_, type, CastOperation::Reinterpret, read), call, capture));
            }
        }
        for (std::size_t index = 0; index < stores.size(); ++index) {
            const auto store = function_.values[stores[index].value];
            auto& list = before_[store.id.value];
            const auto from = bytes_of(slot_access(slot, std::nullopt), list);
            const auto to = bytes_of(store, list);
            copy(from, slot_alignment(slot), to, alignments[index], plans[index], store, list);
            removed_.insert(store.id.value);
        }
        for (const auto end : ends) {
            auto& list = last_[end.value];
            auto read = add(slot_access(slot, std::nullopt), call, list);
            if (function_.values[read.value].type != function_.result_type)
                read = add(make_cast(function_, module_, function_.result_type, CastOperation::Reinterpret, read), call, list);
            function_.blocks[end.value].terminator.value = read;
        }
        for (const auto conversion : conversions) removed_.insert(conversion.value);
    }

    // The load of a record that only this argument reads, or a parameter.
    template <typename Local>
    void deliver(ValueId id, std::size_t index, const RecordCallArgumentPieces& classify, const UseLists& uses,
                 const AccessAnalysis& analysis, const Local& local) {
        const auto& call = function_.values[id.value];
        const auto argument = call.call_arguments[index];
        if (!argument.value || argument.in_memory || argument.native_piece_count || !copied_record(module_, argument.type) ||
            std::ranges::count(call.call_arguments, argument.value, &CallArgument::value) != 1) return;
        if (const auto parameter = function_.values[unqualified(*argument.value).value];
            parameter.kind == ValueKind::Parameter) {
            const auto home = parameter_home(parameter, uses, analysis);
            if (!home) return;
            const auto plan = units(classify(function_.values[id.value], index), slot_alignment(*home), false);
            if (plan.empty()) return;
            const auto like = function_.values[id.value];
            const auto read = through_slot(*home, parameter, plan, argument.type, like, before_[id.value]);
            auto& target = function_.values[id.value];
            std::size_t operand = target.call_signature.has_value();
            for (std::size_t before = 0; before < index; ++before)
                operand += target.call_arguments[before].value.has_value();
            target.operands[operand] = read;
            target.call_arguments[index].value = read;
            return;
        }
        if (sole_chain(*argument.value, id, uses))
            split_load(unqualified(*argument.value), classify(call, index), local);
    }

    // Whether only `user`, or the end of a block, reads the record behind
    // `value`, and only this value each of its conversions.
    bool sole_chain(ValueId value, std::optional<ValueId> user, const UseLists& uses) const {
        for (const auto source = unqualified(value);; user = std::exchange(value, function_.values[value.value].operands[0])) {
            const auto& list = uses.uses(value);
            if (std::ranges::any_of(list, [&](const ValueUse& use) { return use.user != user; }) ||
                (!user && list.size() != 1)) return false;
            if (value == source) return true;
        }
    }

    // Loads a record in the pieces of the interface that takes it.
    template <typename Local>
    void split_load(ValueId source, std::span<const RecordRegisterPiece> pieces, const Local& local) {
        const auto load = function_.values[source.value];
        if (!load_kind(load.kind) || load.is_volatile_access || local(load)) return;
        const auto alignment = access_alignment(function_, module_, target_, load, load.type);
        const auto plan = units(pieces, alignment, false);
        if (plan.empty()) return;
        const auto slot = add_slot(load.type, load);
        auto& list = before_[source.value];
        const auto from = bytes_of(load, list);
        const auto to = bytes_of(slot_access(slot, std::nullopt), list);
        copy(from, alignment, to, slot_alignment(slot), plan, load, list);
        auto read = slot_access(slot, std::nullopt);
        read.id = load.id;
        read.type = load.type;
        read.location = load.location;
        read.inline_site = load.inline_site;
        read.effect_input = load.effect_input;
        read.effect_output = load.effect_output;
        function_.values[source.value] = std::move(read);
    }

    ManagedFunction& function_;
    hir::Module& module_;
    const TargetInfo& target_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    // Added values around a value, and at the end of a block.
    std::unordered_map<std::uint32_t, std::vector<ValueId>> before_, after_, last_;
    std::unordered_set<std::uint32_t> removed_, homes_;
    ValueReplacements forwarded_;
};

} // namespace

bool scalarize_record_boundaries(ManagedFunction& function, hir::Module& module,
                                 const Subtarget& subtarget, const CompilerOptions& options,
                                 std::span<const RecordRegisterPiece> returns,
                                 const RecordCallPieces& results, const RecordCallArgumentPieces& arguments,
                                 bool returned_calls) {
    const auto& entity = module.function(function.source);
    if (entity.naked || hir::manual_interface(entity)) return false;
    if (!copied_record(module, function.result_type)) returns = {};
    const bool calls = std::ranges::any_of(function.values, [&](const ManagedValue& call) {
        return call.kind == ValueKind::Call && !call.must_tail &&
            (copied_record(module, call.type) ||
             std::ranges::any_of(call.call_arguments, [&](const CallArgument& arg) {
                 return arg.value && !arg.in_memory && copied_record(module, arg.type);
             }));
    });
    if (returns.empty() && !calls) return false;
    if (!allows_slot_phis(function, module)) return false;
    const bool joined = options.register_allocation && joins_records(function, module) &&
        AggregateCopyExpansion(function, module, subtarget, options).join_register_results(returns, results);
    const bool placed =
        BoundaryRecords(function, module, subtarget, options).run(results, arguments, returns, returned_calls);
    return scalarize_records(function, module, subtarget, returns, calls ? &results : nullptr,
                             calls ? &arguments : nullptr) || placed || joined;
}

RecordResultCaptures record_result_captures(const ManagedFunction& function) {
    RecordResultCaptures captures;
    for (const auto& value : function.values)
        if (value.kind == ValueKind::RecordResultPiece)
            captures[value.operands.front().value].emplace_back(static_cast<unsigned>(value.integer), value.id);
    for (auto& [call, pieces] : captures)
        std::ranges::sort(pieces, {}, &std::pair<unsigned, ValueId>::first);
    return captures;
}

bool lower_record_parameters(ManagedFunction& function, hir::Module& module,
                             const Subtarget& subtarget, const CompilerOptions& options,
                             const std::vector<ArgumentAssignment>& arguments,
                             const RecordPieceBankFor& bank_for, const RecordArgumentFilter& reads) {
    const auto& entity = module.function(function.source);
    if (entity.naked || hir::manual_interface(entity)) return false;
    const auto record_parameter = [&](const ManagedSlot& slot) {
        return slot.source_parameter && !slot.is_volatile && !slot.physical_location &&
            copied_record(module, slot.type);
    };
    if (std::ranges::none_of(function.slots, record_parameter)) return false;

    const auto& target = subtarget.target();
    const AccessAnalysis analysis(function, module, target);
    const UseLists uses(function);
    std::unordered_set<std::uint32_t> removed;
    std::vector<ValueId> captures;
    std::unordered_map<std::uint32_t, std::vector<ValueId>> at_reads;
    ValueReplacements replacements;
    bool changed = false;

    struct ParameterUses {
        std::vector<ValueId> slot_values;
        std::vector<std::pair<ValueId, MemoryAccess>> accesses;
    };
    std::vector<ParameterUses> parameter_uses(function.slots.size());
    bool mandatory_tail = false;
    bool forward_parameters = false;
    for (const auto& value : function.values) {
        if (value.must_tail) mandatory_tail = true;
        for (const auto& argument : value.call_arguments)
            if (argument.cell) parameter_uses[argument.cell->value].slot_values.push_back(value.id);
        if (value.slot && record_parameter(function.slots[value.slot->value]))
            parameter_uses[value.slot->value].slot_values.push_back(value.id);
        if (!options.tree_sra || (!load_kind(value.kind) && !store_kind(value.kind))) continue;
        const auto access = [&] {
            if (!value.is_volatile_access) return analysis.access(value);
            auto ordinary = value;
            ordinary.is_volatile_access = false;
            return analysis.access(ordinary);
        }();
        if (access && access->address.base == MemoryAddress::Base::Slot &&
            record_parameter(function.slots[access->address.id]))
            parameter_uses[access->address.id].accesses.emplace_back(value.id, *access);
    }
    for (const auto& slot : function.slots) {
        if (!record_parameter(slot)) continue;
        const auto& [slot_values, accesses] = parameter_uses[slot.id.value];
        const auto index = *slot.source_parameter;
        if (index >= arguments.size() || index >= function.parameters.size() ||
            entity.parameters[index].mode != ParameterMode::In) continue;
        const auto parameter = function.parameters[index];
        const auto& assignment = arguments[index];
        // An indirect record arrives as one pointer to all of its bytes.
        const bool indirect = assignment.indirect && assignment.pieces.size() == 1 &&
            assignment.pieces.front().value_bit_offset == 0;
        const auto drop_home = [&] {
            auto& root = function.values[parameter.value];
            root.parameter_unused = !indirect;
            root.parameter_fields = true;
            if (indirect) {
                root.parameter_address = true;
                root.type = module.pointer_to(*module.builtin(BuiltinType::U8));
            }
        };
        if (!assignment.pieces.empty() && uses.uses(parameter).empty()) {
            drop_home();
            function.slots[slot.id.value].source_parameter.reset();
            changed = true;
            continue;
        }
        std::optional<ValueId> initialization;
        std::vector<ValueId> chain;
        auto source = parameter;
        // The incoming value belongs only to the parameter's initialization.
        for (;;) {
            const auto& readers = uses.uses(source);
            if (readers.size() != 1 || !readers.front().user ||
                readers.front().kind != UseKind::Operand) break;
            const auto id = *readers.front().user;
            const auto& value = function.values[id.value];
            if (value.kind == ValueKind::Store && value.slot == slot.id) {
                initialization = id;
                break;
            }
            if (value.kind != ValueKind::Cast || value.cast != CastOperation::Reinterpret ||
                module.type(value.type).record != module.type(slot.type).record) break;
            chain.push_back(id);
            source = id;
        }
        if (assignment.pieces.empty()) continue;
        const auto alignment = natural_alignment_of(module, slot.type, target);
        // A mandatory tail transfer may overwrite the incoming area.
        const auto required = std::max({alignment, slot.minimum_alignment,
            static_cast<unsigned>(hir::layout_alignment(module, slot.type, target).value_or(1))});
        const bool stack = options.tree_sra && !mandatory_tail && !slot.rounded_alignment &&
            assignment.stack_object_alignment >= required;
        const bool owned = stack || (indirect && !assignment.pieces.front().callee_copies &&
            assignment.pieces.front().indirect_value_bits ==
                module.record(*module.type(slot.type).record).size * 8U);
        if (!initialization) {
            // Redundant load elimination can forward the entry value
            // straight to a call or return. Recover its memory source.
            if (!owned || !options.tree_sra || mandatory_tail ||
                !std::ranges::all_of(uses.uses(parameter), [&](const ValueUse& use) {
                    return use.kind == UseKind::Terminator ||
                        (use.user && function.values[use.user->value].kind == ValueKind::Call);
                })) continue;
            auto& root = function.values[parameter.value];
            ManagedValue load;
            load.kind = ValueKind::PointerLoad;
            load.type = root.type;
            load.location = root.location;
            load.operands = {parameter};
            load.id = {static_cast<std::uint32_t>(function.values.size())};
            root.type = module.pointer_to(slot.type);
            root.parameter_address = true;
            root.parameter_stack_address = stack;
            for (const auto& use : uses.uses(parameter))
                rewrite_recorded_use(function, use, parameter, load.id);
            captures.push_back(load.id);
            function.values.push_back(std::move(load));
            function.slots[slot.id.value].source_parameter.reset();
            changed = forward_parameters = true;
            continue;
        }
        // A run of bytes of one ABI piece, of power-of-two size.
        struct Unit {
            std::uint64_t offset;
            unsigned bytes;
            const ValuePiece* piece;
        };
        struct Read {
            ValueId load;
            std::vector<Unit> units;
        };
        std::vector<Read> loads;
        bool relocatable = true;
        bool written = false;
        for (const auto id : slot_values) {
            if (id == initialization) continue;
            switch (function.values[id.value].kind) {
            case ValueKind::SlotAddress: case ValueKind::Load:
            case ValueKind::LifetimeStart: case ValueKind::LifetimeEnd:
                break;
            case ValueKind::Store:
                written = true;
                break;
            default:
                relocatable = false;
                break;
            }
        }
        // Capture each register piece once, using its bank when possible.
        const auto register_piece = [](const ValuePiece& piece) {
            return piece.location.kind == LocationKind::Register && piece.indirect_value_bits == 0;
        };
        const bool big = target.data_layout.byte_order == ByteOrder::Big;
        const auto carrier = [&](const ValuePiece& piece) {
            // The final field of a three-float record can occupy just the
            // low word of its floating register. Capture that view directly.
            if (!big && piece.value_bits == 32 && piece.carrier_bits == 64 &&
                bank_for(piece) == RecordPieceBank::PackedFloating) return 32U;
            return std::bit_ceil(std::max(32U, static_cast<unsigned>(piece.carrier_bits)));
        };
        const auto floating_piece = [&](const ValuePiece& piece) {
            const auto bank = bank_for(piece);
            return (bank == RecordPieceBank::Floating || bank == RecordPieceBank::PackedFloating) &&
                piece.value_bits == carrier(piece) && (piece.value_bits == 32 || piece.value_bits == 64);
        };
        const auto vector_piece = [&](const ValuePiece& piece) {
            return register_piece(piece) && piece.value_bits == 128 && piece.carrier_bits == 128 &&
                bank_for(piece) == RecordPieceBank::Vector;
        };
        bool scalar = options.tree_sra && relocatable && !written && !analysis.addressed(slot.id);
        for (const auto& [id, access] : accesses) {
            if (!scalar) break;
            const auto& value = function.values[id.value];
            if (id == initialization || removed.contains(id.value)) continue;
            const auto& type = module.type(value.type);
            const bool ordinary = load_kind(value.kind) && !value.is_volatile_access &&
                !type.is_atomic && type.kind != hir::Type::Kind::Record &&
                type.kind != hir::Type::Kind::Array &&
                (type.kind == hir::Type::Kind::Vector ? access.size == 16
                 : access.size <= subtarget.integer_register_bits() / 8U);
            const auto offset = access.address.offset;
            if (!ordinary || access.address.index || offset < 0) { scalar = false; break; }
            Read read{id, {}};
            const auto end = static_cast<std::uint64_t>(offset) + access.size;
            for (auto byte = static_cast<std::uint64_t>(offset); byte < end;) {
                // A byte that no piece carries is padding the ABI leaves out.
                const auto* piece = record_parameter_piece(assignment.pieces,
                    static_cast<std::uint32_t>(byte), 1, nullptr, {});
                if (!piece || piece->value_bit_offset % 8U != 0 || piece->value_bits % 8U != 0 ||
                    piece->indirect_value_bits % 8U != 0 || (piece->indirect_value_bits != 0) != indirect ||
                    (register_piece(*piece) && !floating_piece(*piece) && !vector_piece(*piece) &&
                     carrier(*piece) > subtarget.integer_register_bits()) ||
                    ((type.kind == hir::Type::Kind::Vector || vector_piece(*piece)) &&
                     (!vector_piece(*piece) || byte != static_cast<std::uint64_t>(offset) ||
                      (byte - piece->value_bit_offset / 8U) % access.size != 0 ||
                      end > (piece->value_bit_offset + piece->value_bits) / 8U ||
                      !std::has_single_bit(access.size) ||
                      (type.kind != hir::Type::Kind::Vector && type.kind != hir::Type::Kind::Builtin)))) {
                    scalar = false;
                    break;
                }
                const auto piece_end = (piece->value_bit_offset +
                    (piece->indirect_value_bits ? piece->indirect_value_bits : piece->value_bits)) / 8U;
                unsigned bytes = static_cast<unsigned>(std::bit_floor(std::min(end, std::uint64_t{piece_end}) - byte));
                if (!register_piece(*piece)) bytes = std::min(bytes, aligned_at(alignment, byte));
                read.units.push_back({byte, bytes, piece});
                byte += bytes;
            }
            loads.push_back(std::move(read));
        }
        // The ABI already provides a contiguous home for a complete
        // stack argument. Keep its typed loads visible to SLP instead of
        // splitting each field into a separate integer capture. The packer
        // checks the offsets and prices the actual groups it can load.
        if (scalar && stack && options.tree_slp_vectorize && options.optimize_for == OptimizationGoal::Speed &&
            loads.size() >= 4 && preferred_vector_bits(subtarget, options, true, 32) >= 128 &&
            std::ranges::all_of(loads, [&](const Read& read) {
                const auto type = function.values[read.load.value].type;
                return read.units.size() == 1 && floating_copy_type(module, type) &&
                       module.type(type).builtin == BuiltinType::F32;
            })) scalar = false;
        removed.insert(initialization->value);
        for (const auto id : chain) removed.insert(id.value);
        if (scalar) {
            drop_home();
            const auto entry_location = function.values[parameter.value].location;
            const auto append = [&](std::vector<ValueId>& list, SourceLocation location, ManagedValue value) {
                value.id = {static_cast<std::uint32_t>(function.values.size())};
                value.location = location;
                list.push_back(value.id);
                function.values.push_back(std::move(value));
                return function.values.back().id;
            };
            const auto unsigned_type = [&](unsigned bytes) {
                return *module.builtin(bytes == 1 ? BuiltinType::U8 : bytes == 2 ? BuiltinType::U16
                    : bytes == 4 ? BuiltinType::U32 : BuiltinType::U64);
            };
            const auto constant = [](auto type, std::uint64_t integer) {
                ManagedValue value;
                value.kind = ValueKind::ConstantInteger;
                value.type = type;
                value.integer = integer;
                return value;
            };
            const auto binary = [](BinaryOperation operation, auto type, ValueId left, ValueId right) {
                ManagedValue value;
                value.kind = ValueKind::Binary;
                value.binary = operation;
                value.type = type;
                value.operands = {left, right};
                return value;
            };
            const auto cast = [&](CastOperation operation, auto type, ValueId operand) {
                return make_cast(function, module, type, operation, operand);
            };
            const auto pointer_load = [&](std::vector<ValueId>& list, SourceLocation location,
                                          const Unit& unit, hir::TypeId type) {
                auto address = parameter;
                if (unit.offset) {
                    const auto displacement = append(list, location,
                        constant(*module.builtin(BuiltinType::Uptr), unit.offset));
                    ManagedValue indexed;
                    indexed.kind = ValueKind::IndexedAddress;
                    indexed.type = function.values[parameter.value].type;
                    indexed.operands = {parameter, displacement};
                    address = append(list, location, std::move(indexed));
                }
                if (unit.bytes != 1) {
                    address = append(list, location, cast(CastOperation::Reinterpret,
                        module.pointer_to(type), address));
                }
                ManagedValue load;
                load.kind = ValueKind::PointerLoad;
                load.type = type;
                load.operands = {address};
                return append(list, location, std::move(load));
            };
            // Entry captures: whole register pieces, and the units a callee-copy
            // snapshot takes before the body can change the caller's object.
            std::unordered_map<std::uint64_t, ValueId> entry_parts;
            std::map<std::pair<unsigned, std::uint32_t>, ValueId> vector_parts;
            for (const auto& read : loads) {
                const auto load = function.values[read.load.value];
                auto& here = at_reads[read.load.value];
                const auto at_read = [&](ManagedValue value) {
                    return append(here, load.location, std::move(value));
                };
                const auto size = static_cast<unsigned>(hir::natural_size(module, load.type, target).value());
                const auto& first_unit = read.units.front();
                if (vector_piece(*first_unit.piece)) {
                    const auto start = first_unit.piece->value_bit_offset / 8U;
                    const auto vector_type = size == 16 ? load.type
                        : module.vector_of(*module.builtin(module.type(load.type).builtin), 16U / size);
                    const auto key = std::pair{start, vector_type.value};
                    auto found = vector_parts.find(key);
                    if (found == vector_parts.end()) {
                        ManagedValue capture;
                        capture.kind = ValueKind::Parameter;
                        capture.type = vector_type;
                        capture.parameter_index = index;
                        capture.parameter_byte_offset = start;
                        found = vector_parts.emplace(key, append(captures, entry_location, std::move(capture))).first;
                    }
                    auto part = found->second;
                    if (size != 16) {
                        ManagedValue lane;
                        lane.kind = ValueKind::ExtractElement;
                        lane.type = *module.type(vector_type).element;
                        lane.operands = {part, at_read(constant(*module.builtin(BuiltinType::Uptr),
                                                               (first_unit.offset - start) / size))};
                        part = at_read(std::move(lane));
                        if (function.values[part.value].type != load.type)
                            part = at_read(cast(CastOperation::Reinterpret, load.type, part));
                    }
                    replacements.add(read.load, part);
                    removed.insert(read.load.value);
                    continue;
                }
                const auto wide_type = unsigned_type(size);
                std::optional<ValueId> assembled;
                const auto first = read.units.front().offset;
                for (const auto& unit : read.units) {
                    const auto& piece = *unit.piece;
                    ValueId part;
                    if (register_piece(piece)) {
                        const auto start = piece.value_bit_offset / 8U;
                        const auto bits = carrier(piece);
                        const auto bank = bank_for(piece);
                        // A packed integer channel can be copied into the FP
                        // bank once when its fields are read as floating lanes.
                        const bool fp_image = bank == RecordPieceBank::PackedInteger && read.units.size() == 1 &&
                            (unit.offset - start) % 4 == 0 && floating_copy_type(module, load.type);
                        const auto key = start * 16U + (fp_image ? 8U : 0U);
                        const bool floating = fp_image || floating_piece(piece);
                        auto found = entry_parts.find(key);
                        if (found == entry_parts.end()) {
                            ManagedValue capture;
                            capture.kind = ValueKind::Parameter;
                            capture.type = floating ? *module.builtin(bits == 32 ? BuiltinType::F32 : BuiltinType::F64)
                                                    : unsigned_type(bits / 8U);
                            capture.parameter_index = index;
                            capture.parameter_byte_offset = start;
                            found = entry_parts.emplace(key, append(captures, entry_location, std::move(capture))).first;
                        }
                        part = found->second;
                        // A big-endian piece holds its first byte most significantly
                        // within its carrier, the low bits of the register.
                        const auto held = static_cast<unsigned>(piece.carrier_bits);
                        const auto shift = big ? held - (static_cast<unsigned>(unit.offset - start) + unit.bytes) * 8U
                                               : static_cast<unsigned>(unit.offset - start) * 8U;
                        if (read.units.size() == 1 && floating_copy_type(module, load.type) && floating) {
                            if (size == bits / 8U) {
                                assembled = part;
                                break;
                            }
                            if (size == 4 && bits == 64 && shift % 32U == 0 &&
                                (bank == RecordPieceBank::PackedFloating || fp_image)) {
                                ManagedValue lane;
                                lane.kind = ValueKind::RecordFloatLane;
                                lane.type = load.type;
                                lane.operands = {part};
                                lane.integer = shift / 32U;
                                assembled = at_read(std::move(lane));
                                break;
                            }
                        }
                        const auto image = unsigned_type(bits / 8U);
                        if (function.values[part.value].type != image)
                            part = at_read(cast(CastOperation::Reinterpret, image, part));
                        if (shift) {
                            part = at_read(binary(BinaryOperation::ShiftRightLogical, image,
                                part, at_read(constant(image, shift))));
                        }
                        if (unit.bytes * 8U < bits)
                            part = at_read(cast(CastOperation::Truncate, unsigned_type(unit.bytes), part));
                    } else if (indirect && piece.callee_copies) {
                        const auto key = unit.offset * 16U + unit.bytes;
                        auto found = entry_parts.find(key);
                        if (found == entry_parts.end())
                            found = entry_parts.emplace(key, pointer_load(captures, entry_location, unit,
                                unsigned_type(unit.bytes))).first;
                        part = found->second;
                    } else if (indirect) {
                        // Preserve a complete floating field. Loading its
                        // integer image and casting back hides adjacent lanes
                        // from packed loads and adds a bank transfer per lane.
                        const bool field = read.units.size() == 1 &&
                            options.optimize_for == OptimizationGoal::Speed && options.tree_slp_vectorize &&
                            !subtarget.vector_widths().empty() && floating_copy_type(module, load.type);
                        part = pointer_load(here, load.location, unit, field ? load.type : unsigned_type(unit.bytes));
                    } else {
                        // An immutable incoming stack unit is read at its use.
                        ManagedValue capture;
                        capture.kind = ValueKind::Parameter;
                        capture.type = unsigned_type(unit.bytes);
                        capture.parameter_index = index;
                        capture.parameter_byte_offset = static_cast<std::uint32_t>(unit.offset);
                        capture.parameter_memory = true;
                        part = at_read(std::move(capture));
                    }
                    if (unit.bytes < size) part = at_read(cast(CastOperation::ZeroExtend, wide_type, part));
                    const auto position = big ? (size - static_cast<unsigned>(unit.offset - first) - unit.bytes) * 8U
                                              : static_cast<unsigned>(unit.offset - first) * 8U;
                    if (position) {
                        part = at_read(binary(BinaryOperation::ShiftLeft, wide_type, part,
                                              at_read(constant(wide_type, position))));
                    }
                    if (assembled) part = at_read(binary(BinaryOperation::BitOr, wide_type, *assembled, part));
                    assembled = part;
                }
                if (function.values[assembled->value].type != load.type)
                    assembled = at_read(cast(CastOperation::Reinterpret, load.type, *assembled));
                replacements.add(read.load, *assembled);
                removed.insert(read.load.value);
            }
            const auto variable = std::find_if(function.debug_variables.begin(), function.debug_variables.end(),
                [&](const DebugVariable& var) { return var.slot == slot.id; });
            if (!indirect && variable != function.debug_variables.end()) {
                const DebugVariableId id{static_cast<std::uint32_t>(variable - function.debug_variables.begin())};
                for (const auto& piece : assignment.pieces) {
                    if (!register_piece(piece) || (big && piece.value_bits != piece.carrier_bits)) continue;
                    const auto start = piece.value_bit_offset / 8U;
                    if (vector_piece(piece)) {
                        const auto found = vector_parts.lower_bound({start, 0});
                        if (found != vector_parts.end() && found->first.first == start) {
                            const auto capture = found->second;
                            const auto part = add_debug_fragment(function, id, function.values[capture.value].type,
                                                                 start, piece.value_bits / 8U);
                            function.debug_bindings.push_back({part, capture, function.entry, {}, {}});
                        }
                        continue;
                    }
                    auto found = entry_parts.find(start * 16U);
                    if (found == entry_parts.end()) found = entry_parts.find(start * 16U + 8U);
                    if (found == entry_parts.end()) continue;
                    const auto capture = found->second;
                    const auto part = add_debug_fragment(function, id, function.values[capture.value].type,
                                                         start, piece.value_bits / 8U);
                    function.debug_bindings.push_back({part, capture, function.entry, {}, {}});
                }
            }
            function.slots[slot.id.value].source_parameter.reset();
        } else if (relocatable && owned) {
            auto& capture = function.values[parameter.value];
            capture.type = module.pointer_to(slot.type);
            capture.parameter_address = true;
            capture.parameter_stack_address = stack;
            const auto variable = std::ranges::find(function.debug_variables, slot.id, &DebugVariable::slot);
            if (!stack && variable != function.debug_variables.end()) {
                // The variable is where the caller's pointer leads.
                variable->slot.reset();
                function.debug_bindings.push_back(
                    {DebugVariableId{static_cast<std::uint32_t>(variable - function.debug_variables.begin())},
                     parameter, function.entry, {}, {}});
            }
            for (const auto id : slot_values) {
                if (removed.contains(id.value)) continue;
                auto& value = function.values[id.value];
                if (value.kind == ValueKind::SlotAddress) {
                    replacements.add(value.id, parameter);
                    removed.insert(value.id.value);
                } else if (value.kind == ValueKind::Load || value.kind == ValueKind::Store) {
                    if (value.kind == ValueKind::Load) forward_parameters = true;
                    value.operands.insert(value.operands.begin(), parameter);
                    value.kind = value.kind == ValueKind::Load ? ValueKind::PointerLoad : ValueKind::PointerStore;
                    value.slot.reset();
                } else if (value.kind == ValueKind::LifetimeStart ||
                           value.kind == ValueKind::LifetimeEnd) {
                    removed.insert(value.id.value);
                }
            }
            function.slots[slot.id.value].source_parameter.reset();
        } else {
            function.values[parameter.value].slot = slot.id;
            for (const auto& piece : assignment.pieces) {
                if (piece.location.kind != LocationKind::Register || piece.indirect_value_bits)
                    continue;
                const auto bytes = std::bit_ceil((static_cast<unsigned>(piece.carrier_bits) + 7U) / 8U);
                auto& cell = function.slots[slot.id.value];
                cell.minimum_alignment = std::max(cell.minimum_alignment,
                    std::min(bytes, subtarget.integer_register_bits() / 8U));
            }
        }
        changed = true;
    }
    if (!changed) return false;
    auto& entry = function.blocks[function.entry.value].values;
    std::stable_partition(entry.begin(), entry.end(), [&](ValueId id) {
        return function.values[id.value].kind == ValueKind::Parameter;
    });
    const auto leading = std::find_if(entry.begin(), entry.end(), [&](ValueId id) {
        return function.values[id.value].kind != ValueKind::Parameter;
    });
    entry.insert(leading, captures.begin(), captures.end());
    for (auto& block : function.blocks) {
        std::vector<ValueId> values;
        for (const auto id : block.values) {
            if (const auto found = at_reads.find(id.value); found != at_reads.end())
                values.insert(values.end(), found->second.begin(), found->second.end());
            values.push_back(id);
        }
        block.values = std::move(values);
    }
    replacements.apply(function);
    remove_effectful_values(function, removed);
    chain_effects(function);
    remove_dead_values(function, module, options.floating_environment);
    if (forward_parameters && options.tree_sra)
        RecordBoundaries(function, module, target, reads).read_parameters();
    return true;
}

bool lower_record_boundaries(ManagedFunction& function, hir::Module& module,
                             const TargetInfo& target, const GroupEffects* effects,
                             const RecordArgumentFilter& reads, bool result_object) {
    return RecordBoundaries(function, module, target, reads).run(effects, result_object);
}

} // namespace cross::mir
