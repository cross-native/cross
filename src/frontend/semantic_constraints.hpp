// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "frontend/builtin_registry.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/source_type_query.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross {

inline bool vector_conditional(const TypePtr& selector, const TypePtr& yes, const TypePtr& no) {
    if (!is_vector(selector) || selector->scalable || !is_integer(selector->element)) return false;
    const auto matches = [&](const TypePtr& arm) {
        return is_vector(arm) ? !arm->scalable && arm->lanes == selector->lanes
                              : is_integer(arm) || is_floating(arm);
    };
    return (is_vector(yes) || is_vector(no)) && matches(yes) && matches(no);
}

// Source object designators are independent of whether their effects may be
// evaluated during translation. Keep preflight and execution classification
// consistent, including members/lanes of temporary aggregate values.
template<class TypeOf, class ObjectName>
bool source_object_lvalue(const Expr& node, const TypeOf& type_of, const ObjectName& object_name) {
    if (node.kind == Expr::Kind::Parenthesized && node.left)
        return source_object_lvalue(*node.left, type_of, object_name);
    if (node.kind == Expr::Kind::CompoundLiteral) return true;
    if (node.kind == Expr::Kind::Name) return object_name(node);
    if (node.kind == Expr::Kind::Unary && node.text == "*" && node.left) {
        const auto type = type_of(*node.left);
        return type && type->kind == Type::Kind::Pointer && type->pointee &&
            type->pointee->kind != Type::Kind::Function &&
            !(type->pointee->kind == Type::Kind::Builtin && type->pointee->builtin == BuiltinType::Void);
    }
    if (node.kind != Expr::Kind::Binary || !node.left) return false;
    if (node.text == "member") return source_object_lvalue(*node.left, type_of, object_name);
    const auto base = type_of(*node.left);
    if (!base) return false;
    if (node.text == "pointer_member")
        return base->kind == Type::Kind::Pointer && base->pointee &&
            base->pointee->kind == Type::Kind::Record;
    if (node.text == "index")
        return base->kind == Type::Kind::Pointer ||
            ((base->kind == Type::Kind::Array || base->kind == Type::Kind::Vector) &&
             source_object_lvalue(*node.left, type_of, object_name));
    return false;
}

template<class TypeOf, class ObjectLvalue>
const char* source_address_error(const Expr& node, const Program& program,
                                 const TypeOf& type_of, const ObjectLvalue& object_lvalue) {
    if (node.kind != Expr::Kind::Unary || node.text != "&" || !node.left) return nullptr;
    const auto operand = type_of(*node.left);
    if (!operand || operand->kind == Type::Kind::Generic || is_meta_type(operand)) return nullptr;
    const auto* member = source_record_member(*node.left, program, type_of);
    if (member && member->bit_width) return "cannot take the address of a bit-field";
    // Function designators and literal backing arrays are addressable without
    // being writable objects. This check does not read storage or ask for layout.
    if (operand->kind == Type::Kind::Function) return nullptr;
    const Expr* designator = node.left.get();
    while (designator->kind == Expr::Kind::Parenthesized && designator->left)
        designator = designator->left.get();
    if (designator->kind == Expr::Kind::String) return nullptr;
    if ((operand->kind == Type::Kind::Builtin && operand->builtin == BuiltinType::Void) ||
        !object_lvalue(*node.left))
        return designator->kind == Expr::Kind::Binary && designator->text == "member"
            ? "record value is not an object designator"
            : "address-of requires an object or function lvalue";
    return nullptr;
}

bool is_void_type(const TypePtr& type);

bool incompatible_records(const TypePtr& left, const TypePtr& right);

struct SourceExpressionIssue {
    SourceLocation location;
    std::string message;
};

// One step of a $::offsetof designator over source member shapes. Callers
// resolve layout and index values; `record` retains the member's owner.
struct OffsetofStep {
    const Expr::InitializerDesignator* designator{};
    TypePtr owner;
    std::shared_ptr<const RecordDecl> record;
    const RecordMemberDecl* member{};
};

