// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_literals.hpp"
#include "common/floating_semantics.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_build.hpp"
#include "middle/mir_types.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace cross::mir {

namespace {

std::optional<ParsedFloating> parse_floating(std::string text,
                                             unsigned address_bits) {
    BuiltinType type = BuiltinType::F64;
    if (text.ends_with("f32")) {
        type = BuiltinType::F32;
        text.resize(text.size() - 3);
    } else if (text.ends_with("f64")) {
        text.resize(text.size() - 3);
    } else if (text.ends_with("fptr")) {
        type = BuiltinType::Fptr;
        text.resize(text.size() - 4);
    } else if (text.ends_with("f80")) {
        type = BuiltinType::F80;
        text.resize(text.size() - 3);
    } else if (text.ends_with("f128")) {
        type = BuiltinType::F128;
        text.resize(text.size() - 4);
    }
    const auto format = type == BuiltinType::F32 ||
        (type == BuiltinType::Fptr && address_bits <= 32)
        ? floating::Format::Binary32
        : type == BuiltinType::F80 ? floating::Format::Extended80
        : type == BuiltinType::F128 ? floating::Format::Binary128
                                    : floating::Format::Binary64;
    const auto parsed = floating::parse(std::move(text), format);
    return parsed ? std::optional<ParsedFloating>{
                        ParsedFloating{parsed->bits.low, parsed->bits.high, type}}
                  : std::nullopt;
}

} // namespace

std::optional<ParsedFloating> parse_floating(const Expr& expression,
                                             unsigned address_bits) {
    if (expression.rare->evaluated_floating) {
        const auto& value = *expression.rare->evaluated_floating;
        return ParsedFloating{value.bits.low, value.bits.high, value.type};
    }
    return parse_floating(expression.text, address_bits);
}

unsigned builtin_bits(BuiltinType type, unsigned address_bits) {
    switch (type) {
    case BuiltinType::Bool: case BuiltinType::I8: case BuiltinType::U8: return 8;
    case BuiltinType::I16: case BuiltinType::U16: return 16;
    case BuiltinType::I32: case BuiltinType::U32:
    case BuiltinType::F32: return 32;
    case BuiltinType::I64: case BuiltinType::U64:
    case BuiltinType::F64: return 64;
    case BuiltinType::Iptr: case BuiltinType::Uptr:
    case BuiltinType::Fptr: return address_bits;
    case BuiltinType::F80: return 80;
    case BuiltinType::I128: case BuiltinType::U128: return 128;
    case BuiltinType::F128: return 128;
    default: return 0;
    }
}

bool builtin_signed(BuiltinType type) {
    return type == BuiltinType::I8 || type == BuiltinType::I16 ||
           type == BuiltinType::I32 || type == BuiltinType::I64 ||
           type == BuiltinType::I128 || type == BuiltinType::Iptr;
}

namespace {

std::optional<ParsedInteger> parse_integer(std::string text,
                                           unsigned address_bits) {
    BuiltinType explicit_type = BuiltinType::I32;
    bool has_explicit = false;
    static constexpr std::pair<std::string_view, BuiltinType> suffixes[]{
        {"iptr", BuiltinType::Iptr}, {"uptr", BuiltinType::Uptr},
        {"i128", BuiltinType::I128}, {"u128", BuiltinType::U128},
        {"i64", BuiltinType::I64}, {"u64", BuiltinType::U64},
        {"i32", BuiltinType::I32}, {"u32", BuiltinType::U32},
        {"i16", BuiltinType::I16}, {"u16", BuiltinType::U16},
        {"i8", BuiltinType::I8}, {"u8", BuiltinType::U8},
    };
    for (const auto& [suffix, type] : suffixes) {
        if (text.size() > suffix.size() && text.ends_with(suffix)) {
            text.resize(text.size() - suffix.size());
            explicit_type = type;
            has_explicit = true;
            break;
        }
    }
    text.erase(std::remove(text.begin(), text.end(), '_'), text.end());
    unsigned base = 10;
    bool decimal = true;
    std::string_view digits(text);
    if (digits.starts_with("0x") || digits.starts_with("0X")) {
        base = 16;
        decimal = false;
        digits.remove_prefix(2);
    } else if (digits.starts_with("0b") || digits.starts_with("0B")) {
        base = 2;
        decimal = false;
        digits.remove_prefix(2);
    } else if (digits.size() > 1 && digits.front() == '0') {
        base = 8;
        decimal = false;
        digits.remove_prefix(1);
    }
    const auto parsed = parse_uint128(digits, base);
    if (!parsed) return std::nullopt;
    const auto value = *parsed;
    if (has_explicit) {
        const auto bits = builtin_bits(explicit_type, address_bits);
        if (bits == 0 ||
            (builtin_signed(explicit_type) ? !fits_signed_positive(value, bits)
                                           : !fits_unsigned(value, bits))) {
            return std::nullopt;
        }
    } else if (decimal) {
        if (fits_signed_positive(value, 32)) {
            explicit_type = BuiltinType::I32;
        } else if (fits_signed_positive(value, 64)) {
            explicit_type = BuiltinType::I64;
        } else if (fits_signed_positive(value, 128)) {
            explicit_type = BuiltinType::I128;
        } else {
            return std::nullopt;
        }
    } else if (fits_signed_positive(value, 32)) {
        explicit_type = BuiltinType::I32;
    } else if (fits_unsigned(value, 32)) {
        explicit_type = BuiltinType::U32;
    } else if (fits_signed_positive(value, 64)) {
        explicit_type = BuiltinType::I64;
    } else if (fits_unsigned(value, 64)) {
        explicit_type = BuiltinType::U64;
    } else if (fits_signed_positive(value, 128)) {
        explicit_type = BuiltinType::I128;
    } else {
        explicit_type = BuiltinType::U128;
    }
    return ParsedInteger{value, explicit_type};
}

} // namespace

