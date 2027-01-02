// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/initializer.hpp"
#include "middle/mir_build.hpp"
#include "middle/mir_literals.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross::mir {

bool ManagedLowerer::initialize_string_array(const LocalBinding& binding,
                             const Expr& initializer) {
    const auto& array = hir_.type(binding.type);
    if (array.kind != hir::Type::Kind::Array || !array.element ||
        hir_.type(*array.element).kind != hir::Type::Kind::Builtin ||
        hir_.type(*array.element).builtin != BuiltinType::U8 ||
        initializer.kind != Expr::Kind::String || array.lanes == 0) {
        return false;
    }
    const auto required = initializer.rare->string_value.size() + 1;
    if (required > array.lanes) {
        diagnostics_.error(
            initializer.location,
            "string initializer does not fit in the u8 array");
        failed_ = true;
        return true;
    }

    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    const auto source_element = hir_.type(*array.element);
    const auto initialization_element = hir_.add_qualifiers(
        hir_.unqualified(*array.element), false,
        source_element.is_volatile);
    const auto qualified_base = decay_array_address(
        slot_address(binding, initializer.location), binding.type,
        initializer.location);
    const auto base = cast(
        qualified_base, hir_.pointer_to(initialization_element),
        initializer.location);
    const auto store_byte = [&](std::uint64_t index,
                                std::uint8_t byte) {
        const auto offset = constant(index, uptr, initializer.location);
        const auto address = indexed_address(
            base, offset, initialization_element,
            initializer.location);
        const auto value = constant(byte, initialization_element,
                                    initializer.location);
        if (!store_pointer(address, value, initializer.location, 1)) {
            failed_ = true;
        }
    };
    if (!source_element.is_volatile) {
        initializer::Plan plan;
        plan.items.push_back({&initializer, binding.type, 0, 1, std::nullopt});
        if (store_initializer_image(base, array.lanes, slot_alignment(binding), plan,
                                    initializer.location).front()) return true;
        for (std::size_t index = 0; index < required; ++index)
            store_byte(index, index < initializer.rare->string_value.size()
                ? static_cast<std::uint8_t>(initializer.rare->string_value[index]) : 0U);
        return true;
    }
    for (std::size_t index = 0;
         index < initializer.rare->string_value.size(); ++index) {
        store_byte(index, static_cast<std::uint8_t>(
                              initializer.rare->string_value[index]));
    }
    store_byte(initializer.rare->string_value.size(), 0);

    if (required == array.lanes) return true;
    if (array.lanes - required <= 16) {
        for (std::uint64_t index = required; index < array.lanes;
             ++index) {
            store_byte(index, 0);
        }
        return true;
    }
    zero_fill(base, initialization_element, required, array.lanes,
              initializer.location);
    return true;
}

// Zeroes the elements [first, limit) at `base`, at least one, in a loop
// that tests after its body, as the assignment proof can follow. Each
// element is aligned to `alignment`, zero meaning its natural alignment.
void ManagedLowerer::zero_fill(ValueId base, hir::TypeId element, std::uint64_t first,
               std::uint64_t limit, SourceLocation location,
               unsigned alignment) {
    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    const auto initial = constant(first, uptr, location);
    const auto preheader = *current_block_;
    const auto body = new_block(location);
    const auto test = new_block(location);
    const auto end = new_block(location);
    terminate(TerminatorKind::Branch, location, std::nullopt, {body});

    enter(body);
    const auto index = add_value(ValueKind::Phi, uptr, location);
    const auto address = indexed_address(base, index, element, location);
    auto zero = constant(0, vector_type(hir_, element) ? *hir_.type(element).element : element,
                         location);
    if (vector_type(hir_, element)) {
        const auto lanes = zero;
        zero = add_value(ValueKind::Splat, element, location);
        current_.values[zero.value].operands.push_back(lanes);
    }
    if (!store_pointer(address, zero, location, alignment)) {
        failed_ = true;
    }
    const auto next = integer_binary(BinaryOperation::Add, uptr, index,
                                     constant(1, uptr, location), location);
    terminate(TerminatorKind::Branch, location, std::nullopt, {test});

    enter(test);
    const auto condition = integer_binary(
        BinaryOperation::UnsignedLess, *hir_.builtin(BuiltinType::Bool),
        next, constant(limit, uptr, location), location);
    terminate(TerminatorKind::ConditionalBranch, location, condition,
              {body, end});
    current_.values[index.value].incoming = {{preheader, initial}, {test, next}};
    enter(end);
}

bool ManagedLowerer::initialize_empty_dynamic_array(const LocalBinding& binding,
                                    SourceLocation location) {
    if (!binding.dynamic_address || !binding.dynamic_size) return false;
    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    const auto& array = hir_.type(binding.type);
    const bool is_volatile = array.is_volatile ||
                             (array.element &&
                              hir_.type(*array.element).is_volatile);
    const auto byte = hir_.add_qualifiers(
        *hir_.builtin(BuiltinType::U8), false, is_volatile);
    const auto base = cast(*binding.dynamic_address,
                           hir_.pointer_to(byte), location);
    const auto initial = constant(0, uptr, location);
    const auto preheader = *current_block_;
    const auto test = new_block(location);
    const auto body = new_block(location);
    const auto end = new_block(location);
    terminate(TerminatorKind::Branch, location, std::nullopt, {test});

    enter(test);
    const auto index = add_value(ValueKind::Phi, uptr, location);
    const auto condition = add_value(
        ValueKind::Binary, *hir_.builtin(BuiltinType::Bool), location);
    current_.values[condition.value].binary =
        BinaryOperation::UnsignedLess;
    current_.values[condition.value].operands = {
        index, *binding.dynamic_size};
    terminate(TerminatorKind::ConditionalBranch, location,
              condition, {body, end});

    enter(body);
    const auto address = indexed_address(base, index, byte, location);
    const auto zero = constant(0, byte, location);
    if (!store_pointer(address, zero, location, 1)) return false;
    const auto one = constant(1, uptr, location);
    const auto next = integer_binary(BinaryOperation::Add, uptr,
                                     index, one, location);
    const auto backedge = *current_block_;
    terminate(TerminatorKind::Branch, location, std::nullopt, {test});
    current_.values[index.value].incoming = {
        {preheader, initial}, {backedge, next}};
    enter(end);
    return true;
}

