// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_verify.hpp"
#include "common/uint128.hpp"
#include "common/workers.hpp"
#include "middle/abi_value.hpp"
#include "middle/data_ir.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_comparisons.hpp"
#include "middle/mir_lane_width.hpp"
#include "middle/mir_permutation.hpp"
#include "middle/mir_types.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

bool verify_function(const ManagedFunction& function, const hir::Module& hir_module,
                     Diagnostics& diagnostics) {
    bool valid = true;
    const auto fail = [&](SourceLocation location, std::string message) {
        diagnostics.error(location, "invalid managed MIR: " + message);
        valid = false;
    };
    if (function.result_type.value >= hir_module.types.size()) {
        fail(function.location, "result type is out of range");
    }
    if (function.blocks.empty() || function.entry.value >= function.blocks.size()) {
        fail(function.location, "entry block is out of range");
        return false;
    }
    std::vector<std::optional<BlockId>> definition_block(function.values.size());
    std::vector<std::size_t> definition_order(function.values.size());
    std::vector<unsigned> definition_count(function.values.size());
    for (std::size_t block_index = 0; block_index < function.blocks.size(); ++block_index) {
        const auto& block = function.blocks[block_index];
        if (block.id.value != block_index) fail(block.location, "non-canonical block id");
        if (block.terminator.kind == TerminatorKind::None) {
            fail(block.location, "block has no terminator");
        }
        for (const auto successor : block.terminator.successors) {
            if (successor.value >= function.blocks.size()) {
                fail(block.terminator.location, "successor is out of range");
            }
        }
        std::unordered_set<std::uint32_t> predecessor_ids;
        for (const auto predecessor : block.predecessors) {
            if (predecessor.value >= function.blocks.size()) {
                fail(block.location, "predecessor is out of range");
            } else if (!predecessor_ids.insert(predecessor.value).second) {
                fail(block.location, "duplicate predecessor");
            }
        }
        for (std::size_t order = 0; order < block.values.size(); ++order) {
            const auto id = block.values[order];
            if (id.value >= function.values.size()) {
                fail(block.location, "value id is out of range");
                continue;
            }
            if (function.values[id.value].id != id) fail(block.location, "non-canonical value id");
            if (++definition_count[id.value] != 1) {
                fail(function.values[id.value].location, "value has multiple definitions");
            }
            definition_block[id.value] = block.id;
            definition_order[id.value] = order;
        }
    }
    // Between compactions the table may keep values that left their block.
    std::vector<bool> read(function.values.size());
    const auto mark = [&](ValueId id) {
        if (id.value < read.size()) read[id.value] = true;
    };
    for (const auto& block : function.blocks) {
        for (const auto id : block.values) {
            if (id.value >= function.values.size()) continue;
            const auto& value = function.values[id.value];
            for (const auto operand : value.operands) mark(operand);
            for (const auto& argument : value.call_arguments)
                if (argument.value) mark(*argument.value);
            for (const auto& incoming : value.incoming) mark(incoming.value);
        }
        if (block.terminator.value) mark(*block.terminator.value);
    }
    for (std::size_t index = 0; index < function.values.size(); ++index) {
        if (function.values[index].id.value != index) {
            fail(function.values[index].location, "non-canonical value id");
        }
        if (function.values[index].type.value >= hir_module.types.size()) {
            fail(function.values[index].location, "value type is out of range");
        }
        if (definition_count[index] == 0 && read[index]) {
            fail(function.values[index].location, "value has no definition block");
        }
    }
    for (std::size_t index = 0; index < function.slots.size(); ++index) {
        const auto& slot = function.slots[index];
        if (slot.id.value != index) fail(slot.location, "non-canonical slot id");
        if (slot.type.value >= hir_module.types.size() ||
            !managed_object_type(hir_module, slot.type)) {
            fail(slot.location, "invalid stack slot type");
        }
        if (slot.minimum_alignment == 0 ||
            (slot.minimum_alignment & (slot.minimum_alignment - 1)) != 0) {
            fail(slot.location, "stack slot alignment is not a power of two");
        }
        if (slot.result &&
            (slot.type != function.result_type || slot.is_volatile ||
             slot.physical_location || slot.live_on_return ||
             std::any_of(function.slots.begin(), function.slots.begin() +
                             static_cast<std::ptrdiff_t>(index),
                         [](const ManagedSlot& other) { return other.result; }))) {
            fail(slot.location, "invalid function result object");
        }
    }
    std::unordered_set<std::uint32_t> label_ids;
    for (const auto& binding : function.labels) {
        if (binding.label.value >= hir_module.labels.size() ||
            hir_module.labels[binding.label.value].owner != function.source ||
            binding.block.value >= function.blocks.size() ||
            !label_ids.insert(binding.label.value).second) {
            fail(function.location, "invalid local-label map");
        }
    }
    for (const auto id : hir_module.function(function.source).labels) {
        if (computed_goto_target(hir_module.label(id)) && !label_ids.contains(id.value))
            fail(function.location, "local-label map misses a computed goto target");
    }
    std::vector<unsigned> effect_definition_count(function.effects.size());
    for (std::size_t index = 0; index < function.effects.size(); ++index) {
        if (function.effects[index].id.value != index) {
            fail(function.effects[index].location, "non-canonical effect id");
        }
    }
    for (const auto& block : function.blocks) {
        if (block.effect.value >= function.effects.size()) {
            fail(block.location, "block effect is out of range");
        } else {
            ++effect_definition_count[block.effect.value];
            const auto& effect = function.effects[block.effect.value];
            const auto expected = block.id == function.entry ? EffectKind::Entry
                                                              : EffectKind::Phi;
            if (effect.kind != expected) fail(effect.location, "invalid block effect kind");
        }
        if (block.terminator.effect.value >= function.effects.size()) {
            fail(block.terminator.location, "terminator effect is out of range");
        }
    }
    for (const auto& value : function.values) {
        if (!value.effect_output) continue;
        if (value.effect_output->value >= function.effects.size()) {
            fail(value.location, "operation effect is out of range");
            continue;
        }
        ++effect_definition_count[value.effect_output->value];
    }
    for (std::size_t index = 0; index < effect_definition_count.size(); ++index) {
        if (effect_definition_count[index] != 1) {
            fail(function.effects[index].location,
                 effect_definition_count[index] == 0
                     ? "effect has no definition" : "effect has multiple definitions");
        }
    }
    if (!valid) return false;

    for (const auto& block : function.blocks) {
        std::unordered_set<std::uint32_t> successor_ids;
        for (const auto successor : block.terminator.successors) {
            if (!successor_ids.insert(successor.value).second) {
                fail(block.terminator.location, "duplicate successor");
            }
            const auto& predecessors = function.blocks[successor.value].predecessors;
            if (std::find(predecessors.begin(), predecessors.end(), block.id) ==
                predecessors.end()) {
                fail(block.terminator.location, "CFG successor lacks matching predecessor");
            }
        }
        for (const auto predecessor : block.predecessors) {
            const auto& successors = function.blocks[predecessor.value].terminator.successors;
            if (std::find(successors.begin(), successors.end(), block.id) ==
                successors.end()) {
                fail(block.location, "CFG predecessor lacks matching successor");
            }
        }
    }

    for (const auto& block : function.blocks) {
        const auto& block_effect = function.effects[block.effect.value];
        if (block.id == function.entry) {
            if (block_effect.input || block_effect.operation ||
                !block_effect.incoming.empty()) {
                fail(block_effect.location, "entry effect has inputs");
            }
        } else {
            if (block_effect.input || block_effect.operation ||
                block_effect.incoming.size() != block.predecessors.size()) {
                fail(block_effect.location, "effect phi predecessor mismatch");
            }
            std::unordered_set<std::uint32_t> effect_predecessors;
            for (const auto& incoming : block_effect.incoming) {
                if (incoming.predecessor.value >= function.blocks.size() ||
                    std::find(block.predecessors.begin(), block.predecessors.end(),
                              incoming.predecessor) == block.predecessors.end()) {
                    fail(block_effect.location, "effect phi names a non-predecessor");
                    continue;
                }
                if (!effect_predecessors.insert(incoming.predecessor.value).second) {
                    fail(block_effect.location, "effect phi repeats a predecessor");
                }
                if (incoming.effect.value >= function.effects.size() ||
                    function.blocks[incoming.predecessor.value].terminator.effect !=
                        incoming.effect) {
                    fail(block_effect.location, "effect phi input does not match edge");
                }
            }
        }

        auto current_effect = block.effect;
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            const bool effectful = value.kind == ValueKind::LifetimeStart ||
                                   value.kind == ValueKind::LifetimeEnd ||
                                   value.kind == ValueKind::ReturnAddress ||
                                   value.kind == ValueKind::StackAddress ||
                                   value.kind == ValueKind::DynamicStackSave ||
                                   value.kind == ValueKind::DynamicAlloca ||
                                   value.kind == ValueKind::DynamicStackRestore ||
                                   value.kind == ValueKind::Load ||
                                   value.kind == ValueKind::Store ||
                                   value.kind == ValueKind::PointerLoad ||
                                   value.kind == ValueKind::PointerStore ||
                                   value.kind == ValueKind::IndexedLoad ||
                                   value.kind == ValueKind::GlobalLoad ||
                                   value.kind == ValueKind::GlobalStore ||
                                   value.kind == ValueKind::Atomic ||
                                   value.kind == ValueKind::Call ||
                                   (value.kind == ValueKind::Intrinsic &&
                                    value.intrinsic !=
                                        IntrinsicOperation::Expect &&
                                    value.intrinsic != IntrinsicOperation::SelectNonnegative &&
                                    value.intrinsic != IntrinsicOperation::PackMask &&
                                    value.intrinsic != IntrinsicOperation::PermuteLanes &&
                                    value.intrinsic != IntrinsicOperation::WithinObject &&
                                    !packed_integer_intrinsic(value.intrinsic) &&
                                    !floating_intrinsic_operation(value.intrinsic) &&
                                    !bit_intrinsic_operation(value.intrinsic)) ||
                                   // Only an impure form joins the chain.
                                   (value.kind == ValueKind::MachineInstruction &&
                                    value.effect_input.has_value());
            if (!effectful) {
                if (value.effect_input || value.effect_output) {
                    fail(value.location, "pure value carries effects");
                }
                continue;
            }
            if (!value.effect_input || !value.effect_output ||
                *value.effect_input != current_effect ||
                value.effect_output->value >= function.effects.size()) {
                fail(value.location, "broken operation effect chain");
                continue;
            }
            const auto& output = function.effects[value.effect_output->value];
            if (output.kind != EffectKind::Operation ||
                output.input != value.effect_input || output.operation != value.id ||
                !output.incoming.empty()) {
                fail(value.location, "operation effect metadata disagrees");
            }
            current_effect = *value.effect_output;
        }
        if (block.terminator.effect != current_effect) {
            fail(block.terminator.location, "terminator does not consume final block effect");
        }
    }
    if (!valid) return false;

    std::vector<bool> listed_parameter(function.values.size());
    for (std::size_t index = 0; index < function.parameters.size(); ++index) {
        const auto id = function.parameters[index];
        if (id.value >= function.values.size()) {
            fail(function.location, "parameter value is out of range");
            continue;
        }
        const auto& value = function.values[id.value];
        if (listed_parameter[id.value]) fail(value.location, "parameter is listed twice");
        listed_parameter[id.value] = true;
        if (value.kind != ValueKind::Parameter || value.parameter_index != index ||
            *definition_block[id.value] != function.entry) {
            fail(value.location, "invalid parameter definition");
        }
    }
    for (const auto& value : function.values) {
        if (value.parameter_byte_offset || value.parameter_address || value.parameter_stack_address ||
            value.parameter_memory || value.parameter_unused || value.parameter_fields ||
            (value.kind == ValueKind::Parameter && value.slot)) {
            const bool original = listed_parameter[value.id.value];
            const auto index = value.parameter_index;
            if (value.kind != ValueKind::Parameter || index >= function.parameters.size() ||
                (!value.parameter_memory && *definition_block[value.id.value] != function.entry) ||
                (value.parameter_stack_address && !value.parameter_address) ||
                (value.parameter_memory && !value.parameter_byte_offset) ||
                (value.parameter_byte_offset &&
                 (original || value.parameter_address || value.parameter_unused || value.slot)) ||
                (!value.parameter_byte_offset && !original)) {
                fail(value.location, "invalid native record parameter capture");
            }
        }
        if (value.kind == ValueKind::Parameter && !listed_parameter[value.id.value] &&
            !value.parameter_byte_offset) {
            fail(value.location, "parameter definition is not in the parameter list");
        }
    }
    if (!valid) return false;

    // Code in an unreachable block never runs, so its uses are only ordered
    // within that block.
    const DominatorTree dominance(function);
    const auto dominates = [&](BlockId block, BlockId definition) {
        return !dominance.reachable(block) || dominance.dominates(definition, block);
    };

    std::unordered_map<std::uint32_t, const ManagedValue*> patch_ids;
    for (const auto& block : function.blocks) {
        for (std::size_t order = 0; order < block.values.size(); ++order) {
            const auto& value = function.values[block.values[order].value];
            if (value.rare->patch_initial_address &&
                value.kind != ValueKind::PatchValue) {
                fail(value.location,
                     "relocatable patch initial belongs only to a patch value");
            }
            if (value.must_tail) {
                if (value.kind != ValueKind::Call) {
                    fail(value.location,
                         "must-tail metadata requires a managed call");
                }
                const bool returned =
                    block.terminator.kind == TerminatorKind::Return &&
                    ((void_type(hir_module, value.type) &&
                      !block.terminator.value) ||
                     (!void_type(hir_module, value.type) &&
                      block.terminator.value == value.id));
                const bool trailing_lifetimes = std::all_of(
                    block.values.begin() +
                        static_cast<std::ptrdiff_t>(order + 1),
                    block.values.end(), [&](ValueId trailing) {
                        return function.values[trailing.value].kind ==
                               ValueKind::LifetimeEnd;
                    });
                if (!returned || !trailing_lifetimes) {
                    fail(value.location,
                         "must-tail call is not the final returned operation");
                }
            }
            if (value.kind == ValueKind::Phi) {
                if (void_type(hir_module, value.type))
                    fail(value.location, "phi must carry a value");
                if (value.incoming.size() != block.predecessors.size()) {
                    fail(value.location, "phi predecessor count mismatch");
                }
                std::unordered_set<std::uint32_t> incoming_predecessors;
                for (const auto& incoming : value.incoming) {
                    if (std::find(block.predecessors.begin(), block.predecessors.end(),
                                  incoming.predecessor) == block.predecessors.end()) {
                        fail(value.location, "phi names a non-predecessor block");
                        continue;
                    }
                    if (!incoming_predecessors.insert(incoming.predecessor.value).second) {
                        fail(value.location, "phi names a predecessor more than once");
                    }
                    if (incoming.value.value >= function.values.size() ||
                        function.values[incoming.value.value].type != value.type) {
                        fail(value.location, "phi incoming type mismatch");
                        continue;
                    }
                    const auto defining = *definition_block[incoming.value.value];
                    if (defining != incoming.predecessor &&
                        !dominates(incoming.predecessor, defining)) {
                        fail(value.location, "phi incoming value does not dominate its edge");
                    }
                }
                if (!value.operands.empty()) fail(value.location, "phi has ordinary operands");
                continue;
            }
            for (const auto operand : value.operands) {
                if (operand.value >= function.values.size()) {
                    fail(value.location, "operand value is out of range");
                    continue;
                }
                const auto defining = *definition_block[operand.value];
                if (defining == block.id) {
                    if (definition_order[operand.value] >= order) {
                        fail(value.location, "value is used before its definition");
                    }
                } else if (!dominates(block.id, defining)) {
                    fail(value.location, "value definition does not dominate its use");
                }
            }
            if (value.kind == ValueKind::Unary && value.operands.size() != 1) {
                fail(value.location, "unary operation has wrong arity");
            }
            if (value.kind == ValueKind::Binary) {
                if (value.operands.size() != 2) {
                    fail(value.location, "binary operation has wrong arity");
                } else if (comparison(value.binary) &&
                           value.operands[0].value < function.values.size() &&
                           value.operands[1].value < function.values.size()) {
                    const auto left = function.values[value.operands[0].value].type;
                    const auto right = function.values[value.operands[1].value].type;
                    if (left != right && left.value < hir_module.types.size() &&
                        right.value < hir_module.types.size() && integer_type(hir_module, left) &&
                        integer_type(hir_module, right) &&
                        type_bits(hir_module, left) != type_bits(hir_module, right))
                        fail(value.location, "integer comparison operands have different widths");
                }
            }
            if (value.kind == ValueKind::Cast && value.operands.size() != 1) {
                fail(value.location, "cast has wrong arity");
            }
            if (value.kind == ValueKind::Select) {
                if (value.operands.size() != 3 ||
                    value.operands[0].value >= function.values.size() ||
                    value.operands[1].value >= function.values.size() ||
                    value.operands[2].value >= function.values.size()) {
                    fail(value.location, "select has wrong arity");
                } else {
                    const auto condition_type =
                        function.values[value.operands[0].value].type;
                    const auto truth_type =
                        function.values[value.operands[1].value].type;
                    const auto falsity_type =
                        function.values[value.operands[2].value].type;
                    const auto& condition_shape =
                        hir_module.type(condition_type);
                    const auto& result_shape =
                        hir_module.type(value.type);
                    const bool scalar_select =
                        integer_type(hir_module, condition_type) &&
                        (integer_type(hir_module, value.type) ||
                         pointer_type(hir_module, value.type) ||
                         floating_type(hir_module, value.type) ||
                         vector_type(hir_module, value.type));
                    const bool vector_select =
                        vector_integer_type(hir_module, condition_type) &&
                        vector_type(hir_module, value.type) &&
                        condition_shape.lanes == result_shape.lanes &&
                        condition_shape.element && result_shape.element &&
                        type_bits(hir_module, *condition_shape.element) ==
                            type_bits(hir_module, *result_shape.element);
                    if ((!scalar_select && !vector_select) ||
                        truth_type != value.type ||
                        falsity_type != value.type) {
                        fail(value.location, "select operand type mismatch");
                    }
                }
            }
            // A scalar loaded through a pointer to const keeps the qualifier.
            const auto lane = [&](hir::TypeId vector, ValueId scalar) {
                const auto element = hir_module.type(vector).element;
                return element && representation_compatible(
                    hir_module, *element, function.values[scalar.value].type);
            };
            if (value.kind == ValueKind::Splat) {
                if (value.operands.size() != 1 ||
                    !vector_type(hir_module, value.type) ||
                    value.operands.front().value >= function.values.size() ||
                    !lane(value.type, value.operands.front())) {
                    fail(value.location, "invalid vector splat");
                }
            }
            if (value.kind == ValueKind::ExtractElement) {
                if (value.operands.size() != 2 ||
                    value.operands[0].value >= function.values.size() ||
                    value.operands[1].value >= function.values.size()) {
                    fail(value.location, "invalid vector extraction");
                } else {
                    const auto source_type =
                        function.values[value.operands[0].value].type;
                    const auto& source = hir_module.type(source_type);
                    if (!vector_type(hir_module, source_type) ||
                        source.element != value.type ||
                        !integer_type(
                            hir_module,
                            function.values[value.operands[1].value].type)) {
                        fail(value.location, "vector extraction type mismatch");
                    }
                }
            }
            if (value.kind == ValueKind::InsertElement) {
                if (value.operands.size() != 3 ||
                    value.operands[0].value >= function.values.size() ||
                    value.operands[1].value >= function.values.size() ||
                    value.operands[2].value >= function.values.size()) {
                    fail(value.location, "invalid vector insertion");
                } else {
                    const auto source_type =
                        function.values[value.operands[0].value].type;
                    if (source_type != value.type ||
                        !vector_type(hir_module, source_type) ||
                        !integer_type(
                            hir_module,
                            function.values[value.operands[1].value].type) ||
                        !lane(source_type, value.operands[2])) {
                        fail(value.location, "vector insertion type mismatch");
                    }
                }
            }
            if (value.kind == ValueKind::IndexedAddress) {
                if (value.operands.size() != 2 ||
                    value.operands[0].value >= function.values.size() ||
                    value.operands[1].value >= function.values.size()) {
                    fail(value.location, "invalid indexed address");
                } else {
                    const auto base_id =
                        function.values[value.operands[0].value].type;
                    const auto& base = hir_module.type(base_id);
                    const auto& result = hir_module.type(value.type);
                    if (base.kind != hir::Type::Kind::Pointer ||
                        result.kind != hir::Type::Kind::Pointer ||
                        !base.pointee || !result.pointee ||
                        base.pointee != result.pointee ||
                        !integer_type(
                            hir_module,
                            function.values[value.operands[1].value].type) ||
                        type_bits(hir_module,
                                  function.values[value.operands[1].value].type) !=
                            hir_module.address_bits) {
                        fail(value.location, "indexed address type mismatch");
                    }
                }
            }
            if (value.kind == ValueKind::ReturnAddress || value.kind == ValueKind::StackAddress) {
                if (value.type != *hir_module.builtin(BuiltinType::Uptr) || !value.operands.empty())
                    fail(value.location, "invalid frame-address query");
            }
            if (value.kind == ValueKind::DynamicStackSave ||
                value.kind == ValueKind::DynamicAlloca ||
                value.kind == ValueKind::DynamicStackRestore) {
                const bool save =
                    value.kind == ValueKind::DynamicStackSave;
                const bool allocate =
                    value.kind == ValueKind::DynamicAlloca;
                const auto& type = hir_module.type(value.type);
                const bool metadata_clear =
                    !value.slot && !value.callee && !value.object &&
                    !value.rare->patch_sink && !value.label &&
                    value.call_arguments.empty() &&
                    !value.is_volatile_access;
                if (!metadata_clear) {
                    fail(value.location,
                         "dynamic stack operation carries unrelated metadata");
                } else if (save) {
                    if (value.type !=
                            *hir_module.builtin(BuiltinType::Uptr) ||
                        !value.operands.empty() || value.integer != 0 ||
                        value.integer_high != 0) {
                        fail(value.location,
                             "invalid dynamic stack-save operation");
                    }
                } else if (allocate) {
                    const auto alignment = value.integer_high;
                    if (type.kind != hir::Type::Kind::Pointer ||
                        !type.pointee || value.operands.size() != 1 ||
                        value.operands.front().value >=
                            function.values.size() ||
                        function.values[value.operands.front().value].type !=
                            *hir_module.builtin(BuiltinType::Uptr) ||
                        alignment == 0 ||
                        (alignment & (alignment - 1U)) != 0) {
                        fail(value.location,
                             "invalid dynamic stack-allocation operation");
                    }
                } else if (value.type !=
                               *hir_module.builtin(BuiltinType::Void) ||
                           value.operands.size() != 1 ||
                           value.operands.front().value >=
                               function.values.size() ||
                           function.values[value.operands.front().value].type !=
                               *hir_module.builtin(BuiltinType::Uptr) ||
                           value.integer != 0 || value.integer_high != 0) {
                    fail(value.location,
                         "invalid dynamic stack-restore operation");
                }
            }
            if (is_permutation(value)) {
                if (!valid_permutation(function, hir_module, value))
                    fail(value.location, "invalid vector lane permutation");
            } else if (value.kind == ValueKind::Intrinsic && value.intrinsic == IntrinsicOperation::WithinObject) {
                if (value.operands.size() != 2 || value.operands[0].value >= function.values.size() ||
                    value.operands[1].value >= function.values.size() ||
                    !pointer_type(hir_module, function.values[value.operands[0].value].type) ||
                    function.values[value.operands[1].value].type != hir_module.builtin(BuiltinType::Uptr) ||
                    value.type != hir_module.builtin(BuiltinType::Bool))
                    fail(value.location, "invalid object test");
            } else if (value.kind == ValueKind::Intrinsic && value.intrinsic == IntrinsicOperation::PackMask) {
                const auto valid_mask = [&] {
                    if (value.operands.size() != 1 || value.operands.front().value >= function.values.size() ||
                        value.integer_high || (value.integer != 1 && value.integer != 4)) return false;
                    const auto& input = hir_module.type(function.values[value.operands.front().value].type);
                    if (input.kind != hir::Type::Kind::Vector || !input.element || input.scalable ||
                        !integer_type(hir_module, *input.element) || !input.lanes) return false;
                    const auto bits = type_bits(hir_module, *input.element);
                    if (bits != 8 && bits != 16 && bits != 32 && bits != 64) return false;
                    const auto width = std::uint64_t{bits} * input.lanes;
                    return value.integer == 1
                        ? value.type == hir_module.builtin(BuiltinType::U32) && (width == 128 || width == 256)
                        : value.type == hir_module.builtin(BuiltinType::U64) && width == 128;
                };
                if (!valid_mask()) fail(value.location, "invalid packed comparison mask");
            } else if (value.kind == ValueKind::Intrinsic && value.intrinsic == IntrinsicOperation::MaskedStore) {
                const auto valid_store = [&] {
                    if (value.operands.size() != 3 || value.type != *hir_module.builtin(BuiltinType::Void) ||
                        std::ranges::any_of(value.operands, [&](ValueId id) {
                            return id.value >= function.values.size();
                        })) return false;
                    const auto type = [&](unsigned i) -> const hir::Type& {
                        return hir_module.type(function.values[value.operands[i].value].type);
                    };
                    const auto& data = type(1);
                    const auto& mask = type(2);
                    return type(0).kind == hir::Type::Kind::Pointer &&
                           data.kind == hir::Type::Kind::Vector && data.element &&
                           mask.kind == hir::Type::Kind::Vector && mask.element &&
                           integer_type(hir_module, *mask.element) && data.lanes == mask.lanes &&
                           type_bits(hir_module, *data.element) == type_bits(hir_module, *mask.element);
                };
                if (!valid_store()) fail(value.location, "invalid masked store");
            } else if (value.kind == ValueKind::Intrinsic && lane_width_intrinsic(value.intrinsic)) {
                if (!valid_lane_width(function, hir_module, value))
                    fail(value.location, "invalid packed lane widths");
            } else if (value.kind == ValueKind::Intrinsic &&
                packed_integer_intrinsic(value.intrinsic)) {
                const auto& type = hir_module.type(value.type);
                const bool partial = value.intrinsic >= IntrinsicOperation::ByteSum;
                const auto inputs = value.intrinsic == IntrinsicOperation::ByteSum ? 1U : 2U;
                const auto bits = value.intrinsic == IntrinsicOperation::SignedPairProducts ? 16U : 8U;
                if (value.operands.size() != inputs || type.kind != hir::Type::Kind::Vector ||
                    !type.element || !integer_type(hir_module, *type.element) ||
                    (partial && type_bits(hir_module, *type.element) != 32) ||
                    std::ranges::any_of(value.operands, [&](ValueId id) {
                        if (id.value >= function.values.size()) return true;
                        const auto source = function.values[id.value].type;
                        if (!partial) return source != value.type;
                        const auto& input = hir_module.type(source);
                        return input.kind != hir::Type::Kind::Vector || !input.element ||
                               !integer_type(hir_module, *input.element) ||
                               type_bits(hir_module, *input.element) != bits ||
                               input.lanes != type.lanes * (32 / bits);
                    }))
                    fail(value.location, "invalid packed integer operation");
            } else if (value.kind == ValueKind::Intrinsic &&
                (floating_intrinsic_operation(value.intrinsic) ||
                 value.intrinsic == IntrinsicOperation::SelectNonnegative)) {
                const bool packed = value.intrinsic == IntrinsicOperation::SelectNonnegative;
                const auto arity = value.intrinsic == IntrinsicOperation::Sqrt ||
                                           value.intrinsic == IntrinsicOperation::Fabs
                                       ? 1U : packed ? 3U : 2U;
                const auto& type = hir_module.type(value.type);
                const bool valid_type = packed ? type.kind == hir::Type::Kind::Vector && type.element &&
                                            floating_type(hir_module, *type.element)
                                          : floating_type(hir_module, value.type);
                if (value.operands.size() != arity || !valid_type ||
                    std::any_of(value.operands.begin(), value.operands.end(),
                                [&](ValueId operand) {
                                    return operand.value >= function.values.size() ||
                                           function.values[operand.value].type !=
                                               value.type;
                                })) {
                    fail(value.location, "invalid floating-intrinsic MIR operation");
                }
            } else if (value.kind == ValueKind::Intrinsic &&
                       bit_intrinsic_operation(value.intrinsic)) {
                const auto operand = value.operands.size() == 1 &&
                        value.operands.front().value < function.values.size()
                    ? std::optional(function.values[value.operands.front().value].type)
                    : std::nullopt;
                if (!operand || !unsigned_integer_type(hir_module, *operand) ||
                    hir_module.type(*operand).builtin == BuiltinType::Bool ||
                    value.type != (value.intrinsic == IntrinsicOperation::Bswap
                                       ? *operand
                                       : *hir_module.builtin(BuiltinType::U32))) {
                    fail(value.location, "invalid bit-intrinsic MIR operation");
                }
            } else if (value.kind == ValueKind::Intrinsic &&
                       memory_intrinsic_operation(value.intrinsic)) {
                const auto has_type = [&](std::size_t index, BuiltinType type) {
                    return function.values[value.operands[index].value].type ==
                        *hir_module.builtin(type);
                };
                const auto pointer = [&](std::size_t index) {
                    return hir_module.type(function.values[value.operands[index].value].type).kind ==
                        hir::Type::Kind::Pointer;
                };
                if (!void_type(hir_module, value.type) || value.operands.size() != 3 ||
                    std::ranges::any_of(value.operands, [&](ValueId operand) {
                        return operand.value >= function.values.size();
                    }) || !pointer(0) || !has_type(2, BuiltinType::Uptr) ||
                    !(value.intrinsic == IntrinsicOperation::Memset
                          ? has_type(1, BuiltinType::U8) : pointer(1))) {
                    fail(value.location, "invalid memory-intrinsic MIR operation");
                }
            } else if (value.kind == ValueKind::Intrinsic) {
                const bool expect =
                    value.intrinsic == IntrinsicOperation::Expect;
                const bool machine_nop =
                    value.intrinsic == IntrinsicOperation::MachineNop;
                const bool range = value.intrinsic == IntrinsicOperation::Assume &&
                    !value.operands.empty() && value.operands.size() <= 2 &&
                    value.binary >= BinaryOperation::Equal && value.binary <= BinaryOperation::UnsignedGreaterEqual &&
                    std::ranges::all_of(value.operands, [&](ValueId operand) {
                        return operand.value < function.values.size() &&
                            integer_type(hir_module, function.values[operand.value].type) &&
                            type_bits(hir_module, function.values[operand.value].type) ==
                                type_bits(hir_module, function.values[value.operands.front().value].type);
                    });
                if (expect &&
                    (value.operands.size() != 1 ||
                     !integer_type(hir_module, value.type) ||
                     value.operands.front().value >= function.values.size() ||
                     function.values[value.operands.front().value].type !=
                         value.type ||
                     !fits_unsigned(
                         {value.integer, value.integer_high},
                         type_bits(hir_module, value.type)))) {
                    fail(value.location, "invalid $::expect MIR operation");
                } else if (machine_nop &&
                           (!value.operands.empty() ||
                            !void_type(hir_module, value.type) ||
                            value.integer != 0 || value.integer_high != 0)) {
                    fail(value.location,
                         "invalid managed machine-nop MIR operation");
                } else if (!expect && !machine_nop &&
                           ((!value.operands.empty() && !range) ||
                            !void_type(hir_module, value.type))) {
                    fail(value.location,
                         "invalid control-intrinsic MIR operation");
                }
            }
            if (value.kind == ValueKind::Atomic) {
                const auto fence =
                    value.atomic == AtomicOperation::ThreadFence ||
                    value.atomic == AtomicOperation::SignalFence;
                const auto expected_arity =
                    fence ? 0U :
                    value.atomic == AtomicOperation::Load ? 1U :
                    value.atomic == AtomicOperation::CompareExchange ? 3U
                                                                     : 2U;
                if (value.operands.size() != expected_arity || value.slot ||
                    value.callee || value.object || value.rare->patch_sink ||
                    !value.call_arguments.empty()) {
                    fail(value.location, "invalid atomic operation metadata");
                } else if (fence) {
                    if (!void_type(hir_module, value.type) ||
                        value.is_volatile_access) {
                        fail(value.location, "invalid atomic fence");
                    }
                } else if (value.operands.empty() ||
                           value.operands.front().value >=
                               function.values.size()) {
                    fail(value.location, "atomic operation has no address");
                } else {
                    const auto& pointer = hir_module.type(
                        function.values[value.operands.front().value].type);
                    if (pointer.kind != hir::Type::Kind::Pointer ||
                        !pointer.pointee ||
                        !atomic_object_type(hir_module, *pointer.pointee)) {
                        fail(value.location,
                             "atomic operation address type mismatch");
                    } else {
                        const auto object_type = *pointer.pointee;
                        if (value.is_volatile_access !=
                            hir_module.type(object_type).is_volatile) {
                            fail(value.location,
                                 "atomic volatile metadata mismatch");
                        }
                        const bool result_value =
                            value.atomic == AtomicOperation::Load ||
                            value.atomic == AtomicOperation::Exchange ||
                            value.atomic == AtomicOperation::FetchAdd ||
                            value.atomic == AtomicOperation::FetchSub ||
                            value.atomic == AtomicOperation::FetchAnd ||
                            value.atomic == AtomicOperation::FetchXor ||
                            value.atomic == AtomicOperation::FetchOr ||
                            value.atomic == AtomicOperation::FetchUpdate;
                        if (result_value &&
                            !unqualified_representation_compatible(
                                hir_module, value.type, object_type)) {
                            fail(value.location,
                                 "atomic result type mismatch");
                        }
                        if (value.atomic == AtomicOperation::Store &&
                            !void_type(hir_module, value.type)) {
                            fail(value.location,
                                 "atomic store must return void");
                        }
                        if (value.atomic ==
                                AtomicOperation::CompareExchange &&
                            value.type !=
                                hir_module.builtin(BuiltinType::Bool)) {
                            fail(value.location,
                                 "atomic compare-exchange must return bool");
                        }
                        if (expected_arity >= 2 &&
                            value.operands[1].value < function.values.size()) {
                            const auto second = function.values[
                                value.operands[1].value].type;
                            if (value.atomic ==
                                AtomicOperation::CompareExchange) {
                                const auto& expected_pointer =
                                    hir_module.type(second);
                                if (expected_pointer.kind !=
                                        hir::Type::Kind::Pointer ||
                                    !expected_pointer.pointee ||
                                    hir_module.type(*expected_pointer.pointee)
                                        .is_const ||
                                    hir_module.type(*expected_pointer.pointee)
                                        .is_atomic ||
                                    !unqualified_representation_compatible(
                                        hir_module,
                                        *expected_pointer.pointee,
                                        object_type)) {
                                    fail(value.location,
                                         "atomic expected-pointer type mismatch");
                                }
                            } else if (!unqualified_representation_compatible(
                                           hir_module, second,
                                           object_type)) {
                                fail(value.location,
                                     "atomic source type mismatch");
                            }
                        }
                        if (value.atomic ==
                                AtomicOperation::CompareExchange &&
                            value.operands[2].value < function.values.size() &&
                            !unqualified_representation_compatible(
                                hir_module,
                                function.values[value.operands[2].value].type,
                                object_type)) {
                            fail(value.location,
                                 "atomic desired-value type mismatch");
                        }
                        const bool fetch =
                            value.atomic == AtomicOperation::FetchAdd ||
                            value.atomic == AtomicOperation::FetchSub ||
                            value.atomic == AtomicOperation::FetchAnd ||
                            value.atomic == AtomicOperation::FetchXor ||
                            value.atomic == AtomicOperation::FetchOr;
                        if (fetch && !integer_type(hir_module, object_type)) {
                            fail(value.location,
                                 "atomic fetch operation requires integer storage");
                        }
                        if (value.atomic == AtomicOperation::FetchUpdate) {
                            const bool arithmetic =
                                value.binary == BinaryOperation::Add ||
                                value.binary == BinaryOperation::Subtract ||
                                value.binary == BinaryOperation::Multiply ||
                                value.binary == BinaryOperation::SignedDivide ||
                                value.binary == BinaryOperation::UnsignedDivide ||
                                value.binary == BinaryOperation::SignedRemainder ||
                                value.binary == BinaryOperation::UnsignedRemainder ||
                                value.binary == BinaryOperation::BitAnd ||
                                value.binary == BinaryOperation::BitOr ||
                                value.binary == BinaryOperation::BitXor ||
                                value.binary == BinaryOperation::ShiftLeft ||
                                value.binary == BinaryOperation::ShiftRightArithmetic ||
                                value.binary == BinaryOperation::ShiftRightLogical;
                            const bool floating = floating_type(
                                hir_module, object_type);
                            const bool floating_operation =
                                value.binary == BinaryOperation::Add ||
                                value.binary == BinaryOperation::Subtract ||
                                value.binary == BinaryOperation::Multiply ||
                                value.binary == BinaryOperation::SignedDivide;
                            if (!arithmetic ||
                                (!integer_type(hir_module, object_type) &&
                                 !floating) ||
                                (floating && !floating_operation)) {
                                fail(value.location,
                                     "invalid atomic compound-update operation");
                            }
                        }
                    }
                }
                if (value.atomic == AtomicOperation::Load &&
                    (value.memory_order == MemoryOrder::Release ||
                     value.memory_order == MemoryOrder::AcqRel)) {
                    fail(value.location, "invalid atomic load order");
                }
                if (value.atomic == AtomicOperation::Store &&
                    (value.memory_order == MemoryOrder::Acquire ||
                     value.memory_order == MemoryOrder::AcqRel)) {
                    fail(value.location, "invalid atomic store order");
                }
                if (value.atomic == AtomicOperation::CompareExchange) {
                    const auto failure_valid =
                        value.failure_order != MemoryOrder::Release &&
                        value.failure_order != MemoryOrder::AcqRel &&
                        (value.memory_order == MemoryOrder::SeqCst ||
                         (value.memory_order == MemoryOrder::Acquire &&
                          (value.failure_order == MemoryOrder::Acquire ||
                           value.failure_order == MemoryOrder::Relaxed)) ||
                         (value.memory_order == MemoryOrder::AcqRel &&
                          (value.failure_order == MemoryOrder::Acquire ||
                           value.failure_order == MemoryOrder::Relaxed)) ||
                         ((value.memory_order == MemoryOrder::Relaxed ||
                           value.memory_order == MemoryOrder::Release) &&
                          value.failure_order == MemoryOrder::Relaxed));
                    if (!failure_valid) {
                        fail(value.location,
                             "invalid compare-exchange failure order");
                    }
                }
            }
            if ((value.kind == ValueKind::VoidValue ||
                 value.kind == ValueKind::Undefined ||
                 value.kind == ValueKind::Parameter ||
                 value.kind == ValueKind::ConstantInteger ||
                 value.kind == ValueKind::ConstantFloating ||
                 value.kind == ValueKind::LabelAddress ||
                 value.kind == ValueKind::SlotAddress ||
                 value.kind == ValueKind::GlobalAddress ||
                 value.kind == ValueKind::ReturnAddress ||
                 value.kind == ValueKind::StackAddress ||
                 value.kind == ValueKind::DynamicStackSave ||
                 value.kind == ValueKind::VariadicState ||
                 value.kind == ValueKind::PatchValue) &&
                !value.operands.empty()) {
                fail(value.location, "leaf value has operands");
            }
            if (value.kind != ValueKind::Phi && !value.incoming.empty()) {
                fail(value.location, "non-phi value has phi inputs");
            }
            if (value.kind == ValueKind::ConstantFloating &&
                !floating_type(hir_module, value.type)) {
                fail(value.location, "floating constant has a non-floating type");
            }
            if (value.kind == ValueKind::ConstantInteger &&
                !integer_type(hir_module, value.type) &&
                !pointer_type(hir_module, value.type) &&
                !label_type(hir_module, value.type)) {
                fail(value.location, "integer constant has a non-integer/pointer/label type");
            }
            if (value.kind == ValueKind::VoidValue &&
                !void_type(hir_module, value.type)) {
                fail(value.location, "void value has a non-void type");
            }
            if (value.kind == ValueKind::LabelAddress) {
                if (!value.label ||
                    value.label->value >= hir_module.labels.size() ||
                    (!hir_module.labels[value.label->value].definition &&
                     !hir_module.labels[value.label->value].is_global) ||
                    !label_type(hir_module, value.type)) {
                    fail(value.location, "invalid label address");
                }
            } else if (value.label) {
                fail(value.location, "non-label value carries label metadata");
            }
            if (value.kind == ValueKind::VariadicState) {
                const auto& entity = hir_module.function(function.source);
                const auto binding = std::find_if(
                    entity.variadic_bindings.begin(),
                    entity.variadic_bindings.end(),
                    [&](const hir::VariadicBinding& candidate) {
                        return (candidate.fields.empty() &&
                                candidate.state == value.variadic_state &&
                                candidate.type == value.type) ||
                               std::any_of(
                                   candidate.fields.begin(),
                                   candidate.fields.end(),
                                   [&](const hir::VariadicBinding::Field& field) {
                                       return field.state == value.variadic_state &&
                                              field.type == value.type;
                                   });
                    });
                if (!entity.variadic || value.variadic_state.empty() ||
                    binding == entity.variadic_bindings.end() || value.slot ||
                    value.callee || value.object || value.rare->patch_sink ||
                    value.is_volatile_access ||
                    !value.call_arguments.empty()) {
                    fail(value.location, "invalid variadic-state value");
                }
            } else if (!value.variadic_state.empty()) {
                fail(value.location,
                     "non-variadic-state value carries state metadata");
            }
            const bool slot_operation = (value.kind == ValueKind::Parameter && value.slot) ||
                                        value.kind == ValueKind::LifetimeStart ||
                                        value.kind == ValueKind::LifetimeEnd ||
                                        value.kind == ValueKind::Load ||
                                        value.kind == ValueKind::Store;
            if (value.kind == ValueKind::SlotAddress) {
                if (!value.slot || value.slot->value >= function.slots.size()) {
                    fail(value.location, "slot address has an invalid slot");
                } else {
                    const auto& pointer = hir_module.type(value.type);
                    if (pointer.kind != hir::Type::Kind::Pointer ||
                        !pointer.pointee ||
                        *pointer.pointee !=
                            function.slots[value.slot->value].type ||
                        !function.slots[value.slot->value].address_taken) {
                        fail(value.location, "slot address type mismatch");
                    }
                }
                if (value.callee || value.object || value.rare->patch_sink ||
                    value.is_volatile_access ||
                    !value.call_arguments.empty()) {
                    fail(value.location,
                         "slot address carries unrelated metadata");
                }
            } else if (value.kind == ValueKind::GlobalAddress) {
                if (value.slot || value.callee || value.rare->patch_sink ||
                    value.is_volatile_access ||
                    !value.call_arguments.empty() || !value.object ||
                    value.object->value >= hir_module.objects.size()) {
                    fail(value.location,
                         "global address has an invalid object");
                } else {
                    const auto& pointer = hir_module.type(value.type);
                    if (pointer.kind != hir::Type::Kind::Pointer ||
                        !pointer.pointee ||
                        *pointer.pointee !=
                            hir_module.object(*value.object).type) {
                        fail(value.location, "global address type mismatch");
                    }
                }
            } else if (slot_operation) {
                if (!value.slot || value.slot->value >= function.slots.size()) {
                    fail(value.location, "slot operation has an invalid slot");
                } else if (function.slots[value.slot->value].result) {
                    fail(value.location,
                         "the result object is accessed only through its address");
                } else {
                    const auto slot_type = function.slots[value.slot->value].type;
                    if (value.kind == ValueKind::Load &&
                        (value.type != slot_type || !value.operands.empty())) {
                        fail(value.location, "invalid load operation");
                    } else if (value.kind == ValueKind::Store &&
                               (value.type != *hir_module.builtin(BuiltinType::Void) ||
                                value.operands.size() != 1 ||
                                value.operands.front().value >= function.values.size() ||
                                !representation_compatible(
                                    hir_module,
                                    function.values[value.operands.front().value].type,
                                    slot_type))) {
                        fail(value.location, "invalid store operation");
                    } else if ((value.kind == ValueKind::LifetimeStart ||
                                value.kind == ValueKind::LifetimeEnd) &&
                               (value.type != *hir_module.builtin(BuiltinType::Void) ||
                                !value.operands.empty())) {
                        fail(value.location, "invalid lifetime operation");
                    }
                }
                if ((value.kind == ValueKind::Load ||
                     value.kind == ValueKind::Store) &&
                    value.slot &&
                    value.slot->value < function.slots.size() &&
                    value.is_volatile_access !=
                        function.slots[value.slot->value].is_volatile) {
                    fail(value.location,
                         "slot operation volatile metadata mismatch");
                }
                if (value.callee || value.object || value.rare->patch_sink ||
                    !value.call_arguments.empty()) {
                    fail(value.location, "slot operation carries non-slot metadata");
                }
            } else if (value.kind == ValueKind::IndexedLoad) {
                if (value.slot || value.callee || value.object || value.rare->patch_sink ||
                    !value.call_arguments.empty() ||
                    value.operands.size() != 2 ||
                    value.operands[0].value >= function.values.size() ||
                    value.operands[1].value >= function.values.size()) {
                    fail(value.location, "invalid indexed-load operation");
                } else {
                    const auto& base_type =
                        hir_module.type(function.values[value.operands[0].value].type);
                    const auto index_type =
                        function.values[value.operands[1].value].type;
                    const auto& result_type = hir_module.type(value.type);
                    const bool direct_element = base_type.pointee &&
                        unqualified_representation_compatible(
                            hir_module, *base_type.pointee, value.type);
                    const bool vector_element = base_type.pointee &&
                        result_type.kind == hir::Type::Kind::Vector &&
                        result_type.element &&
                        unqualified_representation_compatible(
                            hir_module, *base_type.pointee,
                            *result_type.element);
                    if (base_type.kind != hir::Type::Kind::Pointer ||
                        !base_type.pointee ||
                        (!direct_element && !vector_element) ||
                        !managed_value_type(hir_module, value.type) ||
                        !integer_type(hir_module, index_type) ||
                        type_bits(hir_module, index_type) != hir_module.address_bits ||
                        value.is_volatile_access !=
                            hir_module.type(*base_type.pointee).is_volatile) {
                        fail(value.location, "indexed-load type or volatile metadata mismatch");
                    }
                }
            } else if (value.kind == ValueKind::PointerLoad ||
                       value.kind == ValueKind::PointerStore) {
                const bool store = value.kind == ValueKind::PointerStore;
                if (value.slot || value.callee || value.object || value.rare->patch_sink ||
                    !value.call_arguments.empty() ||
                    value.operands.size() != (store ? 2U : 1U) ||
                    value.operands.front().value >= function.values.size()) {
                    fail(value.location, "invalid pointer memory operation");
                } else {
                    const auto& pointer = hir_module.type(
                        function.values[value.operands.front().value].type);
                    const auto stored_type = store &&
                            value.operands[1].value < function.values.size()
                        ? std::optional<hir::TypeId>{
                              function.values[value.operands[1].value].type}
                        : std::nullopt;
                    const auto packed_store = stored_type
                        ? [&] {
                              const auto& stored =
                                  hir_module.type(*stored_type);
                              return pointer.pointee &&
                                  stored.kind == hir::Type::Kind::Vector &&
                                  stored.element &&
                                  unqualified_representation_compatible(
                                      hir_module, *stored.element,
                                      *pointer.pointee);
                          }()
                        : false;
                    if (pointer.kind != hir::Type::Kind::Pointer || !pointer.pointee ||
                        !managed_value_type(hir_module, *pointer.pointee) ||
                        (value.memory_alignment != 0 &&
                         (value.memory_alignment &
                          (value.memory_alignment - 1U)) != 0) ||
                        value.is_volatile_access !=
                            hir_module.type(*pointer.pointee).is_volatile ||
                        (!store && value.type != *pointer.pointee) ||
                        (store && (hir_module.type(*pointer.pointee).is_const ||
                                   value.type != *hir_module.builtin(BuiltinType::Void) ||
                                   value.operands[1].value >= function.values.size() ||
                                   (!representation_compatible(
                                        hir_module,
                                        function.values[value.operands[1].value].type,
                                        *pointer.pointee) &&
                                    !packed_store)))) {
                        fail(value.location, "pointer memory operation type or volatile metadata mismatch");
                    }
                }
            } else if (value.kind == ValueKind::GlobalLoad ||
                       value.kind == ValueKind::GlobalStore) {
                if (value.slot || value.callee || value.rare->patch_sink ||
                    !value.call_arguments.empty() || !value.object ||
                    value.object->value >= hir_module.objects.size()) {
                    fail(value.location, "global operation has an invalid object");
                } else {
                    const auto& object = hir_module.object(*value.object);
                    const auto& object_type = hir_module.type(object.type);
                    if (!managed_value_type(hir_module, object.type) ||
                        value.is_volatile_access != object_type.is_volatile) {
                        fail(value.location, "global operation type or volatile metadata mismatch");
                    } else if (value.kind == ValueKind::GlobalLoad &&
                               (value.type != object.type || !value.operands.empty())) {
                        fail(value.location, "invalid global-load operation");
                    } else if (value.kind == ValueKind::GlobalStore &&
                               (object_type.is_const ||
                                value.type != *hir_module.builtin(BuiltinType::Void) ||
                                value.operands.size() != 1 ||
                                value.operands.front().value >= function.values.size() ||
                                !representation_compatible(
                                    hir_module,
                                    function.values[value.operands.front().value].type,
                                    object.type))) {
                        fail(value.location, "invalid global-store operation");
                    }
                }
            } else if (value.kind == ValueKind::FunctionAddress) {
                const auto& pointer = hir_module.type(value.type);
                if (!value.callee || value.slot || value.object ||
                    value.rare->patch_sink || value.call_signature ||
                    !value.operands.empty() || !value.call_arguments.empty() ||
                    pointer.kind != hir::Type::Kind::Pointer ||
                    !pointer.pointee ||
                    !hir::callable_as(hir_module, *value.callee, *pointer.pointee)) {
                    fail(value.location, "invalid typed function address");
                }
            } else if (value.kind == ValueKind::Atomic) {
                // Validated above; this branch keeps atomic volatile metadata
                // out of the pure-value catch-all below.
            } else if (value.kind == ValueKind::Call) {
                const auto signature = hir::call_signature(
                    hir_module, value.callee, value.call_signature);
                // A record result delivered into a slot of the record's type.
                const auto same_record = [&](hir::TypeId left, hir::TypeId right) {
                    const auto& x = hir_module.type(left);
                    const auto& y = hir_module.type(right);
                    return x.kind == hir::Type::Kind::Record && x.record &&
                           y.kind == hir::Type::Kind::Record && x.record == y.record;
                };
                if (!signature) {
                    fail(value.location, "call has an invalid callee");
                } else if (value.slot &&
                           (value.slot->value >= function.slots.size() ||
                            !same_record(function.slots[value.slot->value].type,
                                         value.type) ||
                            value.must_tail)) {
                    fail(value.location, "call result slot disagrees with its record");
                } else {
                    const auto& callee = *signature;
                    if (value.call_signature) {
                        if (value.operands.empty() ||
                            value.operands.front().value >=
                                function.values.size()) {
                            fail(value.location,
                                 "indirect call has no target operand");
                        } else {
                            const auto& pointer = hir_module.type(
                                function.values[value.operands.front().value]
                                    .type);
                            if (pointer.kind != hir::Type::Kind::Pointer ||
                                pointer.pointee != value.call_signature)
                                fail(value.location, "indirect call target and "
                                                     "signature disagree");
                        }
                    }
                    const auto count_valid =
                        callee.variadic ? value.call_arguments.size() >=
                                              callee.parameters.size()
                                        : value.call_arguments.size() ==
                                              callee.parameters.size();
                    if (!count_valid ||
                        !unqualified_representation_compatible(hir_module, callee.result_type, value.type)) {
                        fail(value.location, "call signature mismatch");
                    } else {
                        std::size_t ordinary_index =
                            value.call_signature ? 1 : 0;
                        for (std::size_t index = 0;
                             index < value.call_arguments.size(); ++index) {
                            const auto& argument = value.call_arguments[index];
                            const bool unnamed =
                                index >= callee.parameters.size();
                            if (argument.unnamed != unnamed ||
                                (unnamed && !callee.variadic)) {
                                fail(value.location,
                                     "call variadic-prefix metadata mismatch");
                            }
                            if (argument.value.has_value() ==
                                argument.cell.has_value()) {
                                fail(value.location,
                                     "call argument must name exactly one "
                                     "value or parameter cell");
                                continue;
                            }
                            if (argument.value) {
                                const auto expected =
                                    unnamed ? argument.type
                                            : callee.parameters[index].type;
                                // A tail call forwards a caller output as
                                // its transport pointer.
                                const bool forwarded =
                                    !unnamed &&
                                    callee.parameters[index].mode !=
                                        ParameterMode::In;
                                const auto* actual =
                                    argument.value->value <
                                            function.values.size()
                                        ? &hir_module.type(
                                              function
                                                  .values[argument.value
                                                              ->value]
                                                  .type)
                                        : nullptr;
                                if (argument.native_piece_count) {
                                    if (!actual || argument.type != expected || forwarded ||
                                        argument.in_memory || (!hir_module.type(expected).record &&
                                        hir_module.type(expected).kind != hir::Type::Kind::Vector) ||
                                        ordinary_index + argument.native_piece_count > value.operands.size()) {
                                        fail(value.location, "invalid native argument pieces");
                                    } else {
                                        for (std::size_t part = 0; part < argument.native_piece_count; ++part) {
                                            const auto piece = value.operands[ordinary_index + part];
                                            if (piece.value >= function.values.size()) {
                                                fail(value.location, "native record argument piece has no value");
                                                continue;
                                            }
                                            const auto type = function.values[piece.value].type;
                                            if (!integer_type(hir_module, type) && !floating_type(hir_module, type) &&
                                                hir_module.type(type).kind != hir::Type::Kind::Vector)
                                                fail(value.location, "native record argument piece has no register type");
                                        }
                                    }
                                } else if (argument.in_memory) {
                                    // The address of a record of the
                                    // parameter's type.
                                    if (!actual || argument.type != expected ||
                                        unnamed || forwarded ||
                                        actual->kind != hir::Type::Kind::Pointer ||
                                        !actual->pointee ||
                                        !same_record(*actual->pointee, expected)) {
                                        fail(value.location,
                                             "call memory argument is not the "
                                             "address of its record");
                                    }
                                } else if (!actual || argument.type != expected ||
                                    (forwarded
                                         ? !value.must_tail ||
                                               actual->kind !=
                                                   hir::Type::Kind::Pointer ||
                                               !actual->pointee ||
                                               !hir::same_callable_type(
                                                   hir_module, *actual->pointee,
                                                   expected)
                                         : !unqualified_representation_compatible(
                                               hir_module,
                                               function.values[argument.value->value].type,
                                               expected))) {
                                    fail(value.location,
                                         "call value argument type or mode "
                                         "mismatch");
                                }
                                if (ordinary_index >= value.operands.size() ||
                                    value.operands[ordinary_index] !=
                                        *argument.value) {
                                    fail(value.location,
                                         "call ordinary operand list disagrees "
                                         "with argument cells");
                                }
                                ordinary_index += std::max(1U, argument.native_piece_count);
                            } else if (unnamed ||
                                       (callee.parameters[index].mode ==
                                            ParameterMode::In &&
                                        (!callee.parameters[index]
                                              .physical_location ||
                                         *callee.parameters[index]
                                                 .physical_location ==
                                             "auto")) ||
                                       argument.cell->value >=
                                           function.slots.size() ||
                                       function.slots[argument.cell->value]
                                               .type !=
                                           callee.parameters[index].type ||
                                       argument.type !=
                                           callee.parameters[index].type) {
                                fail(value.location,
                                     "call argument type mismatch");
                            }
                        }
                        if (ordinary_index != value.operands.size()) {
                            fail(value.location,
                                 "call has unassociated ordinary operands");
                        }
                    }
                }
                if (value.rare->patch_sink || value.object ||
                    value.is_volatile_access) {
                    fail(value.location,
                         "call carries unrelated operation metadata");
                }
            } else if (value.kind == ValueKind::PatchValue) {
                const bool valid_type =
                    value.type.value < hir_module.types.size();
                if (value.slot || value.callee || value.object ||
                    value.is_volatile_access || !valid_type ||
                    (valid_type && (!integer_type(hir_module, value.type) ||
                                    type_bits(hir_module, value.type) > 64))) {
                    fail(value.location, "invalid patch-value operation");
                }
                const auto bits =
                    valid_type ? type_bits(hir_module, value.type) : 0;
                if (bits == 0 ||
                    (!value.rare->patch_initial_address &&
                     !fits_unsigned({value.integer, value.integer_high},
                                    bits))) {
                    fail(value.location,
                         "patch initial bits do not fit its type");
                }
                if (value.rare->patch_initial_address) {
                    const auto& address = *value.rare->patch_initial_address;
                    const bool identity_valid =
                        (address.kind == data::AddressKind::Object &&
                         address.object &&
                         address.object->value < hir_module.objects.size()) ||
                        (address.kind == data::AddressKind::Function &&
                         address.function &&
                         address.function->value < hir_module.functions.size()) ||
                        (address.kind == data::AddressKind::Label &&
                         address.label &&
                         address.label->value < hir_module.labels.size());
                    if (!identity_valid || bits != hir_module.address_bits ||
                        value.integer != 0 || value.integer_high != 0) {
                        fail(value.location,
                             "invalid relocatable patch initial");
                    }
                }
                const auto [patch, first_use] = patch_ids.emplace(value.rare->patch_id, &value);
                if (!first_use && (patch->second->type != value.type ||
                    patch->second->integer != value.integer ||
                    patch->second->integer_high != value.integer_high ||
                    patch->second->rare->patch_initial_address != value.rare->patch_initial_address ||
                    patch->second->rare->patch_sink != value.rare->patch_sink)) {
                    fail(value.location, "inconsistent uses of a shared patch-value site");
                }
                if (value.rare->patch_sink &&
                    value.rare->patch_sink->object.value >=
                        hir_module.objects.size()) {
                    fail(value.location, "patch-value sink is out of range");
                } else if (value.rare->patch_sink) {
                    const auto storage_bytes = patch_address_storage_bytes(
                        value.rare->patch_sink->representation, hir_module.address_bits);
                    if (!storage_bytes || value.rare->patch_sink->storage_bytes != storage_bytes) {
                        fail(value.location, "invalid patch-value sink representation");
                    }
                    const auto& sink = hir_module.object(
                        value.rare->patch_sink->object);
                    if (!sink.definition) {
                        fail(value.location,
                             "patch-value sink object is not a definition");
                    }
                }
            } else if (value.slot || value.callee || value.object ||
                       value.rare->patch_sink || value.call_signature ||
                       (value.is_volatile_access && value.kind != ValueKind::MachineInstruction) ||
                       !value.call_arguments.empty()) {
                fail(value.location, "pure value carries operation metadata");
            }
        }
        const auto& terminator = block.terminator;
        if (terminator.value) {
            if (terminator.value->value >= function.values.size()) {
                fail(terminator.location, "terminator value is out of range");
            } else {
                const auto defining = *definition_block[terminator.value->value];
                if (defining != block.id &&
                    !dominates(block.id, defining)) {
                    fail(terminator.location,
                         "terminator value definition does not dominate its use");
                }
            }
        }
        if (terminator.kind == TerminatorKind::Return) {
            if (!terminator.successors.empty()) {
                fail(terminator.location, "return has successors");
            } else if (void_type(hir_module, function.result_type) != !terminator.value) {
                fail(terminator.location, "return payload does not match function result");
            } else if (terminator.in_memory) {
                // The address of a record of the result's type.
                const auto& result = hir_module.type(function.result_type);
                const auto* address = terminator.value->value < function.values.size()
                    ? &hir_module.type(function.values[terminator.value->value].type)
                    : nullptr;
                if (!address || address->kind != hir::Type::Kind::Pointer ||
                    !address->pointee || result.kind != hir::Type::Kind::Record ||
                    hir_module.type(*address->pointee).kind != hir::Type::Kind::Record ||
                    hir_module.type(*address->pointee).record != result.record) {
                    fail(terminator.location,
                         "memory return is not the address of the result record");
                }
            } else if (terminator.value && terminator.value->value < function.values.size() &&
                       !unqualified_representation_compatible(
                           hir_module, function.values[terminator.value->value].type, function.result_type)) {
                fail(terminator.location, "return value type mismatch");
            }
        } else if (terminator.kind == TerminatorKind::ConditionalBranch) {
            if (!terminator.value || terminator.successors.size() != 2 ||
                terminator.value->value >= function.values.size() ||
                function.values[terminator.value->value].type !=
                    hir_module.builtin(BuiltinType::Bool)) {
                fail(terminator.location, "invalid conditional branch");
            }
        } else if (terminator.kind == TerminatorKind::Branch) {
            if (terminator.value || terminator.successors.size() != 1) {
                fail(terminator.location, "invalid branch");
            }
        } else if (terminator.kind == TerminatorKind::IndirectBranch) {
            // A jump naming its label has only that edge. A computed
            // target may reach every addressable label in the function.
            std::optional<hir::LabelId> known;
            if (terminator.value && terminator.value->value < function.values.size() &&
                terminator.successors.size() == 1) {
                const auto& address = function.values[terminator.value->value];
                if (address.kind == ValueKind::LabelAddress) known = address.label;
            }
            std::vector<BlockId> label_targets;
            label_targets.reserve(function.labels.size());
            for (const auto& label : function.labels) {
                if ((!known || label.label == *known) && label.label.value < hir_module.labels.size() &&
                    computed_goto_target(hir_module.label(label.label)) &&
                    std::ranges::find(label_targets, label.block) == label_targets.end())
                    label_targets.push_back(label.block);
            }
            if (external_label_transfer(function, terminator, hir_module)) continue;
            if (!terminator.value ||
                terminator.value->value >= function.values.size() ||
                !label_type(
                    hir_module,
                    function.values[terminator.value->value].type) ||
                label_targets.empty() || terminator.successors != label_targets) {
                fail(terminator.location, "invalid indirect branch");
            }
        } else if ((terminator.kind == TerminatorKind::Unreachable ||
                    terminator.kind == TerminatorKind::Trap) &&
                   (terminator.value || !terminator.successors.empty())) {
            fail(terminator.location,
                 "invalid unreachable or trap terminator");
        }
    }
    return valid;
}