std::optional<ParsedInteger> patch_initial(const Expr& expression,
                                           unsigned address_bits) {
    if (expression.evaluated_integer)
        return ParsedInteger{expression.evaluated_integer->value,
                             expression.evaluated_integer->type};
    if (expression.kind == Expr::Kind::Parenthesized && expression.left) {
        return patch_initial(*expression.left, address_bits);
    }
    if (expression.kind == Expr::Kind::Integer) {
        return parse_integer(expression.text, address_bits);
    }
    if (expression.kind != Expr::Kind::Unary || !expression.left ||
        (expression.text != "+" && expression.text != "-" &&
         expression.text != "~")) {
        return std::nullopt;
    }
    auto value = patch_initial(*expression.left, address_bits);
    if (!value) return std::nullopt;
    const auto bits = builtin_bits(value->type, address_bits);
    if (expression.text == "-") {
        value->value = mask_to(negate(value->value), bits);
    } else if (expression.text == "~") {
        value->value = mask_to(bit_not(value->value), bits);
    }
    return value;
}

std::optional<hir::TypeId> ManagedLowerer::atomic_pointee(const Expr& expression) {
    const auto pointer_id = infer_type(expression);
    if (!pointer_id) return std::nullopt;
    const auto& pointer = hir_.type(*pointer_id);
    if (pointer.kind != hir::Type::Kind::Pointer || !pointer.pointee ||
        !atomic_object_type(hir_, *pointer.pointee)) {
        return std::nullopt;
    }
    return pointer.pointee;
}

// Memoized for the current bindings: lower_statement and every new
// binding discard the results.
std::optional<hir::TypeId> ManagedLowerer::infer_type(const Expr& expression) {
    if (const auto found = inferred_types_.find(&expression);
        found != inferred_types_.end())
        return found->second;
    const auto type = compute_type(expression);
    inferred_types_.emplace(&expression, type);
    return type;
}

void ManagedLowerer::forget_types() {
    if (!inferred_types_.empty()) inferred_types_ = {};
}