bool ManagedLowerer::require_dynamic_array_extent(ValueId count,
                                  std::uint64_t minimum,
                                  SourceLocation location) {
    if (minimum == 0) return true;
    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    const auto required = constant(minimum, uptr, location);
    const auto too_small = add_value(
        ValueKind::Binary, *hir_.builtin(BuiltinType::Bool), location);
    current_.values[too_small.value].binary =
        BinaryOperation::UnsignedLess;
    current_.values[too_small.value].operands = {count, required};
    const auto trap = new_block(location);
    const auto ready = new_block(location);
    terminate(TerminatorKind::ConditionalBranch, location, too_small,
              {trap, ready});

    enter(trap);
    const auto operation = add_effectful(
        ValueKind::Intrinsic, *hir_.builtin(BuiltinType::Void), location);
    current_.values[operation.value].intrinsic =
        IntrinsicOperation::Trap;
    terminate(TerminatorKind::Trap, location, std::nullopt, {});
    enter(ready);
    return true;
}

// -fbounds-trap: trap unless `index` selects one of the array's elements
// or forms its one-past address. The index compares as an unsigned value
// as wide as an address or the index, so a negative index is out of range.
void ManagedLowerer::require_subscript_in_bounds(ValueId index, std::uint64_t fixed_count,
                                 std::optional<ValueId> dynamic_count,
                                 bool one_past, SourceLocation location) {
    const auto index_type = current_.values[index.value].type;
    const auto bits = type_bits(hir_, index_type);
    if (const auto& value = current_.values[index.value];
        !dynamic_count && value.kind == ValueKind::ConstantInteger) {
        const UInt128 constant_index{value.integer, value.integer_high};
        const bool negative =
            signed_type(hir_, index_type) && bit(constant_index, bits - 1U);
        if (!negative && (one_past ? !(UInt128{fixed_count} < constant_index)
                                   : constant_index < UInt128{fixed_count}))
            return;
    }
    const auto compare_type = *hir_.builtin(
        bits <= hir_.address_bits ? BuiltinType::Uptr
        : bits <= 64 ? BuiltinType::U64 : BuiltinType::U128);
    const auto wide = cast(index, compare_type, location);
    const auto limit = dynamic_count
        ? cast(*dynamic_count, compare_type, location)
        : constant(UInt128{fixed_count}, compare_type, location);
    const auto in_bounds = add_value(
        ValueKind::Binary, *hir_.builtin(BuiltinType::Bool), location);
    current_.values[in_bounds.value].binary = one_past
        ? BinaryOperation::UnsignedLessEqual : BinaryOperation::UnsignedLess;
    current_.values[in_bounds.value].operands = {wide, limit};
    require_bounds_condition(in_bounds, location, true);
}

// -fobject-bounds-trap: trap unless the object that the address leads to,
// where optimization shows which one, holds as many bytes there.
void ManagedLowerer::require_within_object(ValueId address, ValueId bytes, SourceLocation location) {
    if (!object_checks_) return;
    const auto within = add_value(ValueKind::Intrinsic, *hir_.builtin(BuiltinType::Bool), location);
    current_.values[within.value].intrinsic = IntrinsicOperation::WithinObject;
    current_.values[within.value].operands = {address, bytes};
    require_bounds_condition(within, location, true);
}

void ManagedLowerer::require_within_object(ValueId address, hir::TypeId type, SourceLocation location) {
    if (object_checks_)
        require_within_object(address, constant(UInt128{storage_size(hir_, type, target_)},
                                                *hir_.builtin(BuiltinType::Uptr), location), location);
}

void ManagedLowerer::require_output_channel(ValueId pointer, SourceLocation location) {
    if (bounds_checks_) require_bounds_condition(booleanize(pointer, location), location);
}

void ManagedLowerer::require_bounds_condition(ValueId valid, SourceLocation location,
                              bool array_subscript) {
    const auto ready = new_block(location);
    const auto trap = new_block(location);
    terminate(TerminatorKind::ConditionalBranch, location, valid, {ready, trap});
    enter(trap);
    const auto operation = add_effectful(
        ValueKind::Intrinsic, *hir_.builtin(BuiltinType::Void), location);
    current_.values[operation.value].intrinsic = IntrinsicOperation::Trap;
    current_.values[operation.value].array_bounds_trap = array_subscript;
    terminate(TerminatorKind::Trap, location, std::nullopt, {});
    enter(ready);
}