bool verify(const ManagedModule& module, const hir::Module& hir_module,
            Diagnostics& diagnostics, unsigned jobs) {
    struct BodyVerification {
        DiagnosticBuffer messages;
        bool valid{true};
    };
    std::vector<BodyVerification> bodies;
    if (worker_count(module.functions.size(), jobs) > 1) {
        bodies.resize(module.functions.size());
        run_jobs(bodies.size(), jobs, [&](std::size_t index) {
            const auto& function = module.functions[index];
            if (function.source.value >= hir_module.functions.size()) return;
            auto& result = bodies[index];
            Diagnostics messages(diagnostics, result.messages);
            result.valid = verify_function(function, hir_module, messages);
        });
    }
    bool valid = true;
    std::unordered_set<std::uint32_t> seen;
    std::map<std::pair<std::uint32_t, std::uint64_t>, std::uint32_t> seen_patch_sinks;
    std::unordered_map<std::uint32_t, hir::FunctionId> patch_owners;
    std::unordered_set<std::uint32_t> seen_patch_sink_objects;
    for (std::size_t index = 0; index < module.functions.size(); ++index) {
        const auto& function = module.functions[index];
        if (function.source.value >= hir_module.functions.size()) {
            diagnostics.error(function.location,
                              "invalid managed MIR: source function is out of range");
            valid = false;
            continue;
        }
        if (!seen.insert(function.source.value).second) {
            diagnostics.error(function.location,
                              "invalid managed MIR: duplicate function definition");
            valid = false;
        }
        if (!module.definitions.contains(function.source.value)) {
            diagnostics.error(function.location,
                              "invalid managed MIR: definition index omits function");
            valid = false;
        }
        if (hir_module.function(function.source).ownership !=
            hir::BodyOwnership::ManagedMir) {
            diagnostics.error(function.location,
                              "invalid managed MIR: HIR body owner disagrees");
            valid = false;
        }
        if (bodies.empty()) valid = verify_function(function, hir_module, diagnostics) && valid;
        else {
            bodies[index].messages.replay(diagnostics);
            valid = bodies[index].valid && valid;
        }
        for (const auto& value : function.values) {
            if (value.kind != ValueKind::PatchValue) continue;
            // A function's own expression owns its identity; the copies
            // that required inlining makes wait for check_patch_owners.
            if (!value.inline_site) {
                const auto [owner, first_use] =
                    patch_owners.emplace(value.rare->patch_id, function.source);
                if (!first_use && owner->second != function.source) {
                    diagnostics.error(value.location,
                        "invalid managed MIR: patch identity has multiple function owners");
                    valid = false;
                }
            }
            if (!value.rare->patch_sink) continue;
            const auto sink = std::pair{
                value.rare->patch_sink->object.value, value.rare->patch_sink->offset};
            seen_patch_sink_objects.insert(sink.first);
            const auto [site, first_sink] = seen_patch_sinks.emplace(sink, value.rare->patch_id);
            if (!first_sink && site->second != value.rare->patch_id) {
                diagnostics.error(
                    value.location,
                    "invalid managed MIR: patch sink is used by multiple sites");
                valid = false;
            }
            if (!module.object_definitions.contains(sink.first)) {
                diagnostics.error(
                    value.location,
                    "invalid managed MIR: patch sink definition is not owned");
                valid = false;
            }
        }
    }
    for (const auto source : module.definitions) {
        if (source >= hir_module.functions.size()) {
            diagnostics.error({}, "invalid managed MIR: definition index is out of range");
            valid = false;
        } else if (!seen.contains(source)) {
            diagnostics.error(hir_module.functions[source].location,
                              "invalid managed MIR: indexed definition is missing");
            valid = false;
        }
    }
    for (const auto& function : hir_module.functions) {
        if (function.ownership == hir::BodyOwnership::ManagedMir &&
            !module.definitions.contains(function.id.value)) {
            diagnostics.error(function.location,
                              "invalid managed MIR: owned HIR function is missing");
            valid = false;
        }
    }
    for (const auto source : module.object_definitions) {
        if (source >= hir_module.objects.size()) {
            diagnostics.error(
                {}, "invalid managed MIR: patch sink definition is out of range");
            valid = false;
        } else if (!seen_patch_sink_objects.contains(source)) {
            diagnostics.error(
                hir_module.objects[source].location,
                "invalid managed MIR: owned patch sink has no patch-value site");
            valid = false;
        }
    }
    return valid;
}