std::optional<hir::TypeId> ManagedLowerer::compute_type(const Expr& expression) {
    switch (expression.kind) {
    case Expr::Kind::VoidValue: return hir_.builtin(BuiltinType::Void);
    case Expr::Kind::Quote: return std::nullopt;
    case Expr::Kind::ByteSequence: return std::nullopt;
    case Expr::Kind::Address:
        return expression.type ? std::optional<hir::TypeId>(hir_.intern_type(expression.type))
                               : std::nullopt;
    case Expr::Kind::Integer: {
        const auto parsed = patch_initial(expression, hir_.address_bits);
        return parsed
                   ? std::optional<hir::TypeId>(
                         expression.type
                             ? hir_.intern_type(expression.type)
                             : *hir_.builtin(parsed->type))
                   : std::nullopt;
    }
    case Expr::Kind::Floating: {
        const auto parsed = parse_floating(expression,
                                           hir_.address_bits);
        return parsed ? hir_.builtin(parsed->type) : std::nullopt;
    }
    case Expr::Kind::Name: {
        if (const auto* local = find_local(name_key(expression))) {
            if (array_type(hir_, local->type)) {
                if (local->dynamic_address) {
                    return hir_.pointer_to(
                        *hir_.type(local->type).element);
                }
                return hir_.pointer_to(qualified_array_element(local->type));
            }
            return atomic_object_type(hir_, local->type)
                       ? std::optional<hir::TypeId>(
                             hir_.unqualified(local->type))
                       : std::optional<hir::TypeId>(local->type);
        }
        const auto found = parameter_values_.find(name_key(expression));
        if (found != parameter_values_.end()) {
            return current_.values[found->second.value].type;
        }
        const auto* object = resolve_object(expression);
        if (object && global_object(*object)) {
            if (array_type(hir_, object->type)) {
                return hir_.pointer_to(qualified_array_element(object->type));
            }
            return atomic_object_type(hir_, object->type)
                       ? std::optional<hir::TypeId>(
                             hir_.unqualified(object->type))
                       : std::optional<hir::TypeId>(object->type);
        }
        if (const auto* function = resolve_function(expression)) {
            return function_pointer_type(*function);
        }
        return resolve_label(expression)
                   ? hir_.builtin(BuiltinType::Label) : std::nullopt;
    }
    case Expr::Kind::Parenthesized:
        return expression.left ? infer_type(*expression.left) : std::nullopt;
    case Expr::Kind::Cast:
        return expression.type
                   ? std::optional<hir::TypeId>(
                         hir_.intern_type(expression.type))
                   : std::nullopt;
    case Expr::Kind::CompoundLiteral: {
        if (!expression.type) return std::nullopt;
        const auto type = hir_.intern_type(expression.type);
        return array_type(hir_, type) ? hir_.pointer_to(qualified_array_element(type)) : type;
    }
    case Expr::Kind::Sizeof:
    case Expr::Kind::Alignof:
    case Expr::Kind::Offsetof:
        return hir_.builtin(BuiltinType::Uptr);
    case Expr::Kind::Unary:
        if (expression.text == "++" || expression.text == "--" ||
            expression.text == "post++" || expression.text == "post--") {
            const auto name = expression.left ? local_name(*expression.left)
                                              : std::nullopt;
            const auto* local = name ? find_local(*name) : nullptr;
            if (local) {
                if (array_type(hir_, local->type)) {
                    return std::nullopt;
                }
                return atomic_object_type(hir_, local->type)
                           ? std::optional<hir::TypeId>(
                                 hir_.unqualified(local->type))
                           : std::optional<hir::TypeId>(local->type);
            }
            const auto designator = expression.left
                                        ? designator_type(*expression.left)
                                        : std::nullopt;
            return designator && atomic_object_type(hir_, *designator)
                       ? std::optional<hir::TypeId>(
                             hir_.unqualified(*designator))
                       : designator;
        }
        if (!expression.left) return std::nullopt;
        if (expression.text == "&") {
            if (expression.left->kind == Expr::Kind::Unary &&
                expression.left->text == "*" && expression.left->left) {
                const auto pointer = infer_type(*expression.left->left);
                return pointer && pointer_type(hir_, *pointer)
                           ? pointer : std::nullopt;
            }
            if (const auto designator =
                    designator_type(*expression.left)) {
                return hir_.pointer_to(*designator);
            }
            const auto name = local_name(*expression.left);
            if (!name) return std::nullopt;
            if (const auto* local = find_local(*name)) {
                return hir_.pointer_to(local->type);
            }
            const auto parameter = parameter_values_.find(*name);
            if (parameter != parameter_values_.end()) {
                return hir_.pointer_to(
                    current_.values[parameter->second.value].type);
            }
            if (const auto* object = resolve_object(*expression.left);
                object && global_object(*object)) {
                return hir_.pointer_to(object->type);
            }
            if (const auto* function = resolve_function(*expression.left))
                return function_pointer_type(*function);
            return std::nullopt;
        }
        if (const auto operand = infer_type(*expression.left)) {
            if (expression.text == "!") {
                return vector_type(hir_, *operand)
                           ? vector_mask_type(*operand)
                           : hir_.builtin(BuiltinType::Bool);
            }
            if (expression.text == "*") {
                const auto& pointer = hir_.type(*operand);
                if (pointer.kind != hir::Type::Kind::Pointer ||
                    !pointer.pointee) {
                    return std::nullopt;
                }
                if (hir_.type(*pointer.pointee).kind ==
                    hir::Type::Kind::Function)
                    return operand;
                if (array_type(hir_, *pointer.pointee)) {
                    return hir_.pointer_to(
                        qualified_array_element(*pointer.pointee));
                }
                if (!managed_value_type(hir_, *pointer.pointee)) {
                    return std::nullopt;
                }
                return atomic_object_type(hir_, *pointer.pointee)
                           ? std::optional<hir::TypeId>(
                                 hir_.unqualified(*pointer.pointee))
                           : pointer.pointee;
            }
            if (floating_type(hir_, *operand)) {
                return expression.text == "~" ? std::nullopt : operand;
            }
            return promote(*operand);
        }
        return std::nullopt;
    case Expr::Kind::Binary: {
        if (expression.text == "member" ||
            expression.text == "pointer_member") {
            const auto type = designator_type(expression, nullptr, ObjectAccess::Value);
            if (!type) return std::nullopt;
            const auto& member = hir_.type(*type);
            if (member.kind == hir::Type::Kind::Array &&
                member.element) {
                return hir_.pointer_to(qualified_array_element(*type));
            }
            return atomic_object_type(hir_, *type)
                       ? std::optional<hir::TypeId>(
                             hir_.unqualified(*type))
                       : type;
        }
        if (expression.text == "index") {
            if (!expression.left || !expression.right) return std::nullopt;
            const auto base = infer_type(*expression.left);
            const auto index = infer_type(*expression.right);
            if (!base || !index || !integer_type(hir_, *index)) {
                return std::nullopt;
            }
            const auto& aggregate = hir_.type(*base);
            if (aggregate.kind == hir::Type::Kind::Vector) {
                return aggregate.element;
            }
            if (aggregate.kind != hir::Type::Kind::Pointer ||
                !aggregate.pointee) {
                return std::nullopt;
            }
            if (array_type(hir_, *aggregate.pointee)) {
                return hir_.pointer_to(
                    qualified_array_element(*aggregate.pointee));
            }
            return managed_value_type(hir_, *aggregate.pointee)
                       ? (atomic_object_type(hir_, *aggregate.pointee)
                              ? std::optional<hir::TypeId>(
                                    hir_.unqualified(*aggregate.pointee))
                              : aggregate.pointee)
                       : std::nullopt;
        }
        if (expression.text == "&&" || expression.text == "||") {
            return hir_.builtin(BuiltinType::Bool);
        }
        const auto left = infer_type(*expression.left);
        const auto right = infer_type(*expression.right);
        if (!left || !right) return std::nullopt;
        const bool left_pointer = pointer_type(hir_, *left);
        const bool right_pointer = pointer_type(hir_, *right);
        if (expression.text == "+" && left_pointer &&
            integer_type(hir_, *right)) {
            return left;
        }
        if (expression.text == "+" && right_pointer &&
            integer_type(hir_, *left)) {
            return right;
        }
        if (expression.text == "-" && left_pointer &&
            integer_type(hir_, *right)) {
            return left;
        }
        if (expression.text == "-" && left_pointer && right_pointer) {
            return hir_.builtin(BuiltinType::Iptr);
        }
        if (expression.text == "==" || expression.text == "!=" ||
            expression.text == "<" || expression.text == "<=" ||
            expression.text == ">" || expression.text == ">=") {
            const auto common = common_type(*left, *right);
            return common && vector_type(hir_, *common)
                       ? vector_mask_type(*common)
                       : hir_.builtin(BuiltinType::Bool);
        }
        if (expression.text == "<<" || expression.text == ">>") {
            return shift_type(*left, *right);
        }
        return common_type(*left, *right);
    }
    case Expr::Kind::Conditional: {
        const auto then_type = infer_type(*expression.right);
        const auto else_type = infer_type(*expression.third);
        return then_type && else_type ? conditional_type(expression, *then_type, *else_type)
                                      : std::nullopt;
    }
    case Expr::Kind::Assign: {
        if (!expression.left) return std::nullopt;
        const Expr* target = expression.left.get();
        while (target->kind == Expr::Kind::Parenthesized && target->left)
            target = target->left.get();
        if (target->kind == Expr::Kind::Binary &&
            target->text == "index") return infer_type(*target);
        const auto type = designator_type(*target);
        if (!type || !managed_value_type(hir_, *type) ||
            hir_.type(*type).is_const) return std::nullopt;
        return atomic_object_type(hir_, *type)
            ? std::optional<hir::TypeId>(hir_.unqualified(*type))
            : type;
    }
    case Expr::Kind::Call: {
        if (expression.left) {
            const auto target = infer_type(*expression.left);
            if (target) {
                const auto& pointer = hir_.type(*target);
                if (pointer.kind == hir::Type::Kind::Pointer &&
                    pointer.pointee &&
                    hir_.type(*pointer.pointee).function) {
                    return hir_.unqualified(hir_.type(*pointer.pointee)
                        .function->result_type);
                }
            }
        }
        if (!expression.left || expression.left->kind != Expr::Kind::Name) {
            return std::nullopt;
        }
        if (expression.left->text == "$::patch") {
            if (expression.arguments.empty()) return std::nullopt;
            const auto initial = patch_initial(
                *expression.arguments.front(), hir_.address_bits);
            return initial ? hir_.builtin(initial->type)
                           : infer_type(*expression.arguments.front());
        }
        if (expression.left->text == "$::alignof") {
            return hir_.builtin(BuiltinType::Uptr);
        }
        if (expression.left->text == "$::return_address" ||
            expression.left->text == "$::stack_address") {
            return hir_.builtin(BuiltinType::Uptr);
        }
        if (expression.left->text == "$::expect") {
            return expression.arguments.size() == 2
                       ? infer_type(*expression.arguments.front())
                       : std::nullopt;
        }
        if (floating_intrinsic(expression) != FloatingIntrinsic::None) {
            if (expression.arguments.empty()) return std::nullopt;
            const auto type = infer_type(*expression.arguments.front());
            return type ? std::optional(hir_.unqualified(*type)) : std::nullopt;
        }
        if (memory_intrinsic(expression) != MemoryIntrinsic::None)
            return expression.arguments.empty() ? std::nullopt : infer_type(*expression.arguments.front());
        if (const auto operation = bit_intrinsic(expression);
            operation != BitIntrinsic::None) {
            if (bit_count_intrinsic(operation)) return hir_.builtin(BuiltinType::U32);
            if (expression.arguments.empty()) return std::nullopt;
            const auto type = infer_type(*expression.arguments.front());
            return type ? std::optional(hir_.unqualified(*type)) : std::nullopt;
        }
        if (expression.left->text == "$::variadic_next")
            return hir_.intern_type(variadic_read_type(expression.type));
        if (expression.left->text == "$::variadic_copy")
            return hir_.pointer_to(*hir_.builtin(BuiltinType::Void));
        if (expression.left->text == "$::assume" ||
            expression.left->text == "$::_nop" ||
            expression.left->text == "$::unreachable" ||
            expression.left->text == "$::trap" ||
            expression.left->text == "$::variadic_start") {
            return hir_.builtin(BuiltinType::Void);
        }
        if (expression.left->text == "$::atomic_thread_fence" ||
            expression.left->text == "$::atomic_signal_fence" ||
            expression.left->text == "$::atomic_store") {
            return hir_.builtin(BuiltinType::Void);
        }
        if (expression.left->text == "$::atomic_compare_exchange" ||
            expression.left->text == "$::atomic_is_lock_free") {
            return hir_.builtin(BuiltinType::Bool);
        }
        if (atomic_intrinsic(expression.left->text)) {
            if (expression.arguments.empty()) return std::nullopt;
            const auto pointee = atomic_pointee(
                *expression.arguments.front());
            return pointee ? std::optional<hir::TypeId>(
                                 hir_.unqualified(*pointee))
                           : std::nullopt;
        }
        const auto* function = resolve_function(*expression.left);
        return function && callable(*function)
                   ? std::optional<hir::TypeId>(hir_.unqualified(function->result_type))
                   : std::nullopt;
    }
    case Expr::Kind::Character: {
        return hir_.builtin(BuiltinType::U32);
    }
    case Expr::Kind::String:
        return std::nullopt;
    case Expr::Kind::AggregateInitializer:
        return std::nullopt;
    }
    return std::nullopt;
}