// Copies the regions of an aggregate value that initializes a part of
// the object at `base`, before the entries that replace its other parts.
bool ManagedLowerer::copy_initializer_value(ValueId base, bool object_volatile,
                            const initializer::Item& item,
                            std::optional<DesignatorAddress> prepared,
                            bool backwards) {
    const auto location = item.expression->location;
    const auto source = prepared ? prepared
        : lower_designator_address(*item.expression, ObjectAccess::Value);
    if (!source) {
        diagnostics_.error(location, "an aggregate initializer entry requires an object or value of its type");
        return false;
    }
    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    const auto byte = *hir_.builtin(BuiltinType::U8);
    const bool source_volatile = hir_.type(source->type).is_volatile;
    const auto unit_type = [&](std::uint64_t size, bool is_volatile) {
        const auto builtin = size == 1 ? BuiltinType::U8 : size == 2 ? BuiltinType::U16
            : size == 4 ? BuiltinType::U32 : size == 8 ? BuiltinType::U64 : BuiltinType::U128;
        return hir_.add_qualifiers(*hir_.builtin(builtin), false, is_volatile);
    };
    // The address of unit `index`, of type `unit`, `offset` bytes plus
    // `extra` into the object at `from`.
    const auto address = [&](ValueId from, std::uint64_t offset, std::optional<ValueId> extra,
                             ValueId index, hir::TypeId unit) {
        auto at = cast(from, hir_.pointer_to(byte), location);
        if (offset != 0) at = indexed_address(at, constant(offset, uptr, location), byte, location);
        if (extra) at = indexed_address(at, *extra, byte, location);
        return indexed_address(cast(at, hir_.pointer_to(unit), location), index, unit, location);
    };
    const auto aligned = [](unsigned alignment, std::uint64_t offset) {
        while (alignment > 1 && offset % alignment != 0) alignment /= 2;
        return std::max(alignment, 1U);
    };
    // Emits `body(index)` for each index below `count`, in a loop unless
    // there are few.
    const auto repeat = [&](std::uint64_t count, std::uint64_t unrolled, const auto& body) {
        if (count <= unrolled) {
            for (std::uint64_t index = 0; index < count; ++index) body(constant(index, uptr, location));
            return;
        }
        const auto preheader = *current_block_;
        const auto test = new_block(location);
        const auto loop = new_block(location);
        const auto end = new_block(location);
        const auto initial = constant(0, uptr, location);
        terminate(TerminatorKind::Branch, location, std::nullopt, {test});
        enter(test);
        const auto index = add_value(ValueKind::Phi, uptr, location);
        const auto condition = integer_binary(BinaryOperation::UnsignedLess,
            *hir_.builtin(BuiltinType::Bool), index, constant(count, uptr, location), location);
        terminate(TerminatorKind::ConditionalBranch, location, condition, {loop, end});
        enter(loop);
        body(index);
        const auto next = integer_binary(BinaryOperation::Add, uptr, index,
                                         constant(1, uptr, location), location);
        const auto backedge = *current_block_;
        terminate(TerminatorKind::Branch, location, std::nullopt, {test});
        current_.values[index.value].incoming = {{preheader, initial}, {backedge, next}};
        enter(end);
    };
    const auto widest = std::max(1U, hir_.address_bits / 8U);
    // Copies one region, `extra` bytes past its offset.
    const auto copy = [&](const InitializerValueRegion& region, std::optional<ValueId> extra,
                          unsigned source_alignment, unsigned alignment) {
        if (region.mask) {
            // The other bits of a bit-field's unit keep the object's value.
            const auto load_type = unit_type(region.size, source_volatile);
            const auto store_type = unit_type(region.size, object_volatile);
            const auto value_type = unit_type(region.size, false);
            const auto zero = constant(0, uptr, location);
            const auto unit = static_cast<unsigned>(region.size);
            const auto from = load_pointer(address(source->address, region.offset, extra, zero, load_type),
                                           location, std::min(unit, aligned(source_alignment, region.offset)));
            const auto to = address(base, item.offset + region.offset, extra, zero, store_type);
            const auto target_alignment = std::min(unit, aligned(alignment, region.offset));
            const auto old = load_pointer(to, location, target_alignment);
            if (!from || !old) {
                failed_ = true;
                return;
            }
            const auto mask = constant(*region.mask, value_type, location);
            const auto keep = constant(mask_to(bit_not(*region.mask), unit * 8U), value_type, location);
            const auto from_bits = integer_binary(BinaryOperation::BitAnd, value_type,
                cast(*from, value_type, location), mask, location);
            const auto old_bits = integer_binary(BinaryOperation::BitAnd, value_type,
                cast(*old, value_type, location), keep, location);
            const auto merged = integer_binary(BinaryOperation::BitOr, value_type,
                from_bits, old_bits, location);
            const auto stored = store_pointer(to, cast(merged, store_type, location), location, target_alignment);
            if (!stored) {
                failed_ = true;
                return;
            }
            // Like a bit-field's carrier, the unit may access any type.
            for (const auto access : {*from, *old, *stored}) current_.values[access.value].type_classes = 0;
            return;
        }
        if (!source_volatile && !object_volatile) {
            // Runs of equal units, each in a loop unless short.
            auto units = plan_memory_units(
                region.size, aligned(source_alignment, region.offset),
                aligned(alignment, region.offset), current_.processor(subtarget_), options_);
            if (backwards) std::ranges::reverse(units);
            for (std::size_t first = 0; first < units.size();) {
                auto last = first;
                while (last + 1 < units.size() && units[last + 1].bytes == units[first].bytes &&
                       units[last + 1].vector == units[first].vector) ++last;
                const auto offset = region.offset + units[backwards ? last : first].offset;
                const auto type = memory_unit_type(hir_, units[first]);
                const auto unit = units[first].bytes;
                const auto load_alignment = std::min(unit, aligned(source_alignment, offset));
                const auto store_alignment = std::min(unit, aligned(alignment, offset));
                const auto count = last - first + 1;
                // Units at constant offsets, or a loop of them.
                const auto at = [&](ValueId from, std::uint64_t bytes) {
                    auto pointer = cast(from, hir_.pointer_to(byte), location);
                    if (bytes != 0)
                        pointer = indexed_address(pointer, constant(bytes, uptr, location), byte, location);
                    if (extra) pointer = indexed_address(pointer, *extra, byte, location);
                    return cast(pointer, hir_.pointer_to(type), location);
                };
                const auto move = [&](ValueId from, ValueId to) {
                    const auto value = load_pointer(from, location, load_alignment);
                    if (!value || !store_pointer(to, *value, location, store_alignment)) failed_ = true;
                };
                if (count <= straight_unit_limit(options_)) {
                    for (std::uint64_t index = 0; index < count; ++index) {
                        const auto displacement = (backwards ? count - 1 - index : index) * unit;
                        const auto from = at(source->address, offset + displacement);
                        const auto to = at(base, item.offset + offset + displacement);
                        move(from, to);
                    }
                } else {
                    repeat(count, 0, [&](ValueId index) {
                        if (backwards)
                            index = integer_binary(BinaryOperation::Subtract, uptr,
                                constant(count - 1, uptr, location), index, location);
                        const auto from = address(source->address, offset, extra, index, type);
                        const auto to = address(base, item.offset + offset, extra, index, type);
                        move(from, to);
                    });
                }
                first = last + 1;
            }
            return;
        }
        for (std::uint64_t done = 0; done < region.size;) {
            const auto offset = region.offset + done;
            auto size = static_cast<std::uint64_t>(std::min({widest,
                aligned(source_alignment, offset), aligned(alignment, offset)}));
            while (size > region.size - done) size /= 2;
            const auto count = (region.size - done) / size;
            const auto load_type = unit_type(size, source_volatile);
            const auto store_type = unit_type(size, object_volatile);
            const auto unit = static_cast<unsigned>(size);
            repeat(count, 8, [&](ValueId index) {
                const auto value = load_pointer(address(source->address, offset, extra, index, load_type),
                                                location, unit);
                if (!value) {
                    failed_ = true;
                    return;
                }
                const auto to = address(base, item.offset + offset, extra, index, store_type);
                const auto stored = cast(*value, store_type, location);
                if (!store_pointer(to, stored, location, unit)) failed_ = true;
            });
            done += count * size;
        }
    };
    for (std::size_t index = 0; index < item.regions.size(); ++index) {
        const auto& region = item.regions[backwards ? item.regions.size() - 1 - index : index];
        if (region.count == 1) {
            copy(region, std::nullopt, source->alignment, item.alignment);
            continue;
        }
        // Each copy of a repeated region is `stride` bytes after the last.
        repeat(region.count, 2, [&](ValueId element) {
            const auto extra = integer_binary(BinaryOperation::Multiply, uptr, element,
                                              constant(region.stride, uptr, location), location);
            copy(region, extra, aligned(source->alignment, region.stride),
                 aligned(item.alignment, region.stride));
        });
    }
    return !failed_;
}

// The alignment that lets the target store a local aggregate's
// register-wide units with single accesses where accesses below it take
// more, or one.
unsigned ManagedLowerer::unit_slot_alignment(hir::TypeId type) const {
    const auto& object = hir_.type(type);
    if (object.kind != hir::Type::Kind::Record && object.kind != hir::Type::Kind::Array)
        return 1;
    const auto size = hir::layout_size(hir_, type, target_).value_or(0);
    const auto natural = std::max(storage_alignment(hir_, type, target_),
        static_cast<unsigned>(hir::natural_alignment(hir_, type, target_).value_or(1)));
    const auto unit = static_cast<unsigned>(std::min<std::uint64_t>(
        std::bit_floor(std::max<std::uint64_t>(size, 1)), current_.processor(subtarget_).integer_register_bits() / 8U));
    return unit > natural &&
                   current_.processor(subtarget_).memory_access_instructions(options_, {unit, natural, true, false}) != 1 &&
                   current_.processor(subtarget_).memory_access_instructions(options_, {unit, unit, true, false}) == 1
               ? unit : 1U;
}