std::optional<SourceExpressionIssue> source_offsetof_error(const Expr& node, const Program& program,
                                                          std::vector<OffsetofStep>* steps = nullptr);

// A designator need not read its object. In particular, &*p can preserve an
// incomplete record pointer, whereas an ordinary value use must know the
// complete object type. This role is independent of execution/unevaluation.
// `_` as an `out` argument designates nothing and is not visited.
enum class SourceExpressionUse { Value, Designator, Discard };

SourceExpressionUse source_left_use(const Expr& node, SourceExpressionUse inherited);

bool source_scaled_object_type(const TypePtr& object, const Program& program);

// Object/value legality survives unevaluated operands and enclosing scalar
// casts. This only queries source types and bindings; it never reads storage.
template<class TypeOf, class ObjectLvalue>
std::optional<SourceExpressionIssue> source_object_expression_error(const Expr& node,
    const Program& program, const TypeOf& type_of, const ObjectLvalue& object_lvalue,
    SourceExpressionUse use) {
    const auto error = [&](std::string message) -> std::optional<SourceExpressionIssue> {
        return SourceExpressionIssue{node.location, std::move(message)};
    };
    const bool member = node.kind == Expr::Kind::Binary &&
        (node.text == "member" || node.text == "pointer_member");
    if (member && node.left && !is_meta_type(type_of(*node.left, false))) {
        SourceMemberIssue issue{};
        (void)source_record_member(node, program,
            [&](const Expr& operand) { return type_of(operand, false); }, nullptr, &issue);
        switch (issue) {
        case SourceMemberIssue::NotPointer: return error("pointer member access requires a pointer to a record");
        case SourceMemberIssue::NotRecord: return error("member access requires a record object");
        case SourceMemberIssue::IncompleteRecord: return error("member access requires a complete record type");
        case SourceMemberIssue::MissingMember:
            return SourceExpressionIssue{node.right->location,
                "record has no member named '" + node.right->text + "'"};
        case SourceMemberIssue::AmbiguousMember:
            return SourceExpressionIssue{node.right->location, "member '" + node.right->text +
                "' is ambiguous: embedded members at the same depth both have it"};
        default: break;
        }
    } else if (node.kind == Expr::Kind::Binary && node.text == "index" && node.left && node.right) {
        const auto base = type_of(*node.left, true), index = type_of(*node.right, true);
        if (base && !is_meta_type(base) && base->kind != Type::Kind::Pointer &&
            base->kind != Type::Kind::Array && base->kind != Type::Kind::Vector &&
            base->kind != Type::Kind::Generic)
            return error("subscript requires an array, pointer, or vector");
        if (index && !is_meta_type(index) && !is_integer(index))
            return SourceExpressionIssue{node.right->location, "subscript index must have an integer type"};
        const auto element = base && base->kind == Type::Kind::Pointer ? base->pointee
            : base && (base->kind == Type::Kind::Array || base->kind == Type::Kind::Vector) ? base->element
            : TypePtr{};
        if (!source_scaled_object_type(element, program))
            return error("subscript requires a complete object element type");
    } else if (node.kind == Expr::Kind::Unary && node.text == "*" && node.left) {
        const auto operand = type_of(*node.left, true);
        if (operand && !is_meta_type(operand) && operand->kind != Type::Kind::Pointer)
            return error("dereference requires a pointer operand");
        if (operand && operand->kind == Type::Kind::Pointer && operand->pointee &&
            operand->pointee->kind == Type::Kind::Builtin && operand->pointee->builtin == BuiltinType::Void)
            return error("dereference requires a pointer to an object or function type");
    }
    if (const auto* reason = source_address_error(node, program,
            [&](const Expr& operand) { return type_of(operand, false); }, object_lvalue))
        return error(reason);
    const bool modifying = node.kind == Expr::Kind::Assign ||
        (node.kind == Expr::Kind::Unary &&
         (node.text == "++" || node.text == "--" || node.text == "post++" || node.text == "post--"));
    if (modifying && node.left) {
        const auto destination = type_of(*node.left, false);
        if (destination && !is_meta_type(destination)) {
            const auto* designator = node.left.get();
            while (designator->kind == Expr::Kind::Parenthesized && designator->left)
                designator = designator->left.get();
            if (!object_lvalue(*node.left) || destination->kind == Type::Kind::Function ||
                (destination->kind == Type::Kind::Builtin && destination->builtin == BuiltinType::Void))
                return error(designator->kind == Expr::Kind::Binary && designator->text == "member"
                    ? "record value is not an object designator" : "assignment or update requires an object lvalue");
            if (destination->kind == Type::Kind::Array)
                return error("an array cannot be assigned or updated as a whole");
            if (destination->is_const)
                return error(designator->kind == Expr::Kind::Name ? "cannot write a const cell"
                                                                : "cannot write a const subobject");
            if (destination->kind == Type::Kind::Record &&
                (node.kind == Expr::Kind::Unary || node.text != "="))
                return error("record values do not support update or compound assignment");
        }
    }
    const auto record_value = [&](const Expr& expression) {
        const auto type = type_of(expression, true);
        return type && type->kind == Type::Kind::Record;
    };
    if ((node.kind == Expr::Kind::Unary && node.left &&
         (node.text == "+" || node.text == "-" || node.text == "~" || node.text == "!") && record_value(*node.left)) ||
        (node.kind == Expr::Kind::Binary && !member &&
         ((node.left && record_value(*node.left)) || (node.right && record_value(*node.right)))))
        return error("built-in operator '" + node.text + "' cannot consume record values");
    if (node.kind == Expr::Kind::Conditional && node.right && node.third &&
        incompatible_records(type_of(*node.right, true), type_of(*node.third, true)))
        return error("conditional record operands must have the same nominal record type");
    if (node.kind == Expr::Kind::Cast && node.left && !is_void_type(node.type) &&
        incompatible_records(type_of(*node.left, true), node.type))
        return error("a record value requires the same nominal record type in cast");
    if (node.kind == Expr::Kind::Assign && node.text == "=" && node.left && node.right &&
        incompatible_records(type_of(*node.left, false), type_of(*node.right, true)))
        return error("a record value requires the same nominal record type in assignment");
    // Parentheses forward the use role to their child rather than duplicating
    // type lookup. Arrays decay without reading a whole array, and function
    // designators do not read an object representation.
    if (use == SourceExpressionUse::Value && (node.kind == Expr::Kind::Name ||
        (node.kind == Expr::Kind::Unary && node.text == "*") ||
        (node.kind == Expr::Kind::Binary && (member || node.text == "index")))) {
        const auto object = type_of(node, false);
        if (object && object->kind == Type::Kind::Record &&
            !program.record_definition(object->nominal_key()))
            return error("value access requires a complete object type");
    }
    return {};
}

