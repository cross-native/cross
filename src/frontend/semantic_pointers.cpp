// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "common/bit_field.hpp"
#include "common/floating_semantics.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/callable_abi.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_lift.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_values.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross {

const FunctionDecl* Evaluator::direct_function(const Expr& expression) {
    const Expr* node = &expression;
    while (node->kind == Expr::Kind::Parenthesized && node->left)
        node = node->left.get();
    if (node->kind == Expr::Kind::Unary && node->text == "&" && node->left) {
        node = node->left.get();
        while (node->kind == Expr::Kind::Parenthesized && node->left)
            node = node->left.get();
    }
    if (node->kind != Expr::Kind::Name || lookup_mutable(*node) ||
        resolve_object(program_, current_function_, *node)) return nullptr;
    return resolve_function(program_, current_function_, *node,
                            [](const FunctionDecl&) { return true; });
}

std::unique_ptr<Expr> Evaluator::value_expression(const EvalValue& value, SourceLocation location) {
    if (value.extra().label_address) return label_constant_expression(value.extra().label_address, location);
    auto result = std::make_unique<Expr>();
    result->location = location;
    result->type = clone_type(value.type);
    if (value.extra().address) {
        result->kind = Expr::Kind::Address;
        result->rare.edit().evaluated_address = value.extra().address;
    } else if (!value.pointer() && (is_integer(value.type) || is_label_type(value.type))) {
        result->kind = Expr::Kind::Integer;
        result->evaluated_integer = {value.integer, value.type->builtin};
        result->text = to_decimal(value.integer);
    } else {
        fail(location, "translation-time object pointer cannot escape into a runtime address");
        return {};
    }
    return result;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::resolve_pointer_async(std::unique_ptr<Expr> source,
                                        const TypePtr& destination) {
    if (!source || !destination || destination->kind != Type::Kind::Pointer ||
        !pointer_resolver_) co_return std::nullopt;
    // The target resolver has its own symbol and layout lookups.
    if (work_) work_->reads.repeatable = false;
    std::vector<NameKey> locals;
    for (auto index = frame_base_; index < scopes_.size(); ++index)
        for (const auto& [name, cell] : scopes_[index]) locals.push_back(name);
    // Outside a function, names resolve in the source unit that spells them.
    FunctionDecl unit;
    unit.source_namespace = current_namespace_;
    if (source->location.file) unit.source_unit = source->location.file->source_unit_at(source->location.line);
    const auto* caller = current_function_ ? current_function_ : &unit;
    const auto resolver = *pointer_resolver_;
    if (!(co_await resolver.async(source, destination, caller, locals))) {
        fail(source->location, "address operation failed during translation-time evaluation");
        co_return std::nullopt;
    }
    EvalValue result{UInt128{}, destination};
    result.edit().address = source->rare->evaluated_address;
    if (result.extra().address && result.extra().address->kind == AddressConstant::Kind::Absolute) {
        auto null = std::make_unique<Expr>();
        null->kind = Expr::Kind::Integer;
        null->location = source->location;
        null->text = "0uptr";
        if (!(co_await resolver.async(null, destination, caller, locals)) ||
            !null->rare->evaluated_address || null->rare->evaluated_address->kind != AddressConstant::Kind::Absolute) {
            fail(source->location, "target null pointer representation is unavailable during translation-time evaluation");
            co_return std::nullopt;
        }
        result.edit().null_address = null->rare->evaluated_address->absolute;
        null_addresses_[destination->address_space] = result.extra().null_address;
    }
    co_return result;
}

// Evaluate only pointer bases and integer indices of an address designator.
// Its designated cell is never read, nor can an automatic cell escape.
EvaluationTask<std::unique_ptr<Expr>> Evaluator::address_designator_async(const Expr& node) {
    if (node.kind == Expr::Kind::Name) {
        if (lookup_mutable(node)) {
            fail(node.location, "translation-time automatic object address cannot escape");
            co_return {};
        }
        co_return clone_expr(node);
    }
    auto result = clone_expr(node);
    if (node.kind == Expr::Kind::Parenthesized && node.left) {
        result->left = (co_await address_designator_async(*node.left));
        co_return result->left ? std::move(result) : nullptr;
    }
    if (node.kind == Expr::Kind::Unary && node.text == "*" && node.left) {
        const auto base = (co_await expression_async(*node.left));
        if (!base) co_return {};
        result->left = value_expression(*base, node.left->location);
        co_return result->left ? std::move(result) : nullptr;
    }
    if (node.kind == Expr::Kind::Binary && node.left && node.right) {
        if (node.text == "member") {
            result->left = (co_await address_designator_async(*node.left));
            co_return result->left ? std::move(result) : nullptr;
        }
        if (node.text == "index" || node.text == "pointer_member") {
            const auto type = expression_type(*node.left, false);
            if (node.text == "index" && type &&
                (type->kind == Type::Kind::Array || type->kind == Type::Kind::Vector)) {
                result->left = (co_await address_designator_async(*node.left));
            } else {
                auto base = (co_await expression_async(*node.left));
                if (!base) co_return {};
                result->left = value_expression(*base, node.left->location);
            }
            if (!result->left) co_return {};
            if (node.text == "index") {
                const auto index = (co_await expression_async(*node.right));
                if (!index) co_return {};
                result->right = value_expression(*index, node.right->location);
                if (!result->right) co_return {};
            }
            co_return result;
        }
    }
    fail(node.location, "unsupported translation-time address designator");
    co_return {};
}

std::optional<Evaluator::AddressPlace> Evaluator::address_place(const EvalValue& value, SourceLocation location) {
    AddressPlace place;
    if (value.extra().meta_pointer && value.extra().meta_pointer->constant_object) {
        place.kind = AddressPlace::Kind::Object;
        place.object = value.extra().meta_pointer->constant_object;
        place.offset = value.extra().meta_pointer->view_offset + value.extra().meta_pointer->position;
    } else if (value.extra().meta_pointer) {
        if (!live_meta_pointer(value, location)) return std::nullopt;
        const auto& pointer = *value.extra().meta_pointer;
        place.kind = AddressPlace::Kind::Storage;
        place.backing = pointer.immutable ? static_cast<const void*>(pointer.immutable.get())
                                          : static_cast<const void*>(pointer.mutable_buffer.get());
        place.offset = pointer.view_offset + pointer.position;
        place.size = pointer.immutable ? pointer.immutable->size() : pointer.mutable_buffer->data.size();
    } else if (value.extra().string) {
        place.object = emitted_string(program_, value.extra().literal.get(), value.extra().literal_scope.get());
        place.kind = place.object ? AddressPlace::Kind::Object : AddressPlace::Kind::String;
        place.backing = value.extra().string.get();
        place.offset = value.extra().offset;
        place.size = value.extra().string->size();
    } else if (value.extra().address && value.extra().address->kind != AddressConstant::Kind::Absolute) {
        if (value.extra().address->addend < 0 ||
            (value.extra().address->kind == AddressConstant::Kind::Function && value.extra().address->addend != 0)) {
            fail(location, "translation-time pointer is outside its object");
            return std::nullopt;
        }
        place.kind = value.extra().address->kind == AddressConstant::Kind::Object
            ? AddressPlace::Kind::Object : AddressPlace::Kind::Function;
        place.object = value.extra().address->object;
        place.function = value.extra().address->function;
        place.entry_interface = value.extra().entry_interface;
        place.offset = static_cast<std::uint64_t>(value.extra().address->addend);
    } else if (value.extra().address) {
        place.absolute = value.extra().address->absolute;
        place.null = value.extra().address->absolute == value.extra().null_address;
    } else {
        // A null pointer constant, or the bits of an unnormalized pointer.
        place.absolute = value.integer;
        place.null = value.integer == (value.pointer() ? value.extra().null_address : UInt128{});
    }
    return place;
}

// The declaration of an object's entity that defines it.
const ObjectDecl& Evaluator::object_definition(const ObjectDecl& object) const {
    if (object.initializer) return object;
    for (const auto* declaration : program_.objects_named(object.name))
        if (declaration->initializer && same_object_entity(*declaration, object)) return *declaration;
    return object;
}

// Whether an entity's address may be null, or another entity's: a weak,
// alias, or fixed-address declaration says so.
bool Evaluator::place_may_be_null(const AddressPlace& place) const {
    const auto weak = [&](std::string_view name) {
        return place.kind == AddressPlace::Kind::Object
            ? object_entity_attribute(program_, *place.object, name)
            : place.kind == AddressPlace::Kind::Function
            ? function_entity_attribute(program_, *place.function, name) : nullptr;
    };
    return weak("weak") || weak("weakref");
}

bool Evaluator::place_may_share(const AddressPlace& place) const {
    if (place_may_be_null(place)) return true;
    if (place.kind == AddressPlace::Kind::Object)
        return interposable(*place.object) ||
            object_entity_attribute(program_, *place.object, "alias") ||
            object_entity_attribute(program_, *place.object, "address");
    return place.kind == AddressPlace::Kind::Function &&
        (interposable(*place.function) || function_entity_attribute(program_, *place.function, "alias"));
}

std::string Evaluator::place_name(const AddressPlace& place) const {
    return place.kind == AddressPlace::Kind::Object ? "'" + place.object->name + "'"
        : place.kind == AddressPlace::Kind::Function ? "'" + place.function->name + "'"
        : std::string("the object");
}

std::string Evaluator::weak_null_error(const AddressPlace& place) const {
    return "whether the address of weak " + place_name(place) +
        " is null depends on linking, not translation-time evaluation";
}

// An adapter's address is the function it adapts at the adapter's
// interface; two adapters are distinct functions.
bool Evaluator::same_function_place(const AddressPlace& left, const AddressPlace& right) const {
    const auto& a = *left.function;
    const auto& b = *right.function;
    if (!same_function_entity(a.adapted_function ? *a.adapted_function : a,
                              b.adapted_function ? *b.adapted_function : b)) return false;
    const auto interface = [&](const AddressPlace& place) {
        auto type = place.entry_interface ? clone_type(place.entry_interface) : source_function_type(*place.function);
        canonicalize_callable_abis(type, program_.canonical_callable_abi);
        return type;
    };
    return compare_source_types(interface(left), interface(right)) != TypeComparison::Different;
}

bool Evaluator::same_place(const AddressPlace& left, const AddressPlace& right) const {
    if (left.kind != right.kind) return false;
    switch (left.kind) {
    case AddressPlace::Kind::Absolute: return true;
    case AddressPlace::Kind::Object: return same_object_entity(*left.object, *right.object);
    case AddressPlace::Kind::Function: return same_function_place(left, right);
    case AddressPlace::Kind::String:
    case AddressPlace::Kind::Storage: return left.backing == right.backing;
    }
    return false;
}

// The number of `element`s from byte `to` to byte `from` of an object of
// `type` when both lie in one array of `element`, the array's one-past
// position included; an object outside an array is an array of one.
EvaluationTask<std::optional<std::int64_t>> Evaluator::array_distance_async(TypePtr type, const TypePtr& element,
                                                                 std::uint64_t from, std::uint64_t to) {
    const auto same_element = [&](const TypePtr& candidate) {
        auto x = clone_type(candidate), y = clone_type(element);
        x->is_const = x->is_volatile = y->is_const = y->is_volatile = false;
        return same_type(x, y);
    };
    while (type) {
        const auto size = co_await meta_object_size_async(type);
        if (!size || *size == 0 || from > *size || to > *size) co_return std::nullopt;
        if (from == to) co_return 0;
        if (same_element(type)) {
            if (from % *size != 0 || to % *size != 0) co_return std::nullopt;
            co_return (static_cast<std::int64_t>(from) - static_cast<std::int64_t>(to)) /
                static_cast<std::int64_t>(*size);
        }
        const auto low = std::min(from, to), high = std::max(from, to);
        if (type->kind == Type::Kind::Array) {
            const auto stride = *size / type->lanes;
            if (same_element(type->element)) {
                if (from % stride != 0 || to % stride != 0) co_return std::nullopt;
                co_return (static_cast<std::int64_t>(from) - static_cast<std::int64_t>(to)) /
                    static_cast<std::int64_t>(stride);
            }
            // Both in one element; a boundary is also the end of the element before it.
            const auto start = low / stride * stride;
            if (high > start + stride) co_return std::nullopt;
            from -= start;
            to -= start;
            type = type->element;
            continue;
        }
        if (type->kind != Type::Kind::Record) co_return std::nullopt;
        const auto record = program_.record_definition(type->nominal_key());
        if (!record || !program_.evaluation_member_layout) co_return std::nullopt;
        TypePtr inner;
        for (const auto& member : record->members) {
            if (!member.initialized()) continue;
            const auto layout = co_await program_.evaluation_member_layout.async(type, member.member_name());
            const auto extent = co_await meta_object_size_async(member.type);
            if (!layout || layout->bit_width || !extent) continue;
            if (layout->offset <= low && high <= layout->offset + *extent) {
                from -= layout->offset;
                to -= layout->offset;
                inner = member.type;
                break;
            }
        }
        type = inner;
    }
    co_return std::nullopt;
}

// Compares two addresses, or subtracts them, by the rules of the
// translation-time sandbox, never by emitted addresses.
EvaluationTask<std::optional<EvalValue>> Evaluator::compare_addresses_async(const EvalValue& left, const EvalValue& right,
    std::string_view operation, SourceLocation location) {
    if (left.type && right.type && left.type->kind == Type::Kind::Pointer &&
        right.type->kind == Type::Kind::Pointer && left.type->address_space != right.type->address_space &&
        (model_address_space(left.type->address_space) || model_address_space(right.type->address_space))) {
        const auto common = common_pointer_type(left.type, right.type);
        if (!common.type) co_return std::nullopt;
        auto a = co_await convert_async(left, *common.type, location);
        auto b = co_await convert_async(right, *common.type, location);
        if (!a || !b) co_return std::nullopt;
        co_return co_await compare_addresses_async(*a, *b, operation, location);
    }
    const auto storage = [](const EvalValue& value) {
        return value.extra().meta_pointer && !value.extra().meta_pointer->constant_object;
    };
    if (storage(left) && storage(right))
        co_return co_await compare_meta_pointers_async(left, right, operation, location);
    auto a = address_place(left, location);
    if (!a) co_return std::nullopt;
    auto b = address_place(right, location);
    if (!b) co_return std::nullopt;
    // A null pointer constant converts to the other operand's null.
    if (!left.pointer() && a->null) a->absolute = right.extra().null_address;
    if (!right.pointer() && b->null) b->absolute = left.extra().null_address;
    using Kind = AddressPlace::Kind;
    if (a->kind == Kind::Function && b->kind == Kind::Function) {
        // Comparison gives a named function the other operand's interface.
        const auto contextualize = [&](AddressPlace& place, const EvalValue& designator, const TypePtr& other) {
            if (designator.extra().function_designator && other->pointee && other->pointee->function &&
                !place.function->variadic && matches_adapter_signature(*place.function, *other->pointee->function))
                place.entry_interface = other->pointee;
        };
        contextualize(*a, left, right.type);
        contextualize(*b, right, left.type);
    }
    if (same_place(*a, *b)) {
        auto from = a->kind == Kind::Absolute ? mask_to(a->absolute, program_.address_bits) : UInt128{a->offset};
        auto to = b->kind == Kind::Absolute ? mask_to(b->absolute, program_.address_bits) : UInt128{b->offset};
        if (operation == "-") {
            const auto element = left.type && left.type->pointee ? left.type->pointee : nullptr;
            const auto stride = element ? co_await meta_object_size_async(element) : std::nullopt;
            std::optional<std::int64_t> distance;
            if (stride && *stride != 0 && a->kind == Kind::Object) {
                const auto& definition = object_definition(*a->object);
                auto type = definition.type;
                if (type && type->kind == Type::Kind::Array && !type->lanes && type->element &&
                    !constant_object_error(program_, definition))
                    if (const auto* value = co_await constant_value_async(definition, location)) {
                        const auto element_size = co_await meta_object_size_async(type->element);
                        if (element_size && *element_size != 0) {
                            type = clone_type(type);
                            type->lanes = static_cast<std::uint32_t>(value->extra().object->data.size() / *element_size);
                        }
                    }
                distance = co_await array_distance_async(type, element, a->offset, b->offset);
            } else if (stride && *stride != 0 && a->kind != Kind::Function) {
                const bool negative = from < to;
                const auto magnitude = negative ? subtract(to, from) : subtract(from, to);
                const bool inside = a->kind == Kind::Absolute || (a->offset <= a->size && b->offset <= b->size);
                if (inside && magnitude.high == 0 && magnitude.low % *stride == 0)
                    distance = static_cast<std::int64_t>(magnitude.low / *stride) * (negative ? -1 : 1);
            }
            if (!distance) {
                fail(location, "translation-time pointer subtraction requires positions in one array");
                co_return std::nullopt;
            }
            const auto magnitude = UInt128{static_cast<std::uint64_t>(*distance < 0 ? -*distance : *distance)};
            co_return EvalValue{*distance < 0 ? mask_to(negate(magnitude), program_.address_bits) : magnitude,
                                builtin_type(BuiltinType::Iptr)};
        }
        if (a->kind == Kind::Function && operation != "==" && operation != "!=") {
            fail(location, "function addresses have no translation-time order");
            co_return std::nullopt;
        }
        const bool result = operation == "==" ? from == to : operation == "!=" ? from != to
            : operation == "<" ? from < to : operation == "<=" ? !(to < from)
            : operation == ">" ? to < from : !(from < to);
        co_return EvalValue{UInt128{result}, builtin_type(BuiltinType::Bool)};
    }
    if (operation != "==" && operation != "!=") {
        fail(location, std::string(operation == "-" ? "the difference" : "the order") +
            " of addresses of distinct objects depends on their emitted layout");
        co_return std::nullopt;
    }
    const auto unequal = EvalValue{UInt128{operation == "!="}, builtin_type(BuiltinType::Bool)};
    if (a->null || b->null) {
        const auto& entity = a->null ? *b : *a;
        if (place_may_be_null(entity)) {
            fail(location, weak_null_error(entity));
            co_return std::nullopt;
        }
        co_return unequal;
    }
    if (a->kind == Kind::Absolute || b->kind == Kind::Absolute) {
        fail(location, "emitted object addresses cannot be inspected during translation-time evaluation");
        co_return std::nullopt;
    }
    for (const auto* place : {&*a, &*b})
        if (place_may_share(*place)) {
            fail(location, "the address of " + place_name(*place) + " may be another entity's, which "
                "translation-time evaluation cannot tell");
            co_return std::nullopt;
        }
    if (a->kind == Kind::Function || b->kind == Kind::Function) co_return unequal;
    const auto literal = [&](const AddressPlace& place) {
        return place.kind == Kind::String ||
            (place.kind == Kind::Object && object_definition(*place.object).literal);
    };
    if (literal(*a) && literal(*b)) {
        fail(location, "string literals may share storage, so translation-time evaluation does not "
            "compare the addresses of two of them");
        co_return std::nullopt;
    }
    for (auto* place : {&*a, &*b}) {
        if (place->kind == Kind::Object) {
            const auto& definition = object_definition(*place->object);
            auto size = co_await meta_object_size_async(definition.type);
            if (!size && !constant_object_error(program_, definition))
                if (const auto* value = co_await constant_value_async(definition, location))
                    size = value->extra().object->data.size();
            if (!size) {
                fail(location, "the extent of " + place_name(*place) + " is unknown in the compilation group, so "
                    "its address does not compare with another object's");
                co_return std::nullopt;
            }
            place->size = *size;
        }
        if (place->offset > place->size) {
            fail(location, "translation-time pointer is outside its object");
            co_return std::nullopt;
        }
        if (place->offset == place->size) {
            fail(location, "the one-past pointer of an object and the address of another object compare "
                "by their emitted layout, which translation-time evaluation cannot inspect");
            co_return std::nullopt;
        }
    }
    co_return unequal;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::compare_meta_pointers_async(const EvalValue& left,
                                               const EvalValue& right,
                                               std::string_view operation,
                                               SourceLocation location) {
    if (!live_meta_pointer(left, location) ||
        !live_meta_pointer(right, location)) co_return std::nullopt;
    const auto& a = *left.extra().meta_pointer;
    const auto& b = *right.extra().meta_pointer;
    const bool same_backing = a.immutable
        ? a.immutable == b.immutable
        : a.mutable_buffer && a.mutable_buffer == b.mutable_buffer;
    const auto a_position = a.view_offset + a.position;
    const auto b_position = b.view_offset + b.position;
    if (operation == "==" || operation == "!=") {
        const bool equal = same_backing && a_position == b_position;
        co_return EvalValue{UInt128{operation == "==" ? equal : !equal},
                         builtin_type(BuiltinType::Bool)};
    }
    if (!(co_await sized_meta_pointer_async(left, location)) ||
        !(co_await sized_meta_pointer_async(right, location))) co_return std::nullopt;
    bool one_view = same_backing && a.view_offset == b.view_offset &&
        a.view_length == b.view_length;
    if (one_view)
        one_view = (co_await meta_object_size_async(left.type->pointee)) ==
            (co_await meta_object_size_async(right.type->pointee));
    if (!one_view ||
        (!compatible_pointee(left.type->pointee, right.type->pointee) &&
         !compatible_pointee(right.type->pointee, left.type->pointee)) ||
        left.type->address_space != right.type->address_space) {
        fail(location, "meta pointer ordering or subtraction requires one compatible view");
        co_return std::nullopt;
    }
    if (operation == "-") {
        const auto stride = *(co_await meta_object_size_async(left.type->pointee));
        const auto distance = a_position > b_position
            ? a_position - b_position : b_position - a_position;
        if (distance % stride != 0) {
            fail(location, "meta pointer difference is not a whole target element");
            co_return std::nullopt;
        }
        const auto magnitude = UInt128{distance / stride};
        const auto result = a_position < b_position
            ? mask_to(negate(magnitude), program_.address_bits) : magnitude;
        co_return EvalValue{result, builtin_type(BuiltinType::Iptr)};
    }
    const bool result = operation == "<" ? a_position < b_position
        : operation == "<=" ? a_position <= b_position
        : operation == ">" ? a_position > b_position
        : a_position >= b_position;
    co_return EvalValue{UInt128{result}, builtin_type(BuiltinType::Bool)};
}

// Only inspect leaves whose evaluation cannot run any other code.
// The caller charges both operands on success, or lets binary_async
// evaluate them in order (including diagnostics) on a miss.
std::optional<std::size_t> Evaluator::local_index(const Expr& index) {
    if (index.runtime_staged) return {};
    std::optional<EvalValue> literal;
    const EvalValue* value{};
    if (index.kind == Expr::Kind::Integer) {
        literal = integer_literal(index);
        if (literal) value = &*literal;
    } else if (index.kind == Expr::Kind::Name) {
        const auto* local = lookup_mutable(index);
        if (local && !local->type_only && !local->storage && local->initialized &&
            !meta_volatile_or_atomic(local->value.type)) value = &local->value;
    }
    if (!value || !value->integer_scalar() || value->integer.high ||
        value->integer.low > std::numeric_limits<std::size_t>::max() ||
        integer_negative(value->integer, integer_type(value->type))) return {};
    return static_cast<std::size_t>(value->integer.low);
}

// Read fully initialized, directly typed integer storage. The caller
// proves the subobject relationship; byte tags, lifetime and bounds
// are properties of this particular access, never of the syntax node.
bool Evaluator::read_integer(const EvalBuffer& storage, std::size_t offset, const TypePtr& type,
                  std::size_t size, std::optional<EvalValue>& result) const {
    if (!storage.alive || storage.frozen || !storage.pointers.empty() ||
        offset > storage.data.size() || size > storage.data.size() - offset) return false;
    const auto order = type->byte_order.value_or(program_.evaluation_layout.byte_order);
    UInt128 bits;
    for (std::size_t byte = 0; byte < size; ++byte) {
        const auto tag = storage.effective_type[offset + byte];
        if (storage.assigned[offset + byte] != 0xff ||
            (tag && !compatible_meta_type(static_cast<BuiltinType>(tag - 1), type->builtin))) return false;
        const auto lane = order == EvaluationByteOrder::Little ? byte : size - 1 - byte;
        const auto raw = static_cast<unsigned char>(storage.data[offset + byte]);
        bits = bit_or(bits, shift_left(UInt128{raw}, static_cast<unsigned>(lane * 8)));
    }
    if (type->builtin == BuiltinType::Bool && bits != UInt128{} && bits != UInt128{1}) return false;
    result.emplace(bits, type);
    return true;
}

bool Evaluator::read_local_projection(const Expr& expression, std::optional<EvalValue>& result) {
    const auto& base = *expression.left;
    if (base.kind != Expr::Kind::Name || base.runtime_staged || work_ || program_.expansion_constant_reads)
        return false;
    const auto* cell = lookup_mutable(base);
    if (!cell || cell->type_only || cell->storage) return false;
    const auto& owner = cell->value.type;
    const auto& object = cell->value.extra().object;
    const auto found = projections_.find(&expression);
    if (found == projections_.end() || meta_volatile_or_atomic(owner)) return false;
    auto& site = found->second;
    if (expression.text == "member") {
        const auto& member = site.member;
        if (!object || !member.owner || member.layout.bit_width || !is_integer(member.pointer->pointee) ||
            member.pointer->pointee->alignment || object->data.size() != member.record_size ||
            object->typed_objects.size() != 1) return false;
        const auto& declared = object->typed_objects.front();
        if (declared.offset || declared.length != member.record_size) return false;
        if (site.local != owner || site.declared != declared.type) {
            if (!same_type(owner, member.owner) || owner->may_alias != member.owner->may_alias ||
                !same_type(owner, declared.type) ||
                member.layout.offset % std::min(member.record_alignment, member.alignment)) return false;
            site.local = owner;
            site.declared = declared.type;
        }
        return read_integer(*object, member.layout.offset, member.pointer->pointee, member.size, result);
    }
    if (!cell->initialized) return false;
    const auto index = local_index(*expression.right);
    if (!index) return false;
    if (object && owner->kind == Type::Kind::Array) {
        if (*index >= owner->lanes || !is_integer(owner->element) ||
            owner->element->alignment || !object->typed_objects.empty()) return false;
        auto& types = site.types;
        if (types.owner != owner) types = {owner, {}};
        if (!types.result[true]) types.result[true] = qualified_element_type(owner);
        const auto& type = types.result[true];
        const auto stride = *builtin_storage_size(type->builtin, program_.address_bits,
                                                  program_.evaluation_layout.f80_storage_bytes);
        if (!read_integer(*object, *index * stride, type, stride, result)) return false;
    } else if (cell->value.extra().meta_pointer && owner->kind == Type::Kind::Pointer) {
        const auto& view = *cell->value.extra().meta_pointer;
        const auto& type = owner->pointee;
        if (!view.mutable_buffer || view.bit_field || view.union_member_view || view.indirect_unions ||
            !is_integer(type) || type->alignment || meta_volatile_or_atomic(type) ||
            !view.mutable_buffer->typed_objects.empty() || view.position > view.view_length) return false;
        const auto stride = meta_scalar_size(cell->value);
        if (*index >= (view.view_length - view.position) / stride) return false;
        const auto offset = view.view_offset + view.position + *index * stride;
        const auto alignment = view.access_alignment.value_or(natural_storage_alignment(stride, false,
            program_.evaluation_layout.natural_alignment_limit, program_.evaluation_layout.f80_alignment));
        if (offset % alignment || !read_integer(*view.mutable_buffer, offset, type, stride, result)) return false;
    } else if (cell->value.extra().string) {
        if (!step(base.location) || !step(expression.right->location)) return true;
        result = read_string_byte(cell->value, UInt128{*index}, expression.location);
        return true;
    } else return false;
    if (!step(base.location) || !step(expression.right->location)) result.reset();
    return true;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::read_meta_pointer_async(const EvalValue& base,
    SourceLocation location, MetaObjectAccess access) {
    if (base.extra().meta_pointer && base.extra().meta_pointer->indirect_unions &&
        !(co_await check_union_read_async(base, location))) co_return std::nullopt;
    if (base.type && base.type->pointee &&
        (base.type->pointee->kind == Type::Kind::Pointer || is_label_type(base.type->pointee))) {
        const auto index = (co_await meta_access_index_async(base, location));
        if (!index || (access == MetaObjectAccess::CheckAggregate &&
            !(co_await meta_record_effective_access_async(base, location)))) co_return std::nullopt;
        const auto size = *(co_await meta_object_size_async(base.type->pointee));
        const auto& pointer = *base.extra().meta_pointer;
        const auto* space = model_address_space(base.type->pointee->address_space);
        const auto order = space && space->byte_order ? *space->byte_order : program_.evaluation_layout.byte_order;
        UInt128 bits;
        for (std::size_t byte = 0; byte < size; ++byte) {
            if (pointer.mutable_buffer) {
                if (pointer.mutable_buffer->assigned[*index + byte] != 0xffU) {
                    fail(location, "read of unassigned buffer byte");
                    co_return std::nullopt;
                }
                const auto tag = pointer.mutable_buffer->effective_type[*index + byte];
                if (!pointer.union_member_view && !may_alias(base.type->pointee) &&
                    tag != 0 && tag != 0xffU) {
                    fail(location, "meta pointer read violates effective type");
                    co_return std::nullopt;
                }
            }
            const auto raw = pointer.mutable_buffer ? pointer.mutable_buffer->data[*index + byte]
                                                    : (*pointer.immutable)[*index + byte];
            const auto lane = order == EvaluationByteOrder::Little ? byte : size - 1 - byte;
            bits = bit_or(bits, shift_left(UInt128{static_cast<unsigned char>(raw)},
                                          static_cast<unsigned>(lane * 8)));
        }
        if (pointer.mutable_buffer) {
            for (const auto& slot : pointer.mutable_buffer->pointers) {
                if (*index >= slot.offset + slot.length || slot.offset >= *index + size) continue;
                if (*index != slot.offset || size != slot.length) {
                    fail(location, "meta pointer read overlaps an opaque pointer representation");
                    co_return std::nullopt;
                }
                auto value = *slot.value;
                if (slot.has_backing) {
                    value.edit().meta_pointer->mutable_buffer = slot.backing.lock();
                    if (!value.extra().meta_pointer->mutable_buffer) {
                        fail(location, "translation-time pointer refers to an object outside its lifetime");
                        co_return std::nullopt;
                    }
                }
                // The value of a const lvalue is unqualified.
                auto type = clone_type(base.type->pointee);
                type->is_const = false;
                co_return (co_await convert_async(value, type, location, pointer.union_member_view));
            }
        }
        if (is_label_type(base.type->pointee)) {
            if (!flat_code_addresses(location)) co_return std::nullopt;
            co_return EvalValue{mask_to(bits, program_.address_bits), clone_type(base.type->pointee)};
        }
        EvalValue value{UInt128{}, clone_type(base.type->pointee)};
        value.edit().address = AddressConstant{AddressConstant::Kind::Absolute, bits};
        if (pointer_resolver_)
            co_return co_await resolve_pointer_async(value_expression(value, location), value.type);
        co_return value;
    }
    if (base.type && base.type->kind == Type::Kind::Pointer &&
        base.type->pointee &&
        base.type->pointee->kind == Type::Kind::Array)
        co_return (co_await decay_meta_array_async(base, location));
    if (base.type && base.type->kind == Type::Kind::Pointer &&
        base.type->pointee &&
        (base.type->pointee->kind == Type::Kind::Vector ||
         base.type->pointee->kind == Type::Kind::Record)) {
        const auto index = (co_await meta_access_index_async(base, location));
        if (!index) co_return std::nullopt;
        if (!(co_await validate_meta_object_value_async(base, location))) co_return std::nullopt;
        const auto size = *(co_await meta_object_size_async(base.type->pointee));
        const auto& pointer = *base.extra().meta_pointer;
        if (size > std::numeric_limits<std::size_t>::max() / 3 ||
            !charge_meta_bytes(size * 3, location)) co_return std::nullopt;
        if (base.type->pointee->kind == Type::Kind::Record)
            record_read_ = RecordRead{pointer.mutable_buffer
                ? static_cast<const void*>(pointer.mutable_buffer.get())
                : static_cast<const void*>(pointer.immutable.get()), *index, size};
        EvalValue value{UInt128{}, clone_type(base.type->pointee)};
        value.edit().object = std::make_shared<EvalBuffer>();
        value.extra().object->data = pointer.mutable_buffer
            ? pointer.mutable_buffer->data.substr(*index, size)
            : pointer.immutable->substr(*index, size);
        if (pointer.mutable_buffer) {
            if (!copy_union_members(*value.extra().object, 0, *pointer.mutable_buffer, *index, size,
                                    location, pointer.union_path))
                co_return std::nullopt;
            value.extra().object->assigned.assign(
                pointer.mutable_buffer->assigned.begin() +
                    static_cast<std::ptrdiff_t>(*index),
                pointer.mutable_buffer->assigned.begin() +
                    static_cast<std::ptrdiff_t>(*index + size));
            value.extra().object->effective_type.assign(
                pointer.mutable_buffer->effective_type.begin() +
                    static_cast<std::ptrdiff_t>(*index),
                pointer.mutable_buffer->effective_type.begin() +
                    static_cast<std::ptrdiff_t>(*index + size));
            for (const auto& slot : pointer.mutable_buffer->pointers) {
                if (slot.offset < *index || slot.offset - *index >= size) continue;
                if (slot.length > size - (slot.offset - *index)) {
                    fail(location, "aggregate value overlaps an opaque pointer representation");
                    co_return std::nullopt;
                }
                if (!charge_meta_bytes(64 + type_name(slot.value->type).size(), location)) co_return std::nullopt;
                auto copy = slot;
                copy.offset -= *index;
                value.extra().object->pointers.push_back(std::move(copy));
            }
        } else {
            value.extra().object->assigned.assign(size, 0xffU);
            value.extra().object->effective_type.assign(size, 0);
        }
        const auto* tags = pointer.mutable_buffer ? pointer.mutable_buffer->effective_type.data() + *index : nullptr;
        if (!(co_await stamp_meta_object_types_async(*value.extra().object, value.type, 0, location, false, tags)))
            co_return std::nullopt;
        if (!(co_await register_meta_record_async(*value.extra().object, 0, value.type, location)))
            co_return std::nullopt;
        co_return value;
    }
    if (!scalar_meta_pointer(base, location)) co_return std::nullopt;
    const auto index = (co_await meta_access_index_async(base, location));
    if (!index) co_return std::nullopt;
    const auto& pointer = *base.extra().meta_pointer;
    const auto size = meta_scalar_size(base);
    const auto access_type = base.type->pointee->builtin;
    if (pointer.mutable_buffer) {
        for (const auto& slot : pointer.mutable_buffer->pointers) {
            if (*index < slot.offset + slot.length && slot.offset < *index + size) {
                fail(location, slot.value->extra().label_address
                    ? "opaque code label representation cannot be inspected as bytes or scalars"
                    : "opaque translation-time pointer representation cannot be inspected as bytes or scalars");
                co_return std::nullopt;
            }
        }
    }
    if (access == MetaObjectAccess::CheckAggregate &&
        !byte_meta_type(access_type) && !pointer.bit_field &&
        !(co_await meta_record_effective_access_async(base, location))) co_return std::nullopt;
    UInt128 result;
    const auto order = base.type->pointee->byte_order.value_or(program_.evaluation_layout.byte_order);
    const auto payload = access_type == BuiltinType::F80 && base.type->pointee->byte_order
        ? 10U : size;
    if (pointer.mutable_buffer) {
        for (std::size_t offset = 0; offset < size; ++offset) {
            const bool f80_padding = access_type == BuiltinType::F80 &&
                (base.type->pointee->byte_order ? offset >= payload :
                 order == EvaluationByteOrder::Little ? offset >= size - 10 : offset < size - 10);
            const auto lane = order == EvaluationByteOrder::Little || offset >= payload ? offset : payload - 1 - offset;
            const auto required = pointer.bit_field
                ? field_byte(*pointer.bit_field, lane).mask
                : static_cast<std::uint8_t>(0xffU);
            if (!f80_padding &&
                (pointer.mutable_buffer->assigned[*index + offset] & required) !=
                    required) {
                fail(location, pointer.bit_field
                    ? "read of unassigned buffer bit"
                    : "read of unassigned buffer byte");
                co_return std::nullopt;
            }
            const auto tag = pointer.mutable_buffer->effective_type[*index + offset];
            bool typed = required != 0 && !pointer.union_member_view &&
                !may_alias(base.type->pointee);
            if (typed && pointer.bit_field) typed = !(co_await meta_bit_field_record_view_async(pointer));
            if (typed && !byte_meta_type(access_type) && tag != 0 &&
                !compatible_meta_type(static_cast<BuiltinType>(tag - 1),
                                      access_type)) {
                fail(location, "meta pointer read violates effective type");
                co_return std::nullopt;
            }
        }
    }
    for (std::size_t offset = 0; offset < payload; ++offset) {
        const auto raw = pointer.mutable_buffer
            ? pointer.mutable_buffer->data[*index + offset]
            : (*pointer.immutable)[*index + offset];
        const auto lane = order == EvaluationByteOrder::Little ? offset : payload - 1 - offset;
        const auto byte = static_cast<std::uint8_t>(raw);
        const auto bits = pointer.bit_field ? field_byte(*pointer.bit_field, lane).extract(byte)
            : shift_left(UInt128{byte}, static_cast<unsigned>(lane * 8));
        result = bit_or(result, bits);
    }
    if (pointer.bit_field)
        result = convert_meta_bit_field(result, base);
    if (access_type == BuiltinType::Bool && result != UInt128{} &&
        result != UInt128{1}) {
        fail(location, "invalid bool representation in meta storage");
        co_return std::nullopt;
    }
    if (access_type == BuiltinType::F80) {
        result = mask_to(result, 80);
        const auto exponent = (result.high >> 0) & 0x7fffU;
        if (bit(result, 63) != (exponent != 0)) {
            fail(location, "invalid f80 representation in meta storage");
            co_return std::nullopt;
        }
    }
    if (is_floating(base.type->pointee))
        co_return EvalValue{floating::Value{
            result,
            floating_format(access_type, program_.address_bits)},
            builtin_type(access_type)};
    co_return EvalValue{result, clone_type(base.type->pointee)};
}

std::optional<EvalValue> Evaluator::read_string_byte(const EvalValue& pointer, UInt128 index,
                                         SourceLocation location) {
    const auto pointee = pointer.type && pointer.type->kind == Type::Kind::Pointer
        ? pointer.type->pointee : TypePtr{};
    if (!pointer.extra().string || !pointee) return std::nullopt;
    if (pointee->is_volatile || pointee->is_atomic) {
        fail(location, "volatile or atomic access is not permitted during translation-time evaluation");
        return std::nullopt;
    }
    // A literal is declared byte storage, not untyped allocated backing.
    // A wider pointer cast must not silently turn its first byte into the
    // claimed wider value. Signed/unsigned byte views preserve their type.
    if (pointee->kind != Type::Kind::Builtin || !byte_meta_type(pointee->builtin)) {
        fail(location, "typed access is incompatible with translation-time string byte backing");
        return std::nullopt;
    }
    if (pointer.extra().offset >= pointer.extra().string->size() || index.high ||
        index.low >= pointer.extra().string->size() - pointer.extra().offset) {
        fail(location, "translation-time pointer index is out of bounds");
        return std::nullopt;
    }
    const auto offset = pointer.extra().offset + static_cast<std::size_t>(index.low);
    return EvalValue{UInt128{static_cast<unsigned char>((*pointer.extra().string)[offset])},
                     builtin_type(pointee->builtin)};
}

} // namespace cross