std::optional<hir::TypeId> ManagedLowerer::promote(hir::TypeId type) {
    if (vector_integer_type(hir_, type)) return type;
    if (!integer_type(hir_, type)) return std::nullopt;
    return type_bits(hir_, type) < 32 ? hir_.builtin(BuiltinType::I32)
                                      : std::optional<hir::TypeId>(type);
}

// A shift has the left operand's promoted type. A scalar that a vector
// shifts takes the type of the lanes and fills them.
std::optional<hir::TypeId> ManagedLowerer::shift_type(hir::TypeId left, hir::TypeId right) {
    if (vector_type(hir_, left) || !vector_type(hir_, right)) return promote(left);
    if (!integer_type(hir_, left) || !vector_integer_type(hir_, right)) return std::nullopt;
    const auto& shape = hir_.type(right);
    return hir_.vector_of(*shape.element, shape.lanes, shape.scalable);
}

// Two lane types meet without a promotion.
std::optional<hir::TypeId> ManagedLowerer::common_lane(hir::TypeId left, hir::TypeId right) {
    if (left == right) return left;
    if (!integer_type(hir_, left) || !integer_type(hir_, right)) return common_type(left, right);
    const IntegerType a{type_bits(hir_, left), signed_type(hir_, left)};
    const auto common = common_lane_type(a, {type_bits(hir_, right), signed_type(hir_, right)});
    return common.bits == a.bits && common.is_signed == a.is_signed ? left : right;
}