unsigned callable_interface_differences(const TypePtr& source, const TypePtr& destination);

const char* conditional_callable_error(unsigned differences);

// Source operator constraints are independent of execution and target layout.
// Share these between erased-body validation and required/unevaluated trees.
template<class TypeOf, class NullInteger>
const char* source_operator_error(const Expr& node, const Program& program,
                                  const TypeOf& type_of, const NullInteger& null_integer) {
    if (node.kind == Expr::Kind::Cast && node.left && node.type &&
        node.type->kind == Type::Kind::Pointer && is_integer(type_of(*node.left))) {
        // Retain source-constant zero before optional folding and MIR's
        // integer/address width checks. Other explicit integer casts keep
        // their model-aware conversion path; this is not a runtime-zero test.
        (void)null_integer(*node.left);
        return nullptr;
    }
    const auto pending = [](const TypePtr& type) {
        return !type || type->kind == Type::Kind::Generic || is_meta_type(type) || type->kind == Type::Kind::Record;
    };
    const auto numeric = [](const TypePtr& type) { return is_integer(type) || is_floating(type); };
    const auto void_type = [](const TypePtr& type) {
        return type && type->kind == Type::Kind::Builtin && type->builtin == BuiltinType::Void;
    };
    const auto mismatched_vectors = [](const TypePtr& a, const TypePtr& b) {
        return is_vector(a) && is_vector(b) &&
            (a->scalable != b->scalable || (a->lanes && b->lanes && a->lanes != b->lanes));
    };
    // The integer operand of a cast to `void *`, a null pointer constant when
    // it is zero; its proof is requested and retained.
    const auto null_cast = [&](const Expr& operand) -> Expr* {
        auto* value = void_pointer_cast_operand(operand);
        return value && is_integer(type_of(*value)) ? value : nullptr;
    };
    if (node.kind == Expr::Kind::Conditional && node.left && node.right && node.third) {
        const auto selector = type_of(*node.left), yes = type_of(*node.right), no = type_of(*node.third);
        // Opaque and nominal values retain their dedicated compatibility checks.
        if (selector && selector->kind != Type::Kind::Generic && !is_scalar(selector) &&
            !vector_conditional(selector, yes, no))
            return is_meta_type(selector) || is_meta_type(yes) || is_meta_type(no)
                ? "conditional meta selector must be scalar" : "conditional selector must be scalar";
        if (pending(yes) || pending(no)) return nullptr;
        if (is_label_type(yes) || is_label_type(no))
            return is_label_type(yes) && is_label_type(no) ? nullptr
                : "conditional label operands must both have label type and a scalar selector";
        if (void_type(yes) || void_type(no))
            return void_type(yes) && void_type(no) ? nullptr
                : "conditional operands must both be void or both produce values";
        if (mismatched_vectors(yes, no))
            return "conditional vector operands require matching lane counts and scalable shape";
        if (is_vector(yes) || is_vector(no)) {
            const auto a = is_vector(yes) ? yes->element : yes;
            const auto b = is_vector(no) ? no->element : no;
            if (pending(a) || pending(b)) return nullptr;
            return numeric(a) && numeric(b) ? nullptr
                : "conditional vector operands require numeric elements or scalar operands";
        }
        if ((yes->kind == Type::Kind::Pointer && is_floating(no)) ||
            (no->kind == Type::Kind::Pointer && is_floating(yes)))
            return "conditional operands cannot mix pointer and floating types";
        if (yes->kind == Type::Kind::Pointer || no->kind == Type::Kind::Pointer) {
            if (yes->kind == Type::Kind::Pointer && no->kind == Type::Kind::Pointer) {
                auto* yes_zero = null_cast(*node.right);
                auto* no_zero = null_cast(*node.third);
                if (!yes_zero != !no_zero && null_integer(yes_zero ? *yes_zero : *no_zero)) return nullptr;
                if (common_pointer_type(yes, no).type) return nullptr;
                if (yes->pointee && no->pointee && yes->pointee->kind == Type::Kind::Function &&
                    no->pointee->kind == Type::Kind::Function)
                    if (const auto differences = callable_interface_differences(yes->pointee, no->pointee))
                        return conditional_callable_error(differences);
                return "conditional pointer operands have no compatible common type";
            }
            auto& integer = yes->kind == Type::Kind::Pointer ? *node.third : *node.right;
            const auto integer_type = yes->kind == Type::Kind::Pointer ? no : yes;
            return is_integer(integer_type) && null_integer(integer) ? nullptr
                : "conditional pointer/integer operands require an integer constant zero";
        }
        return nullptr;
    }
    const bool unary = node.kind == Expr::Kind::Unary;
    const bool compound = node.kind == Expr::Kind::Assign && node.text != "=";
    if ((!unary && !compound && node.kind != Expr::Kind::Binary) || !node.left) return nullptr;
    std::string_view operation = node.text;
    if (compound) operation.remove_suffix(1);
    const bool update = unary && (operation == "++" || operation == "--" ||
                                  operation == "post++" || operation == "post--");
    const bool integral = operation == "~" || operation == "%" || operation == "&" ||
        operation == "|" || operation == "^" || operation == "<<" || operation == ">>";
    const bool arithmetic = operation == "+" || operation == "-" || operation == "*" || operation == "/";
    const bool comparison = !unary && (operation == "==" || operation == "!=" ||
        operation == "<" || operation == "<=" || operation == ">" || operation == ">=");
    const bool logical = unary ? operation == "!" : operation == "&&" || operation == "||";
    if ((!integral && !arithmetic && !update && !comparison && !logical) ||
        (unary && (operation == "&" || operation == "*"))) return nullptr;
    const auto left = type_of(*node.left);
    const auto right = !unary && node.right ? type_of(*node.right) : TypePtr{};
    if (pending(left) || (!unary && pending(right))) return nullptr;
    if (logical) {
        if (unary && is_vector(left))
            return pending(left->element) || numeric(left->element) ? nullptr
                : "vector logical negation requires numeric elements";
        return is_scalar(left) && (unary || is_scalar(right)) ? nullptr
            : "logical operator requires scalar operands";
    }
    if (comparison && (is_label_type(left) || is_label_type(right)))
        return (operation == "==" || operation == "!=") && is_label_type(left) && is_label_type(right)
            ? nullptr : "label comparisons require == or != between two label operands";
    const auto complete_pointee = [&](const TypePtr& pointer) {
        return source_scaled_object_type(pointer->pointee, program);
    };
    const bool left_pointer = left->kind == Type::Kind::Pointer;
    const bool right_pointer = right && right->kind == Type::Kind::Pointer;
    if (comparison && (left_pointer || right_pointer) && !is_vector(left) && !is_vector(right)) {
        if (is_floating(left) || is_floating(right))
            return "comparison cannot mix pointer and floating types";
        if (left_pointer != right_pointer && is_integer(left_pointer ? right : left)) {
            if (operation != "==" && operation != "!=")
                return "ordered pointer comparison requires two pointer operands";
            if (!null_integer(left_pointer ? *node.right : *node.left))
                return "pointer/integer equality requires an integer constant zero";
            return nullptr;
        }
        if (left_pointer && right_pointer) {
            auto* left_zero = null_cast(*node.left);
            auto* right_zero = null_cast(*node.right);
            if ((operation == "==" || operation == "!=") && !left_zero != !right_zero &&
                null_integer(left_zero ? *left_zero : *right_zero)) return nullptr;
            // Address-space joins and address representation remain model-owned.
            return left->address_space != right->address_space || common_pointer_type(left, right).type
                ? nullptr : "pointer comparison requires compatible pointer types or a null pointer constant";
        }
        return (left_pointer || is_integer(left)) && (right_pointer || is_integer(right))
            ? nullptr : "comparison requires numeric or pointer operands";
    }
    if (update && left_pointer)
        return complete_pointee(left) ? nullptr : "pointer arithmetic requires a complete pointed-to object type";
    if (compound && left_pointer && operation != "+" && operation != "-")
        return "pointer compound assignment requires += or -=";
    if (!unary && (operation == "+" || operation == "-") && (left_pointer || right_pointer)) {
        if (compound && !left_pointer) return "scalar operator requires numeric operands";
        if (left_pointer && right_pointer) {
            if (operation != "-" || compound || left->address_space != right->address_space ||
                (compare_pointee(left->pointee, right->pointee) == PointeeCompatibility::Incompatible &&
                 compare_pointee(right->pointee, left->pointee) == PointeeCompatibility::Incompatible))
                return "pointer subtraction requires matching pointer types";
            return complete_pointee(left) && complete_pointee(right) ? nullptr
                : "pointer subtraction requires a complete pointed-to object type";
        }
        if ((!left_pointer && (operation != "+" || compound)) ||
            !is_integer(left_pointer ? right : left))
            return "pointer arithmetic requires one pointer and one integer operand";
        return complete_pointee(left_pointer ? left : right) ? nullptr
            : "pointer arithmetic requires a complete pointed-to object type";
    }
    const auto a = is_vector(left) ? left->element : left;
    const auto b = is_vector(right) ? right->element : right;
    if (pending(a) || (!unary && pending(b))) return nullptr;
    if (mismatched_vectors(left, right))
        return "vector operator requires matching lane counts and scalable shape";
    if (comparison)
        return numeric(a) && numeric(b) ? nullptr
            : is_vector(left) || is_vector(right) ? "vector comparison requires numeric operands"
                                                 : "comparison requires numeric or pointer operands";
    if (integral)
        return is_integer(a) && (unary || is_integer(b)) ? nullptr
            : is_vector(left) || is_vector(right) ? "vector operator requires integer operands"
                                                 : "operator requires integer operands";
    return numeric(a) && (unary || numeric(b)) ? nullptr
        : is_vector(left) || is_vector(right) ? "vector operator requires numeric operands"
                                             : "scalar operator requires numeric operands";
}