bool check_patch_owners(const ManagedModule& module,
                        const hir::Module& hir_module,
                        Diagnostics& diagnostics) {
    // The first copy of each identity in each function, in module order.
    std::map<std::uint32_t, std::vector<std::pair<const ManagedFunction*, const ManagedValue*>>> copies;
    for (const auto& function : module.functions) {
        std::unordered_set<std::uint32_t> seen;
        for (const auto& value : function.values) {
            if (value.kind == ValueKind::PatchValue && seen.insert(value.rare->patch_id).second)
                copies[value.rare->patch_id].emplace_back(&function, &value);
        }
    }
    bool valid = true;
    for (const auto& [identity, owners] : copies) {
        if (owners.size() < 2) continue;
        diagnostics.error(owners.front().second->location,
            "required inlining emits this $::patch in more than one function; "
            "a sinkless patch must have exactly one emitted identity");
        for (const auto& [function, value] : owners) {
            if (!value->inline_site) {
                diagnostics.note(function->location, "emitted out of line in '" +
                    hir_module.function(function->source).source_name + "'");
                continue;
            }
            // The call in the emitted function's own body.
            auto site = function->inline_sites[value->inline_site->value];
            while (site.parent) site = function->inline_sites[site.parent->value];
            diagnostics.note(site.location, "inlined here");
        }
        valid = false;
    }
    return valid;
}

} // namespace cross::mir