// A null pointer constant arm takes the other pointer arm's type; source
// validation retained the zero proof of a cast to `void *`.
std::optional<hir::TypeId> ManagedLowerer::conditional_type(const Expr& expression, hir::TypeId left, hir::TypeId right) {
    if (pointer_type(hir_, left) && pointer_type(hir_, right)) {
        const bool yes_null = proven_null_pointer_cast(*expression.right);
        const bool no_null = proven_null_pointer_cast(*expression.third);
        if (yes_null != no_null) return hir_.unqualified(no_null ? left : right);
    }
    return conditional_type(left, right);
}

std::optional<hir::TypeId> ManagedLowerer::conditional_type(hir::TypeId left, hir::TypeId right) {
    if (void_type(hir_, left) && void_type(hir_, right)) return left;
    const bool a = pointer_type(hir_, left), b = pointer_type(hir_, right);
    if (a && b) return hir_.common_pointer_type(left, right);
    // Source validation owns the integer-zero proof, retained on the source arm.
    // Destination-typed lowering applies the selected null representation.
    if (a && integer_type(hir_, right)) return hir_.unqualified(left);
    if (b && integer_type(hir_, left)) return hir_.unqualified(right);
    return common_type(left, right);
}

std::optional<hir::TypeId> ManagedLowerer::common_type(hir::TypeId left, hir::TypeId right) {
    if (representation_compatible(hir_, left, right) &&
        hir_.type(left).kind == hir::Type::Kind::Record) {
        return left;
    }
    const bool left_vector = vector_type(hir_, left);
    const bool right_vector = vector_type(hir_, right);
    if (left_vector || right_vector) {
        const auto vector = left_vector ? left : right;
        const auto scalar = left_vector ? right : left;
        const auto& shape = hir_.type(vector);
        if (left_vector && right_vector) {
            const auto& other = hir_.type(scalar);
            if (shape.lanes != other.lanes ||
                shape.scalable != other.scalable || !shape.element ||
                !other.element) {
                return std::nullopt;
            }
            const auto element = common_lane(*shape.element, *other.element);
            return element
                       ? std::optional<hir::TypeId>(
                             hir_.vector_of(*element, shape.lanes,
                                            shape.scalable))
                       : std::nullopt;
        }
        if (!shape.element ||
            (!integer_type(hir_, scalar) &&
             !floating_type(hir_, scalar))) {
            return std::nullopt;
        }
        // The scalar takes the type of the lanes.
        return hir_.vector_of(*shape.element, shape.lanes, shape.scalable);
    }
    if (pointer_type(hir_, left) && pointer_type(hir_, right))
        return hir_.common_pointer_type(left, right);
    if (representation_compatible(hir_, left, right) && label_type(hir_, left)) return left;
    if (floating_type(hir_, left) && floating_type(hir_, right)) {
        return type_bits(hir_, left) >= type_bits(hir_, right) ? left : right;
    }
    if (floating_type(hir_, left) && integer_type(hir_, right)) {
        return left;
    }
    if (integer_type(hir_, left) && floating_type(hir_, right)) {
        return right;
    }
    if (!integer_type(hir_, left) || !integer_type(hir_, right)) return std::nullopt;
    left = *promote(left);
    right = *promote(right);
    if (left == right) return left;
    const IntegerType lhs{type_bits(hir_, left), signed_type(hir_, left)};
    const IntegerType rhs{type_bits(hir_, right), signed_type(hir_, right)};
    const auto common = common_integer_type(lhs, rhs);
    return common.bits == lhs.bits && common.is_signed == lhs.is_signed ? left : right;
}

std::optional<hir::TypeId> ManagedLowerer::vector_mask_type(hir::TypeId vector) {
    const auto& type = hir_.type(vector);
    if (type.kind != hir::Type::Kind::Vector || !type.element) {
        return std::nullopt;
    }
    BuiltinType mask = BuiltinType::I8;
    switch (type_bits(hir_, *type.element)) {
    case 8: mask = BuiltinType::I8; break;
    case 16: mask = BuiltinType::I16; break;
    case 32: mask = BuiltinType::I32; break;
    case 64: mask = BuiltinType::I64; break;
    case 128: mask = BuiltinType::I128; break;
    default: return std::nullopt;
    }
    return hir_.vector_of(*hir_.builtin(mask), type.lanes,
                          type.scalable);
}