// The pure rule checker requests at most one integer-zero proof. Suspend for
// that proof outside its synchronous type callbacks, then apply the same rule
// with the retained result. Type queries themselves execute no source effects.
template<class TypeOf, class NullInteger>
EvaluationTask<const char*> source_operator_error_async(const Expr& node, const Program& program,
    const TypeOf& type_of, const NullInteger& null_integer) {
    Expr* requested{};
    const auto* reason = source_operator_error(node, program, type_of,
        [&](Expr& operand) { requested = &operand; return false; });
    if (!requested) co_return reason;
    const bool zero = co_await null_integer(*requested);
    co_return source_operator_error(node, program, type_of, [&](Expr&) { return zero; });
}

enum class SourceConversion { Implicit, Explicit };

const char* source_value_error(const TypePtr& type);

std::optional<std::string> implicit_address_conversion_error(const TypePtr& source,
                                                             const TypePtr& destination);

std::optional<std::string> source_conversion_error(const TypePtr& source, const TypePtr& destination,
                                                   SourceConversion conversion = SourceConversion::Implicit,
                                                   bool direct_function = false, const Program* program = nullptr);

template<class TypeOf>
bool source_function_designator(const Expr& source, const TypeOf& type_of) {
    const auto* value = &source;
    while (value->left && (value->kind == Expr::Kind::Parenthesized ||
        (value->kind == Expr::Kind::Unary && value->text == "&"))) value = value->left.get();
    if (value->kind == Expr::Kind::Address && value->rare->evaluated_address)
        return value->rare->evaluated_address->function != nullptr;
    if (value->kind != Expr::Kind::Name) return false;
    const auto type = type_of(*value, false);
    return type && type->kind == Type::Kind::Function;
}