// The alignment of a slot's storage, as the targets lay it out.
unsigned ManagedLowerer::slot_alignment(const LocalBinding& binding) const {
    return std::max({storage_alignment(hir_, binding.type, target_),
        static_cast<unsigned>(hir::natural_alignment(hir_, binding.type, target_).value_or(1)),
        current_.slots[binding.slot.value].minimum_alignment});
}

// The bits a scalar entry stores when they are a translation-time
// constant: an integer, or a floating value of the entry's own format or
// zero, converted as assignment converts it.
std::optional<UInt128> ManagedLowerer::constant_entry_bits(const Expr& entry, hir::TypeId type) {
    const auto* expression = &entry;
    while (expression->kind == Expr::Kind::Parenthesized && expression->left)
        expression = expression->left.get();
    const auto& destination = hir_.type(type);
    if (destination.kind != hir::Type::Kind::Builtin || destination.is_volatile ||
        destination.is_atomic) return std::nullopt;
    const auto bits = type_bits(hir_, type);
    // A literal integer, under signs and complements, evaluates nothing.
    const auto* operand = expression;
    while (operand && ((operand->kind == Expr::Kind::Unary &&
                        (operand->text == "-" || operand->text == "+" || operand->text == "~")) ||
                       operand->kind == Expr::Kind::Parenthesized))
        operand = operand->left.get();
    if (operand && operand->kind == Expr::Kind::Integer) {
        const auto parsed = patch_initial(*expression, hir_.address_bits);
        if (!parsed) return std::nullopt;
        if (destination.builtin == BuiltinType::Bool) return UInt128{parsed->value != UInt128{} ? 1U : 0U};
        if (integer_type(hir_, type)) return mask_to(parsed->value, bits);
        if (floating_type(hir_, type) && parsed->value == UInt128{} &&
            destination.builtin != BuiltinType::F80) return UInt128{};
        return std::nullopt;
    }
    if (expression->kind == Expr::Kind::Floating && floating_type(hir_, type) &&
        destination.builtin != BuiltinType::F80) {
        const auto parsed = parse_floating(*expression, hir_.address_bits);
        if (!parsed) return std::nullopt;
        if (parsed->bits == 0 && parsed->bits_high == 0) return UInt128{};
        if (parsed->type == destination.builtin && bits <= 64) return UInt128{parsed->bits};
    }
    return std::nullopt;
}

// Keep the two ends of each long zero fill in the image. In between,
// whole alignment periods use the same units, and the fill will be a
// loop even at its reduced length. Keep the last period intact since
// the planner can choose narrower units near the end of the object.
std::vector<ManagedLowerer::InitializerGap> ManagedLowerer::initializer_gaps(const initializer::Plan& plan,
                                              std::uint64_t size, unsigned alignment) {
    const auto& cpu = current_.processor(subtarget_);
    const auto period = std::max({alignment, cpu.integer_register_bits() / 8U,
                                  transfer_vector(cpu, options_, true).bytes});
    const auto keep = (straight_unit_limit(options_) + 4ULL) * period;
    if (!std::has_single_bit(period) || size <= keep) return {};
    const auto sample = plan_memory_units(2ULL * period, std::nullopt, alignment,
                                          cpu, options_, MemoryUnitUse::Initializer);
    const auto width = sample.front();
    if (period % width.bytes || !std::ranges::all_of(sample, [&](const auto& unit) {
            return unit.bytes == width.bytes && unit.vector == width.vector;
        })) return {};

    std::vector<std::pair<std::uint64_t, std::uint64_t>> occupied;
    for (const auto& item : plan.items) {
        if (!item.expression || item.replaced) continue;
        auto bytes = item.bit_width ? item.unit_bytes :
            hir::layout_size(hir_, item.type, target_).value_or(size);
        if (!item.whole && hir_.type(item.type).kind == hir::Type::Kind::Array &&
            item.expression->kind == Expr::Kind::String)
            bytes = item.expression->rare->string_value.size() + 1;
        if (item.offset > size || bytes > size - item.offset) return {};
        occupied.emplace_back(item.offset, item.offset + bytes);
    }
    std::ranges::sort(occupied);
    occupied.emplace_back(size, size);
    std::vector<InitializerGap> gaps;
    std::uint64_t end = 0, removed = 0;
    for (const auto& [first, last] : occupied) {
        if (first > end && first - end >= keep + period) {
            const auto skip = (first - end - keep) / period * period;
            const auto resume = end + period * 2ULL + skip;
            removed += skip;
            gaps.push_back({resume, resume - removed, removed});
        }
        end = std::max(end, last);
    }
    return gaps;
}