ValueId ManagedLowerer::address_space_base(const AddressSpaceEntry& space, SourceLocation location) {
    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    if (space.base_object.empty()) return constant(UInt128{space.base}, uptr, location);
    const auto object = std::ranges::find(hir_.objects, space.base_object, &hir::Object::link_symbol);
    if (object == hir_.objects.end() || object->linkage != Linkage::Global ||
        !pointer_type(hir_, object->type) || hir_.type(object->type).address_space != 0) {
        diagnostics_.error(location, "address_space base_object '" + space.base_object +
            "' requires a declaration of a global generic pointer object");
        failed_ = true;
        return constant(UInt128{}, uptr, location);
    }
    return cast(load_global(*object, location), uptr, location);
}

ValueId ManagedLowerer::convert_address_space(ValueId source, hir::TypeId destination,
                              SourceLocation location, bool preserve_null) {
    const auto from = hir_.type(current_.values[source.value].type).address_space;
    const auto to = hir_.type(destination).address_space;
    if (preserve_null && null_pointer_value(source))
        return *null_pointer_constant(destination, location);
    if (from && to) {
        const auto generic = hir_.pointer_to(*hir_.type(current_.values[source.value].type).pointee);
        return cast(cast(source, generic, location), destination, location);
    }
    const auto* space = model_address_space(from ? from : to);
    const auto uptr = *hir_.builtin(BuiltinType::Uptr);
    const auto original = cast(source, uptr, location);
    const auto base = address_space_base(*space, location);
    auto address = space->base == 0 && space->base_object.empty() ? original
        : integer_binary(from ? BinaryOperation::Add : BinaryOperation::Subtract,
                         uptr, original, base, location);
    if (preserve_null && address != original) {
        const auto condition = booleanize(source, location);
        const auto zero = constant(UInt128{}, uptr, location);
        const auto select = add_value(ValueKind::Select, uptr, location);
        current_.values[select.value].operands = {condition, address, zero};
        address = select;
    }
    return cast(address, destination, location);
}

ValueId ManagedLowerer::access_address(ValueId address, SourceLocation location) {
    const auto pointer = hir_.type(current_.values[address.value].type);
    if (!model_address_space(pointer.address_space) || !pointer.pointee) return address;
    return convert_address_space(address, hir_.pointer_to(*pointer.pointee), location, false);
}

ValueId ManagedLowerer::cast(ValueId source, hir::TypeId destination, SourceLocation location) {
    const auto source_type = current_.values[source.value].type;
    if (source_type == destination) {
        return source;
    }
    if (pointer_type(hir_, source_type) && pointer_type(hir_, destination)) {
        const auto from = hir_.type(source_type).address_space;
        const auto to = hir_.type(destination).address_space;
        if (from != to && address_space_convertible(from, to, true))
            return convert_address_space(source, destination, location);
    }
    if (hir_.type(destination).kind == hir::Type::Kind::Builtin &&
        hir_.type(destination).builtin == BuiltinType::Bool) {
        source = booleanize(source, location);
        if (current_.values[source.value].type == destination) return source;
    }
    if (representation_compatible(hir_, source_type, destination)) {
        const auto value = add_value(ValueKind::Cast, destination, location);
        auto& cast_value = current_.values[value.value];
        cast_value.operands.push_back(source);
        cast_value.cast = CastOperation::Reinterpret;
        return value;
    }
    if (hir_.type(source_type).kind == hir::Type::Kind::Record ||
        hir_.type(destination).kind == hir::Type::Kind::Record) {
        diagnostics_.error(
            location,
            "a record value requires the same nominal record type");
        failed_ = true;
        return source;
    }
    if (vector_type(hir_, destination) &&
        !vector_type(hir_, source_type)) {
        const auto& vector = hir_.type(destination);
        source = cast(source, *vector.element, location);
        const auto value = add_value(ValueKind::Splat, destination,
                                     location);
        current_.values[value.value].operands.push_back(source);
        return value;
    }
    if (vector_type(hir_, source_type) &&
        vector_type(hir_, destination)) {
        const auto& source_vector = hir_.type(source_type);
        const auto& target_vector = hir_.type(destination);
        if (source_vector.lanes != target_vector.lanes ||
            source_vector.scalable != target_vector.scalable) {
            diagnostics_.error(
                location,
                "vector conversion requires matching lane counts and "
                "scalability");
            failed_ = true;
            return source;
        }
        const auto source_element = *source_vector.element;
        const auto target_element = *target_vector.element;
        const auto value = add_value(ValueKind::Cast, destination,
                                     location);
        auto& cast_value = current_.values[value.value];
        cast_value.operands.push_back(source);
        const auto source_bits = type_bits(hir_, source_element);
        const auto target_bits = type_bits(hir_, target_element);
        if (integer_type(hir_, source_element) &&
            floating_type(hir_, target_element)) {
            cast_value.cast = signed_type(hir_, source_element)
                                  ? CastOperation::SignedIntegerToFloat
                                  : CastOperation::UnsignedIntegerToFloat;
        } else if (floating_type(hir_, source_element) &&
                   integer_type(hir_, target_element)) {
            cast_value.cast = signed_type(hir_, target_element)
                                  ? CastOperation::FloatToSignedInteger
                                  : CastOperation::FloatToUnsignedInteger;
        } else if (floating_type(hir_, source_element) &&
                   floating_type(hir_, target_element)) {
            cast_value.cast = source_bits < target_bits
                                  ? CastOperation::FloatExtend
                                  : CastOperation::FloatTruncate;
        } else {
            cast_value.cast = source_bits < target_bits
                                  ? (signed_type(hir_, source_element)
                                         ? CastOperation::SignExtend
                                         : CastOperation::ZeroExtend)
                              : source_bits > target_bits
                                  ? CastOperation::Truncate
                                  : CastOperation::Reinterpret;
        }
        return value;
    }
    if (floating_type(hir_, source_type) && floating_type(hir_, destination)) {
        const auto value = add_value(ValueKind::Cast, destination, location);
        auto& cast_value = current_.values[value.value];
        cast_value.operands.push_back(source);
        const auto from_bits = type_bits(hir_, source_type);
        const auto to_bits = type_bits(hir_, destination);
        cast_value.cast = from_bits < to_bits ? CastOperation::FloatExtend
                        : from_bits > to_bits ? CastOperation::FloatTruncate
                                              : CastOperation::Reinterpret;
        return value;
    }
    if (integer_type(hir_, source_type) &&
        floating_type(hir_, destination)) {
        const auto value = add_value(ValueKind::Cast, destination, location);
        auto& cast_value = current_.values[value.value];
        cast_value.operands.push_back(source);
        cast_value.cast = signed_type(hir_, source_type)
                              ? CastOperation::SignedIntegerToFloat
                              : CastOperation::UnsignedIntegerToFloat;
        return value;
    }
    if (floating_type(hir_, source_type) &&
        integer_type(hir_, destination)) {
        const auto value = add_value(ValueKind::Cast, destination, location);
        auto& cast_value = current_.values[value.value];
        cast_value.operands.push_back(source);
        cast_value.cast = signed_type(hir_, destination)
                              ? CastOperation::FloatToSignedInteger
                              : CastOperation::FloatToUnsignedInteger;
        return value;
    }
    const auto source_bits = type_bits(hir_, source_type);
    const auto destination_bits = type_bits(hir_, destination);
    const auto value = add_value(ValueKind::Cast, destination, location);
    auto& cast_value = current_.values[value.value];
    cast_value.operands.push_back(source);
    cast_value.cast = source_bits < destination_bits
                          ? (signed_type(hir_, source_type)
                                 ? CastOperation::SignExtend
                                 : CastOperation::ZeroExtend)
                          : source_bits > destination_bits
                                ? CastOperation::Truncate
                                : CastOperation::Reinterpret;
    return value;
}