template<class TypeOf>
const char* source_meta_expression_error(const Expr& node, const TypeOf& type_of) {
    if (node.kind == Expr::Kind::Cast && node.left) {
        const auto source = type_of(*node.left, true);
        if (contains_meta_type(node.type) && !is_meta_type(node.type))
            return "opaque meta values cannot appear inside runtime pointer, array, or function types";
        if (!is_void_type(node.type) && (is_meta_type(source) || is_meta_type(node.type))) {
            if (node.left->kind == Expr::Kind::Quote && !is_meta_type(node.type))
                return "quote cannot enter runtime expressions";
            if (!conditional_meta_type(source, node.type)) return "incompatible meta value in cast";
        }
    } else if (node.kind == Expr::Kind::Assign && node.left && node.right) {
        const auto destination = type_of(*node.left, false), source = type_of(*node.right, true);
        if (is_meta_type(source) || is_meta_type(destination)) {
            if (node.right->kind == Expr::Kind::Quote && !is_meta_type(destination))
                return "quote cannot enter runtime expressions";
            if (!conditional_meta_type(source, destination)) return "incompatible meta value in assignment";
            if (node.text != "=") return "opaque meta values do not support compound assignment";
            if (destination->is_const) return "cannot write a const cell";
            const auto* designator = node.left.get();
            while (designator->kind == Expr::Kind::Parenthesized && designator->left)
                designator = designator->left.get();
            if (designator->kind != Expr::Kind::Name) return "meta assignment requires a local cell";
        }
    } else if (node.kind == Expr::Kind::Unary && node.left && is_meta_type(type_of(*node.left, true))) {
        return "opaque meta values do not support unary operators or addresses";
    } else if (node.kind == Expr::Kind::Binary) {
        const bool member = node.text == "member" || node.text == "pointer_member";
        const auto left = node.left ? type_of(*node.left, true) : nullptr;
        const auto right = node.right ? type_of(*node.right, true) : nullptr;
        // Bytes compare by contents with bytes or a string.
        const auto bytes = [](const TypePtr& type) {
            return type && type->kind == Type::Kind::Bytes;
        };
        const auto text = [&](const TypePtr& type) {
            return bytes(type) || (type && type->kind == Type::Kind::Pointer && type->pointee &&
                                   type->pointee->kind == Type::Kind::Builtin &&
                                   type->pointee->builtin == BuiltinType::U8);
        };
        if ((node.text == "==" || node.text == "!=") && (bytes(left) || bytes(right)) &&
            text(left) && text(right))
            return nullptr;
        if ((left && is_meta_type(left)) || (!member && right && is_meta_type(right)))
            return "opaque meta values do not support binary operators";
    } else if (node.kind == Expr::Kind::Conditional && node.left && node.right && node.third) {
        const auto selector = type_of(*node.left, true);
        const auto yes = type_of(*node.right, true), no = type_of(*node.third, true);
        if (is_meta_type(selector) || is_meta_type(yes) || is_meta_type(no)) {
            if (selector && !is_scalar(selector)) return "conditional meta selector must be scalar";
            if ((is_meta_type(yes) || is_meta_type(no)) && !conditional_meta_type(yes, no))
                return "conditional meta operands must have the same type";
        }
    } else if (node.kind == Expr::Kind::Call && node.left && is_meta_type(type_of(*node.left, true))) {
        return "opaque meta values are not callable";
    } else if (node.kind == Expr::Kind::CompoundLiteral && contains_meta_type(node.type)) {
        return "meta values cannot have compound literal storage";
    }
    return nullptr;
}