// Stores, before the entries of an initializer run, the zero of every
// byte that no entry writes as a whole and the bytes of the constant
// entries, in the target's widest units, and marks the items whose bytes
// they wrote. A unit is stored when it holds such a zero byte, or when
// two constant entries make up all of it.
std::vector<bool> ManagedLowerer::store_initializer_image(ValueId base, std::uint64_t size,
                                          unsigned alignment,
                                          const initializer::Plan& plan,
                                          SourceLocation location,
                                          bool copied) {
    // Copied regions restart the unit planner with a new alignment.
    std::vector<InitializerGap> gaps;
    if (!copied && size > 4096) gaps = initializer_gaps(plan, size, alignment);
    const auto compact = [&](std::uint64_t offset) {
        const auto it = std::ranges::upper_bound(gaps, offset, {}, &InitializerGap::original);
        return it == gaps.begin() ? offset : offset - std::prev(it)->removed;
    };
    const auto expand = [&](std::uint64_t offset) {
        const auto it = std::ranges::upper_bound(gaps, offset, {}, &InitializerGap::compact);
        return it == gaps.begin() ? offset : offset + std::prev(it)->removed;
    };
    size = compact(size);
    enum class Kind : std::uint8_t { Zero, Constant, Runtime, Copied };
    std::vector<Kind> kinds(size, Kind::Zero);
    std::vector<std::uint8_t> image(size);
    // The bytes an entry stores, a bit-field's within its carrier.
    struct Constant {
        std::size_t item;
        std::uint64_t offset;
        std::vector<std::uint8_t> bytes;
    };
    std::vector<Constant> constants;
    const auto mark = [&](std::uint64_t from, std::uint64_t length, Kind kind) {
        for (auto at = from; at < std::min(size, from + length); ++at) kinds[at] = kind;
    };
    const auto encoded = [&](UInt128 value, unsigned bytes, hir::TypeId type) {
        const bool little = scalar_storage_order(type).value_or(target_.data_layout.byte_order) ==
            ByteOrder::Little;
        std::vector<std::uint8_t> result(bytes);
        for (unsigned index = 0; index < bytes; ++index)
            result[little ? index : bytes - 1U - index] =
                static_cast<std::uint8_t>(shift_right(value, index * 8U).low & 0xFFU);
        return result;
    };
    for (std::size_t index = 0; index < plan.items.size(); ++index) {
        const auto& item = plan.items[index];
        if (!item.expression || item.replaced) continue;
        const auto offset = compact(item.offset);
        if (item.whole) {
            for (const auto& region : item.regions) {
                if (region.mask) continue;
                for (std::uint64_t copy = 0; copy < region.count; ++copy)
                    mark(offset + region.offset + copy * region.stride, region.size,
                         copied ? Kind::Copied : Kind::Runtime);
            }
            continue;
        }
        const auto& type = hir_.type(item.type);
        if (type.kind == hir::Type::Kind::Array && item.expression->kind == Expr::Kind::String) {
            std::vector<std::uint8_t> bytes(item.expression->rare->string_value.begin(),
                                            item.expression->rare->string_value.end());
            bytes.push_back(0);
            if (offset + bytes.size() > size) continue;
            if (item.regions.empty()) {
                mark(offset, bytes.size(), Kind::Constant);
                constants.push_back({index, offset, std::move(bytes)});
                continue;
            }
            // Only the bytes that no later entry replaces.
            for (const auto& region : item.regions)
                for (std::uint64_t copy = 0; copy < region.count; ++copy) {
                    const auto start = region.offset + copy * region.stride;
                    const auto end = std::min<std::uint64_t>(start + region.size, bytes.size());
                    if (start >= end) continue;
                    mark(offset + start, end - start, Kind::Constant);
                    constants.push_back({index, offset + start, std::vector<std::uint8_t>(
                        bytes.begin() + static_cast<std::ptrdiff_t>(start),
                        bytes.begin() + static_cast<std::ptrdiff_t>(end))});
                }
            continue;
        }
        if (type.kind == hir::Type::Kind::Array || type.kind == hir::Type::Kind::Record) continue;
        if (item.bit_width) {
            // The carrier keeps its zero for the code that merges a
            // field into it.
            const auto value = constant_entry_bits(*item.expression, item.type);
            const auto carrier = item.unit_bytes;
            if (!value || carrier == 0 || carrier > 8 || offset + carrier > size) continue;
            const auto field = shift_left(mask_to(*value, *item.bit_width), item.bit_offset);
            constants.push_back({index, offset, encoded(field, carrier, item.type)});
            continue;
        }
        const auto value_size = type.kind == hir::Type::Kind::Builtin &&
                type.builtin == BuiltinType::F80
            ? std::uint64_t{10} : hir::natural_size(hir_, item.type, target_).value_or(0);
        const auto value = constant_entry_bits(*item.expression, item.type);
        if (value && value_size <= 8) {
            mark(offset, value_size, Kind::Constant);
            constants.push_back({index, offset,
                                 encoded(*value, static_cast<unsigned>(value_size), item.type)});
        } else {
            mark(offset, value_size, Kind::Runtime);
        }
    }

    const bool little = target_.data_layout.byte_order == ByteOrder::Little;
    // A vector initializer unit can hold only zero. For dense lists of
    // constants keep the actual bytes together, without a redundant
    // loop clearing storage that the scalar stores overwrite.
    const bool dense = options_.store_merging && options_.tree_dce &&
        (options_.optimize_for == OptimizationGoal::Size ||
         options_.optimize_for == OptimizationGoal::MinimumSize) &&
        size > straight_unit_limit(options_) * (current_.processor(subtarget_).integer_register_bits() / 8U) &&
        std::ranges::all_of(kinds, [](Kind kind) { return kind == Kind::Constant; });
    std::vector<MemoryUnit> units;
    for (auto at = kinds.begin(); at != kinds.end();) {
        const auto first = std::find_if_not(at, kinds.end(),
                                           [](Kind kind) { return kind == Kind::Copied; });
        const auto last = std::find(first, kinds.end(), Kind::Copied);
        const auto offset = static_cast<std::uint64_t>(first - kinds.begin());
        auto aligned = alignment;
        while (aligned > 1 && offset % aligned) aligned /= 2;
        for (auto unit : plan_memory_units(static_cast<std::uint64_t>(last - first),
                                           std::nullopt, aligned, current_.processor(subtarget_), options_,
                                           dense ? MemoryUnitUse::ScalarTransfer : MemoryUnitUse::Initializer)) {
            unit.offset += offset;
            units.push_back(unit);
        }
        at = last;
    }
    std::vector<bool> stored(units.size());
    const auto overlapping = [&](std::uint64_t from, std::uint64_t length) {
        std::vector<std::size_t> result;
        for (std::size_t unit = 0; unit < units.size(); ++unit)
            if (units[unit].offset < from + length && from < units[unit].offset + units[unit].bytes)
                result.push_back(unit);
        return result;
    };
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const auto begin = units[unit].offset, end = begin + units[unit].bytes;
        bool zero = false, runtime = false;
        for (auto at = begin; at < end; ++at) {
            zero = zero || kinds[at] == Kind::Zero;
            runtime = runtime || kinds[at] == Kind::Runtime;
        }
        unsigned inside = 0;
        for (const auto& constant : constants)
            inside += constant.offset >= begin && constant.offset + constant.bytes.size() <= end;
        stored[unit] = zero || (!runtime && inside >= 2);
    }
    // An entry folds when all of its bytes fit.
    std::vector<bool> folded(plan.items.size()), unfit(plan.items.size());
    for (const auto& constant : constants) {
        const auto covering = overlapping(constant.offset, constant.bytes.size());
        const bool fits = std::all_of(covering.begin(), covering.end(), [&](std::size_t unit) {
            if (!stored[unit]) return false;
            if (!units[unit].vector) return true;
            // A vector unit stores only zero.
            for (std::uint64_t at = 0; at < constant.bytes.size(); ++at) {
                const auto offset = constant.offset + at;
                if (offset >= units[unit].offset &&
                    offset < units[unit].offset + units[unit].bytes &&
                    constant.bytes[at] != 0) return false;
            }
            return true;
        });
        if (fits) folded[constant.item] = true;
        else unfit[constant.item] = true;
    }
    for (const auto& constant : constants) {
        if (unfit[constant.item]) {
            folded[constant.item] = false;
            continue;
        }
        for (std::uint64_t at = 0; at < constant.bytes.size(); ++at)
            image[constant.offset + at] |= constant.bytes[at];
    }

    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    const auto byte_pointer = current_.values[base.value].type;
    const auto unit_value = [&](const MemoryUnit& unit, hir::TypeId type) {
        if (unit.vector) {
            const auto lanes = constant(0, *hir_.type(type).element, location);
            const auto splat = add_value(ValueKind::Splat, type, location);
            current_.values[splat.value].operands.push_back(lanes);
            return splat;
        }
        UInt128 value{};
        for (unsigned index = 0; index < unit.bytes; ++index) {
            const auto byte = image[unit.offset + (little ? index : unit.bytes - 1U - index)];
            value = bit_or(value, shift_left(UInt128{byte}, index * 8U));
        }
        return constant(value, type, location);
    };
    const auto unit_pointer = [&](std::uint64_t offset, hir::TypeId type) {
        auto at = base;
        if (offset != 0)
            at = indexed_address(base, constant(offset, uptr, location),
                                 *hir_.type(byte_pointer).pointee, location);
        return cast(at, hir_.pointer_to(type, hir_.type(byte_pointer).address_space), location);
    };
    const auto limit = straight_unit_limit(options_);
    for (std::size_t unit = 0; unit < units.size();) {
        if (!stored[unit]) {
            ++unit;
            continue;
        }
        const auto type = memory_unit_type(hir_, units[unit]);
        const auto zero_unit = [&](std::size_t index) {
            if (!stored[index] || units[index].bytes != units[unit].bytes ||
                units[index].vector != units[unit].vector) return false;
            for (std::uint64_t at = 0; at < units[index].bytes; ++at)
                if (image[units[index].offset + at] != 0) return false;
            return true;
        };
        auto last = unit;
        while (zero_unit(unit) && last + 1 < units.size() && zero_unit(last + 1) &&
               units[last + 1].offset == units[last].offset + units[last].bytes) ++last;
        const auto alignment_at = [&](std::uint64_t offset) {
            auto at = alignment;
            while (at > 1 && offset % at != 0) at /= 2;
            return at >= units[unit].bytes ? 0U : at;
        };
        // With stack-backed addresses, cap straight fills by the same
        // byte budget even when the target can store a wider zero.
        const auto scalar_bytes = std::max(1U, current_.processor(subtarget_).integer_register_bits() / 8U);
        const auto cost = !options_.register_allocation && units[unit].vector
            ? units[unit].bytes / scalar_bytes : 1U;
        const auto start = expand(units[unit].offset);
        const auto count = (expand(units[last].offset) - start) / units[unit].bytes + 1;
        if (count > limit / cost) {
            zero_fill(unit_pointer(start, type), type, 0, count, location, alignment_at(start));
        } else {
            for (auto index = unit; index <= last; ++index) {
                const auto offset = expand(units[index].offset);
                const auto address = unit_pointer(offset, type);
                if (!store_pointer(address, unit_value(units[index], type), location,
                                   alignment_at(offset)))
                    failed_ = true;
            }
        }
        unit = last + 1;
    }
    return folded;
}