bool ManagedLowerer::compatible_pointer_conversion(hir::TypeId source,
                                   hir::TypeId destination,
                                   unsigned depth,
                                   bool intermediate_const) const {
    bool immediate = depth == 0;
    for (;;) {
        const auto& from = hir_.type(source);
        const auto& to = hir_.type(destination);
        const bool arrays = array_type(hir_, source) && array_type(hir_, destination);
        if (from.is_atomic != to.is_atomic) return false;
        if (!arrays && ((from.is_const && !to.is_const) ||
                        (from.is_volatile && !to.is_volatile))) return false;
        if (!arrays && !immediate && !intermediate_const &&
            ((!from.is_const && to.is_const) ||
             (!from.is_volatile && to.is_volatile))) return false;
        if (immediate &&
            (void_type(hir_, source) || void_type(hir_, destination))) {
            return from.kind != hir::Type::Kind::Function &&
                   to.kind != hir::Type::Kind::Function;
        }
        immediate = false;
        if (from.byte_order != to.byte_order) return false;
        if (from.kind == hir::Type::Kind::Pointer &&
            to.kind == hir::Type::Kind::Pointer && from.pointee && to.pointee) {
            if (from.address_space != to.address_space) return false;
            intermediate_const = intermediate_const && to.is_const;
            source = *from.pointee;
            destination = *to.pointee;
            continue;
        }
        if ((from.kind == hir::Type::Kind::Array || from.kind == hir::Type::Kind::Vector) &&
            from.kind == to.kind && from.element && to.element) {
            if (from.lanes != to.lanes || from.scalable != to.scalable) return false;
            source = arrays ? qualified_array_element(source) : *from.element;
            destination = arrays ? qualified_array_element(destination) : *to.element;
            continue;
        }
        // Callable identity ignores may_alias at every level.
        if (from.kind == hir::Type::Kind::Function && to.kind == hir::Type::Kind::Function)
            return hir::same_callable_type(hir_, source, destination);
        return representation_compatible(hir_, source, destination);
    }
}