bool builtin_operation_name(std::string_view name);

std::string builtin_value_error(std::string_view name);

const Expr* uncalled_builtin(const Expr& node, bool callee = false);

struct EvaluationError {
    std::string message;
    std::string_view note;

    EvaluationError(std::string text, std::string_view detail = {})
        : message(std::move(text)), note(detail) {}
    EvaluationError(const char* text) : message(text) {}
};

template<class TypeOf>
std::optional<EvaluationError> source_name_error(const Expr& node, Program& program,
                                            const FunctionDecl* caller, const TypeOf& type_of,
                                            bool direct_callee = false) {
    // Required-call preflight can dispatch before visiting its callee leaf.
    // Keep the same compiler-name diagnostic on that path as in body/layout
    // validation, without changing ordinary callable-signature diagnostics.
    if (node.kind == Expr::Kind::Call && node.left && node.left->kind == Expr::Kind::Name &&
        node.left->text.starts_with("$::"))
        return source_name_error(*node.left, program, caller, type_of, true);
    if (node.kind != Expr::Kind::Name) return {};
    if (discard_expression(node)) return "'_' can only discard the result of an 'out' argument";
    if (node.text.starts_with("$::")) {
        // Instruction names and operand/resource interpretation stay with the
        // target. Compiler-owned names do not bypass source validation merely
        // because an enclosing expression already has a known scalar type.
        if (!find_core_expression_builtin(node.text) && !is_machine_builtin_name(node.text))
            return "unknown compiler builtin '" + node.text + "'";
        if (!direct_callee && builtin_operation_name(node.text))
            return builtin_value_error(node.text);
        return {};
    }
    const auto type = type_of(node);
    // Translation-only functions have no address, even in unselected or
    // unevaluated source. A local pointer with the same spelling is a different
    // entity; query the non-decayed bound type before resolving a function.
    if (type && type->kind == Type::Kind::Function && type->function &&
        !type->function->abi.empty() && program.no_caller_abi && program.no_caller_abi(type->function->abi))
        return "cannot call or take the address of entry function '" + node.text + "'";
    if (direct_callee && (!type || type->kind == Type::Kind::Function))
        if (const auto* function = resolve_function(program, caller, node,
                [](const FunctionDecl& candidate) {
                    return candidate.attribute("interrupt") && !evaluation_only(candidate);
                }))
            return "cannot directly call interrupt function '" + function->name + "'";
    if (!direct_callee && (!type || type->kind == Type::Kind::Function))
        if (const auto* function = resolve_function(program, caller, node,
                [](const FunctionDecl& candidate) { return evaluation_only(candidate); }))
            return "eval-only function '" + function->name + "' has no runtime address";
    if (type) return {};
    // Source declarations name variadic state cells; the selected ABI owns
    // their type/availability validation. Compare binders, never state spellings.
    if (caller)
        for (const auto& attribute : caller->attributes)
            if (attribute.name == "variadic")
                for (const auto& binding : attribute.variadic_bindings)
                    if (name_key(binding) == name_key(node)) return {};
    // A visible generic or otherwise not-yet-prepared function is still a
    // declared name. Its type/instantiation constraints have separate checks.
    if (resolve_function(program, caller, node, [](const FunctionDecl&) { return true; })) return {};
    // A copied label token must retain its source binder even when used after
    // a differently quoted owner. Preserve the dedicated provenance diagnostic.
    if (resolved_label_binding(NameUse(node)).kind == LabelBinding::Kind::Reference)
        return "label address does not name a visible label in its retained source binding";
    std::string_view note;
    if (node.text == "__FILE__") note = "use $::source::file for the current source file";
    if (node.text == "__LINE__") note = "use $::source::line for the current source line";
    return EvaluationError{"unresolved name '" + node.text + "'", note};
}