// Whether an entry is a string that initializes a u8 array.
bool ManagedLowerer::string_entry(const initializer::Item& item) const {
    const auto& type = hir_.type(item.type);
    return type.kind == hir::Type::Kind::Array && type.element &&
           hir_.type(*type.element).kind == hir::Type::Kind::Builtin &&
           hir_.type(*type.element).builtin == BuiltinType::U8 &&
           item.expression->kind == Expr::Kind::String;
}

void ManagedLowerer::store_string_entry(ValueId base, hir::TypeId byte, const initializer::Item& item) {
    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    const auto store_byte = [&](std::uint64_t at, std::uint8_t value) {
        const auto address = indexed_address(
            base, constant(at, uptr, item.expression->location), byte,
            item.expression->location);
        const auto stored = constant(value, byte, item.expression->location);
        if (!store_pointer(address, stored, item.expression->location, 1)) failed_ = true;
    };
    const auto item_size = hir::layout_size(hir_, item.type, target_).value_or(0);
    const auto required = item.expression->rare->string_value.size() + 1;
    if (required > item_size) {
        diagnostics_.error(item.expression->location,
                           "string initializer does not fit in the u8 array");
        failed_ = true;
        return;
    }
    // Only the bytes that no later entry replaces.
    const auto kept = [&](std::uint64_t at) {
        return item.regions.empty() || std::any_of(item.regions.begin(), item.regions.end(),
            [&](const InitializerValueRegion& region) {
                if (at < region.offset) return false;
                const auto copy = region.stride ? (at - region.offset) / region.stride : 0;
                return copy < region.count && at - region.offset - copy * region.stride < region.size;
            });
    };
    for (std::size_t at = 0; at < item.expression->rare->string_value.size(); ++at)
        if (kept(at))
            store_byte(item.offset + at,
                       static_cast<std::uint8_t>(item.expression->rare->string_value[at]));
    if (kept(required - 1)) store_byte(item.offset + required - 1, 0);
}

// The type a scalar entry's value converts to and its destination stores.
hir::TypeId ManagedLowerer::entry_type(bool object_volatile, const initializer::Item& item) {
    const auto& type = hir_.type(item.type);
    return type.is_atomic
        ? hir_.add_qualifiers(item.type, false, object_volatile)
        : hir_.add_qualifiers(hir_.unqualified(item.type), false,
                              object_volatile || type.is_volatile);
}

// The destination of a scalar entry, before its value.
std::optional<ManagedLowerer::EntryDestination> ManagedLowerer::entry_destination(ValueId base, hir::TypeId byte,
                                                  bool object_volatile,
                                                  const initializer::Item& item) {
    const auto& type = hir_.type(item.type);
    if (type.kind == hir::Type::Kind::Array ||
        type.kind == hir::Type::Kind::Record) {
        diagnostics_.error(
            item.expression->location,
            "nested aggregate initialization requires a brace list");
        failed_ = true;
        return std::nullopt;
    }
    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    const auto initialization_type = entry_type(object_volatile, item);
    const auto address_type = item.bit_width
                                  ? bit_field_storage_type(
                                        initialization_type, item.unit_bytes)
                                  : initialization_type;
    const auto offset = constant(item.offset, uptr,
                                 item.expression->location);
    const auto byte_address = indexed_address(
        base, offset, byte, item.expression->location);
    return EntryDestination{
        cast(byte_address, hir_.pointer_to(address_type), item.expression->location),
        initialization_type};
}

std::optional<ValueId> ManagedLowerer::entry_value(const initializer::Item& item,
                                   const EntryDestination& destination) {
    auto value = lower_expression(*item.expression, destination.type);
    if (!value) {
        failed_ = true;
        return std::nullopt;
    }
    return assignment_cast(*value, destination.type, item.expression->location);
}