// A pointer to a record converts to a pointer to a type embedded in it,
// and an explicit cast converts back, by the embedded member's offset; a
// null pointer stays null. Qualifiers were checked in the frontend.
std::optional<ValueId> ManagedLowerer::embedded_pointer_cast(ValueId source, hir::TypeId destination,
                                             bool explicit_cast, SourceLocation location) {
    const auto source_type = current_.values[source.value].type;
    const auto& from = hir_.type(source_type);
    const auto& to = hir_.type(destination);
    if (from.kind != hir::Type::Kind::Pointer || to.kind != hir::Type::Kind::Pointer ||
        !from.pointee || !to.pointee || from.address_space != to.address_space) return std::nullopt;
    const auto outer = hir_.type(*from.pointee).record, inner = hir_.type(*to.pointee).record;
    if (!outer || !inner || *outer == *inner) return std::nullopt;
    bool downward = false;
    auto offset = hir::embedded_member_offset(hir_, *outer, *inner);
    if (!offset && explicit_cast) {
        offset = hir::embedded_member_offset(hir_, *inner, *outer);
        downward = true;
    }
    if (!offset) return std::nullopt;
    if (*offset == 0 || !current_block_) return cast(source, destination, location);
    const auto null = null_pointer_constant(destination, location);
    if (!null) {
        failed_ = true;
        return source;
    }
    const auto nonnull = booleanize(source, location);
    const auto entry = *current_block_;
    const auto adjust = new_block(location);
    const auto merge = new_block(location);
    terminate(TerminatorKind::ConditionalBranch, location, nonnull, {adjust, merge});
    enter(adjust);
    const auto bytes_type = hir_.pointer_to(*hir_.builtin(BuiltinType::U8));
    const auto bytes = cast(source, bytes_type, location);
    const auto displacement = constant(UInt128{*offset}, *hir_.builtin(BuiltinType::Iptr), location);
    const auto moved = pointer_offset(bytes, bytes_type, displacement, !downward, location);
    const auto adjusted = cast(*moved, destination, location);
    const auto adjusted_block = *current_block_;
    terminate(TerminatorKind::Branch, location, std::nullopt, {merge});
    enter(merge);
    const auto result = add_value(ValueKind::Phi, destination, location);
    current_.values[result.value].incoming = {{entry, *null}, {adjusted_block, adjusted}};
    return result;
}

ValueId ManagedLowerer::assignment_cast(ValueId source, hir::TypeId destination,
                        SourceLocation location) {
    if (const auto embedded = embedded_pointer_cast(source, destination, false, location))
        return *embedded;
    const auto& from = hir_.type(current_.values[source.value].type);
    const auto& to = hir_.type(destination);
    if (from.kind == hir::Type::Kind::Pointer &&
        to.kind == hir::Type::Kind::Pointer && from.pointee && to.pointee &&
        (!address_space_convertible(from.address_space, to.address_space) ||
         !compatible_pointer_conversion(*from.pointee, *to.pointee))) {
        // A null pointer constant, such as `(void *)0`, converts to every
        // pointer type.
        if (null_pointer_value(source))
            if (const auto null = null_pointer_constant(destination, location)) return *null;
        diagnostics_.error(location,
            "implicit pointer conversion changes address space, discards qualifiers, or uses incompatible pointee types");
        failed_ = true;
        return source;
    }
    return cast(source, destination, location);
}

ValueId ManagedLowerer::constant(UInt128 integer, hir::TypeId type, SourceLocation location) {
    const auto value = add_value(ValueKind::ConstantInteger, type, location);
    current_.values[value.value].integer = integer.low;
    current_.values[value.value].integer_high = integer.high;
    return value;
}

ValueId ManagedLowerer::floating_constant(std::uint64_t bits, hir::TypeId type,
                          std::uint64_t bits_high,
                          SourceLocation location) {
    const auto value = add_value(ValueKind::ConstantFloating, type, location);
    current_.values[value.value].integer = bits;
    current_.values[value.value].integer_high = bits_high;
    return value;
}

// Whether `value` is the constant null pointer of its type, as a null
// pointer constant lowers.
bool ManagedLowerer::null_pointer_value(ValueId value) {
    const auto& constant = current_.values[value.value];
    const auto& type = hir_.type(constant.type);
    const auto* space = type.kind == hir::Type::Kind::Pointer
        ? find_address_space(target_, type.address_space) : nullptr;
    return space && constant.kind == ValueKind::ConstantInteger &&
        constant.integer == space->null_low && constant.integer_high == space->null_high;
}

std::optional<ValueId> ManagedLowerer::null_pointer_constant(hir::TypeId type,
                                             SourceLocation location) {
    const auto* space = find_address_space(target_, hir_.type(type).address_space);
    if (!space || !space->native_lowering) {
        diagnostics_.error(location,
            "pointer conversion has no native address-space representation");
        return std::nullopt;
    }
    const auto bits = space->pointer_bits ? space->pointer_bits : hir_.address_bits;
    const UInt128 null{space->null_low, space->null_high};
    if (bits != type_bits(hir_, type) || !fits_unsigned(null, bits)) {
        diagnostics_.error(location,
            "null pointer representation does not fit the pointer type");
        return std::nullopt;
    }
    return constant(null, type, location);
}

ValueId ManagedLowerer::booleanize(ValueId source, SourceLocation location) {
    const auto type = current_.values[source.value].type;
    if (!scalar_type(hir_, type)) {
        diagnostics_.error(location,
                           "a non-scalar value cannot be used as a condition");
        failed_ = true;
        return constant(0, *hir_.builtin(BuiltinType::Bool), location);
    }
    std::optional<ValueId> zero;
    if (pointer_type(hir_, type)) zero = null_pointer_constant(type, location);
    else zero = floating_type(hir_, type)
        ? floating_constant(0, type, 0, location) : constant(0, type, location);
    if (!zero) {
        failed_ = true;
        return constant(0, *hir_.builtin(BuiltinType::Bool), location);
    }
    const auto result = add_value(ValueKind::Binary,
                                  *hir_.builtin(BuiltinType::Bool), location);
    auto& value = current_.values[result.value];
    value.binary = BinaryOperation::NotEqual;
    value.operands = {source, *zero};
    return result;
}

} // namespace cross::mir