bool source_instruction_call(const Expr& call);

bool source_argument_names(const Expr& call, const Expr&);

template<class TypeOf>
SourceExpressionUse source_argument_use(const Expr& call, std::size_t index, const TypeOf& type_of) {
    if (atomic_builtin(call) == AtomicBuiltin::IsLockFree) return SourceExpressionUse::Designator;
    if (call.kind != Expr::Kind::Call || !call.left ||
        (call.left->kind == Expr::Kind::Name && call.left->text.starts_with("$::")))
        return SourceExpressionUse::Value;
    auto signature = type_of(*call.left);
    if (signature && signature->kind == Type::Kind::Pointer) signature = signature->pointee;
    if (signature && signature->kind == Type::Kind::Function && signature->function &&
        index < signature->function->parameters.size() &&
        signature->function->parameters[index].mode == ParameterMode::Out)
        return index < call.arguments.size() && discard_expression(*call.arguments[index])
            ? SourceExpressionUse::Discard : SourceExpressionUse::Designator;
    return SourceExpressionUse::Value;
}

const char* result_argument_error(ParameterMode mode);

struct SourceConstantProbe {
    std::optional<Expr::IntegerConstant> value;
    bool needs_invocation_context{};
};

using SourceConstantQuery = std::function<EvaluationTask<SourceConstantProbe>(const Expr&,
    std::span<const std::pair<NameKey, TypePtr>>, const TypePtr&)>;

using SourceReport = std::function<void(SourceLocation, std::string)>;

struct NormalizedInitializer {
    std::unique_ptr<Expr> source;
    std::vector<const Expr*> deferred_indices;
};

struct SourceInitializerProbe {
    bool valid{};
    bool needs_invocation_context{};
    bool symbolic{};
    std::optional<Expr::IntegerConstant> integer;
};

struct SourcePatchOperand {
    const Expr* instruction{};
    std::size_t index{};
    EvaluationInstructionOperand* facts{};
};

enum class SourceObjectStorage { NotObject, Automatic, Static, ThreadLocal };

struct SourceObjectDeclaration {
    SourceObjectStorage storage{SourceObjectStorage::NotObject};
    TypePtr type;
    const Expr* initializer{};
    std::string_view location_name;
};

SourceObjectDeclaration source_object_declaration(const Expr& name, const Program& program,
                                                 const FunctionDecl* caller);

} // namespace cross