void ManagedLowerer::store_entry(const initializer::Item& item, const EntryDestination& destination,
                 ValueId value) {
    if (item.bit_width) {
        const DesignatorAddress designator{
            destination.address, destination.type, item.alignment,
            BitFieldAccess{*item.bit_width, item.bit_offset, item.unit_bytes}};
        if (!store_bit_field(designator, value, item.expression->location)) {
            failed_ = true;
        }
        return;
    }
    if (atomic_object_type(hir_, item.type)) {
        (void)atomic_operation(
            AtomicOperation::Store,
            *hir_.builtin(BuiltinType::Void), {destination.address, value},
            MemoryOrder::SeqCst, item.expression->location,
            MemoryOrder::SeqCst,
            hir_.type(destination.type).is_volatile);
        return;
    }
    if (reversed_extended_float(destination.type)) {
        (void)store_extended_float(destination.address, destination.type, value,
                                   item.expression->location, item.alignment);
        return;
    }
    value = storage_order(value, destination.type, item.expression->location);
    const auto operation = add_effectful(
        ValueKind::PointerStore,
        *hir_.builtin(BuiltinType::Void),
        item.expression->location);
    auto& store = current_.values[operation.value];
    store.operands = {destination.address, value};
    store.type_classes = lvalue_classes(destination.type, destination.address);
    store.is_volatile_access = hir_.type(destination.type).is_volatile;
    store.memory_alignment = item.alignment;
}

bool ManagedLowerer::initialize_aggregate_items(
    ValueId base, hir::TypeId byte, bool object_volatile,
    const initializer::Plan& plan, const std::vector<bool>& folded,
    std::optional<DesignatorAddress> first_source) {
    std::unordered_map<const Expr*, unsigned> uses;
    for (const auto& item : plan.items) ++uses[item.expression];
    std::unordered_map<const Expr*, ValueId> values;
    std::unordered_map<const Expr*, DesignatorAddress> aggregates;
    for (std::size_t index = 0; index < plan.items.size(); ++index) {
        const auto& item = plan.items[index];
        if (!item.expression) {
            failed_ = true;
            continue;
        }
        if (index < folded.size() && folded[index]) continue;
        const bool vector = vector_type(hir_, item.type);
        if (item.whole) {
            if (uses[item.expression] == 1 && !vector) {
                (void)copy_initializer_value(base, object_volatile, item,
                                             index == 0 ? first_source : std::nullopt);
                continue;
            }
            auto found = aggregates.find(item.expression);
            if (found == aggregates.end()) {
                const auto location = item.expression->location;
                const auto type = hir_.unqualified(item.type);
                const auto alignment = storage_alignment(hir_, type, target_);
                const SlotId slot{static_cast<std::uint32_t>(current_.slots.size())};
                current_.slots.push_back({slot, location, type,
                    "$initializer.value." + std::to_string(slot.value), std::nullopt,
                    false, true, false, alignment, std::nullopt});
                add_scope_slot(slot);
                (void)lifetime(ValueKind::LifetimeStart, slot, location);
                const LocalBinding temporary{slot, type, std::nullopt, std::nullopt};
                const auto address = slot_address(temporary, location);
                if (vector) {
                    const auto value = lower_expression(*item.expression, type);
                    if (!value) { failed_ = true; continue; }
                    (void)store_slot(temporary, *value, location);
                } else {
                    auto snapshot = item;
                    snapshot.offset = 0;
                    snapshot.alignment = alignment;
                    snapshot.regions = {{0, hir::layout_size(hir_, type, target_).value_or(0),
                                         std::nullopt, 1, 0}};
                    if (!copy_initializer_value(address, false, snapshot)) continue;
                }
                found = aggregates.emplace(item.expression,
                    DesignatorAddress{address, type, alignment}).first;
            }
            (void)copy_initializer_value(base, object_volatile, item, found->second);
            continue;
        }
        if (string_entry(item)) {
            if (!item.replaced) store_string_entry(base, byte, item);
            continue;
        }
        if (item.replaced) {
            // A later entry stores its destination, but the value is still
            // evaluated, in order.
            if (!values.contains(item.expression))
                if (const auto value = entry_value(item, {ValueId{}, entry_type(object_volatile, item)}))
                    values.emplace(item.expression, *value);
            continue;
        }
        // Materialize the destination before evaluating the initializer.
        // A call result can occupy the ABI return register, so creating
        // the address afterward would extend that fixed-register value
        // across address arithmetic and can make both store operands
        // alias in native lowering.
        const auto destination = entry_destination(base, byte, object_volatile, item);
        if (!destination) continue;
        auto found = values.find(item.expression);
        if (found == values.end()) {
            const auto value = entry_value(item, *destination);
            if (!value) continue;
            found = values.emplace(item.expression, *value).first;
        }
        store_entry(item, *destination, found->second);
    }
    return !failed_;
}

// Initializes the object at `base` from entries that may read it: every
// entry's destination and then its value first, in order, and then the
// image and the stores, so that no entry sees a store of the literal.
bool ManagedLowerer::initialize_after_entries(ValueId base, hir::TypeId byte, std::uint64_t size,
                              unsigned alignment, const initializer::Plan& plan,
                              SourceLocation location,
                              std::optional<DesignatorAddress> first_source,
                              bool backwards) {
    std::vector<std::optional<std::pair<EntryDestination, ValueId>>> entries(
        plan.items.size());
    for (std::size_t index = 0; index < plan.items.size(); ++index) {
        const auto& item = plan.items[index];
        if (!item.expression) {
            failed_ = true;
            continue;
        }
        if (item.whole || string_entry(item)) continue;
        if (const auto destination = entry_destination(base, byte, false, item))
            entries[index] = std::pair{*destination, ValueId{}};
    }
    std::unordered_map<const Expr*, ValueId> values;
    for (std::size_t index = 0; index < plan.items.size(); ++index) {
        if (!entries[index]) continue;
        const auto& item = plan.items[index];
        auto found = values.find(item.expression);
        if (found == values.end()) {
            const auto value = entry_value(item, entries[index]->first);
            if (!value) { entries[index].reset(); continue; }
            found = values.emplace(item.expression, *value).first;
        }
        entries[index]->second = found->second;
    }
    if (first_source && !copy_initializer_value(base, false, plan.items.front(), first_source, backwards))
        return false;
    const auto folded = store_initializer_image(base, size, alignment, plan, location,
                                                first_source.has_value());
    for (std::size_t index = 0; index < plan.items.size(); ++index) {
        const auto& item = plan.items[index];
        if (!item.expression || item.replaced || (index < folded.size() && folded[index])) continue;
        if (string_entry(item)) store_string_entry(base, byte, item);
        else if (entries[index]) store_entry(item, entries[index]->first, entries[index]->second);
    }
    return !failed_;
}

bool ManagedLowerer::initialize_dynamic_array(const LocalBinding& binding,
                              const Expr& source, ValueId count) {
    if (!binding.dynamic_address || !binding.dynamic_size) return false;
    const auto& array = hir_.type(binding.type);
    if (array.kind != hir::Type::Kind::Array || !array.element) {
        return false;
    }
    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    const bool object_volatile =
        array.is_volatile || hir_.type(*array.element).is_volatile;
    const auto byte = hir_.add_qualifiers(
        *hir_.builtin(BuiltinType::U8), false, object_volatile);
    const auto base = cast(*binding.dynamic_address,
                           hir_.pointer_to(byte), source.location);

    if (source.kind == Expr::Kind::String &&
        hir_.type(*array.element).kind == hir::Type::Kind::Builtin &&
        hir_.type(*array.element).builtin == BuiltinType::U8) {
        const auto required = source.rare->string_value.size() + 1U;
        if (!require_dynamic_array_extent(count, required,
                                          source.location) ||
            !initialize_empty_dynamic_array(binding, source.location)) {
            return false;
        }
        for (std::size_t index = 0;
             index < source.rare->string_value.size(); ++index) {
            const auto address = indexed_address(
                base, constant(index, uptr, source.location), byte,
                source.location);
            const auto value = constant(
                static_cast<std::uint8_t>(source.rare->string_value[index]),
                byte, source.location);
            if (!store_pointer(address, value, source.location, 1)) {
                return false;
            }
        }
        const auto terminator = indexed_address(
            base, constant(source.rare->string_value.size(), uptr,
                           source.location),
            byte, source.location);
        if (!store_pointer(
                terminator, constant(0, byte, source.location),
                source.location, 1)) {
            return false;
        }
        return true;
    }

    const auto plan = initializer::build_dynamic_array(
        source, binding.type, hir_, target_, diagnostics_);
    if (!plan.valid) {
        failed_ = true;
        return true;
    }
    if (!require_dynamic_array_extent(count, plan.minimum_elements,
                                      source.location) ||
        !initialize_empty_dynamic_array(binding, source.location)) {
        return false;
    }
    return initialize_aggregate_items(base, byte, object_volatile, plan);
}

// The value of a brace list for a vector: the entries in their lanes, in
// the base value or in zeros. Constant lanes come first and form one
// constant.
std::optional<ValueId> ManagedLowerer::vector_of_lanes(hir::TypeId type, const initializer::Plan& plan,
                                       SourceLocation location) {
    const auto vector = hir_.unqualified(type);
    const auto lane = *hir_.type(vector).element;
    const auto lane_size = hir::layout_size(hir_, lane, target_).value_or(1);
    std::optional<ValueId> result, value;
    const Expr* evaluated{};
    std::vector<std::pair<const initializer::Item*, ValueId>> lanes;
    for (const auto& item : plan.items) {
        // The entries of a range share one evaluation.
        if (!item.expression || (item.expression != evaluated &&
            !(value = lower_expression(*item.expression, item.whole ? vector : lane)))) {
            failed_ = true;
            return std::nullopt;
        }
        evaluated = item.expression;
        if (item.whole) result = value;
        else if (!item.replaced) lanes.emplace_back(&item, *value);
    }
    if (!result) result = cast(constant(0, *hir_.builtin(BuiltinType::I32), location), vector, location);
    std::ranges::stable_partition(lanes, [&](const auto& entry) {
        const auto* source = &current_.values[entry.second.value];
        while (source->kind == ValueKind::Cast) source = &current_.values[source->operands.front().value];
        return source->kind == ValueKind::ConstantInteger || source->kind == ValueKind::ConstantFloating;
    });
    for (const auto& [item, entry] : lanes) {
        const auto index = constant(item->offset / lane_size, *hir_.builtin(BuiltinType::Uptr),
                                    item->expression->location);
        const auto inserted = add_value(ValueKind::InsertElement, vector, item->expression->location);
        current_.values[inserted.value].operands = {*result, index, entry};
        result = inserted;
    }
    return result;
}

bool ManagedLowerer::initialize_aggregate(const LocalBinding& binding,
                          const Expr& source) {
    const auto plan = initializer::build(
        source, binding.type, hir_, target_, diagnostics_);
    if (!plan.valid) {
        failed_ = true;
        return true;
    }
    const auto size = hir::layout_size(hir_, binding.type, target_);
    if (!size || *size == 0) {
        diagnostics_.error(source.location,
                           "aggregate initializer has no fixed storage size");
        failed_ = true;
        return true;
    }
    if (hir_.type(binding.type).kind == hir::Type::Kind::Vector) {
        if (const auto value = vector_of_lanes(binding.type, plan, source.location))
            (void)store_slot(binding, *value, source.location);
        return true;
    }
    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    const bool object_volatile =
        hir_.type(binding.type).is_volatile;
    const auto byte = hir_.add_qualifiers(
        *hir_.builtin(BuiltinType::U8), false, object_volatile);
    const auto object_address = slot_address(binding, source.location);
    const auto bytes_type = hir_.pointer_to(byte);
    const auto base = cast(object_address, bytes_type, source.location);
    if (!object_volatile) {
        const auto first = current_.values.size();
        const auto folded = store_initializer_image(
            base, *size, slot_alignment(binding), plan, source.location);
        const bool initialized = initialize_aggregate_items(
            base, byte, object_volatile, plan, folded);
        if (initialized && current_.slots[binding.slot.value].declared) {
            for (auto index = first; index < current_.values.size(); ++index) {
                auto& value = current_.values[index];
                if (value.kind != ValueKind::PointerStore) continue;
                auto address = value.operands.front();
                while (address != base) {
                    const auto& derived = current_.values[address.value];
                    if (derived.kind != ValueKind::Cast &&
                        derived.kind != ValueKind::IndexedAddress) break;
                    address = derived.operands.front();
                }
                value.aggregate_initializer_store = address == base;
            }
        }
        return initialized;
    }
    // A volatile object is zeroed byte by byte.
    const auto store_byte = [&](ValueId index, std::uint8_t value,
                                SourceLocation location) {
        const auto address = indexed_address(base, index, byte, location);
        const auto stored = constant(value, byte, location);
        if (!store_pointer(address, stored, location, 1)) failed_ = true;
    };

    if (*size <= 16) {
        for (std::uint64_t index = 0; index < *size; ++index) {
            store_byte(constant(index, uptr, source.location), 0,
                       source.location);
        }
    } else {
        zero_fill(base, byte, 0, *size, source.location);
    }

    return initialize_aggregate_items(base, byte, object_volatile, plan);
}

} // namespace cross::mir
