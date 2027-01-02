// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_build_support.hpp"
#include "common/allocation.hpp"
#include "common/integer_semantics.hpp"
#include "common/uint128.hpp"
#include "common/workers.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "middle/abi_value.hpp"
#include "middle/initializer.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_build.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_literals.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "middle/naked.hpp"
#include "middle/patch_sink.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross::mir {

namespace {

bool eligible_array_element_type(const TypePtr& type);

bool eligible_expression(const Expr& expression) {
    switch (expression.kind) {
    case Expr::Kind::VoidValue: return true;
    case Expr::Kind::Quote: return false;
    case Expr::Kind::ByteSequence: return false;
    // Semantic expansion folds every offsetof query.
    case Expr::Kind::Offsetof: return false;
    case Expr::Kind::Address:
        return expression.type && expression.rare->evaluated_address;
    case Expr::Kind::Integer:
    case Expr::Kind::Floating:
    case Expr::Kind::Name:
        return true;
    case Expr::Kind::Parenthesized:
        return expression.left && eligible_expression(*expression.left);
    case Expr::Kind::Cast:
        return expression.type && expression.left &&
               eligible_expression(*expression.left);
    case Expr::Kind::CompoundLiteral:
        return expression.type && expression.left &&
               (expression.type->kind != cross::Type::Kind::Array ||
                (expression.type->lanes != 0 && eligible_array_element_type(expression.type))) &&
               eligible_expression(*expression.left);
    case Expr::Kind::Sizeof:
    case Expr::Kind::Alignof:
        return expression.type ||
               (expression.left && eligible_expression(*expression.left));
    case Expr::Kind::Unary:
        return expression.left &&
               (expression.text == "+" || expression.text == "-" ||
                expression.text == "!" || expression.text == "~" ||
                expression.text == "*" || expression.text == "&" ||
                expression.text == "++" || expression.text == "--" ||
                expression.text == "post++" || expression.text == "post--") &&
               eligible_expression(*expression.left);
    case Expr::Kind::Binary:
        return expression.left && expression.right &&
               eligible_expression(*expression.left) && eligible_expression(*expression.right);
    case Expr::Kind::Conditional:
        return expression.left && expression.right && expression.third &&
               eligible_expression(*expression.left) &&
               eligible_expression(*expression.right) &&
               eligible_expression(*expression.third);
    case Expr::Kind::Assign:
        return expression.left && expression.right &&
               (expression.text == "=" || expression.text == "+=" ||
                expression.text == "-=" || expression.text == "*=" ||
                expression.text == "/=" || expression.text == "%=" ||
                expression.text == "<<=" || expression.text == ">>=" ||
                expression.text == "&=" || expression.text == "^=" ||
                expression.text == "|=") &&
               eligible_expression(*expression.left) &&
               eligible_expression(*expression.right);
    case Expr::Kind::Call:
        if (!expression.left || expression.left->kind != Expr::Kind::Name) {
            return expression.left && eligible_expression(*expression.left) &&
                   std::all_of(expression.arguments.begin(),
                               expression.arguments.end(),
                               [](const auto& argument) {
                                   return eligible_expression(*argument);
                               });
        }
        if (expression.left->text == "$::patch") {
            return !expression.arguments.empty() &&
                   expression.arguments.size() <= 2 &&
                   std::all_of(expression.arguments.begin(),
                               expression.arguments.end(),
                               [](const auto& argument) {
                                   return eligible_expression(*argument);
                               });
        }
        if ((expression.left->text == "$::_movabs" ||
             expression.left->text == "$::_add" ||
             expression.left->text == "$::_cmp") &&
            expression.arguments.size() == 2 &&
            expression.arguments.front()->kind == Expr::Kind::Name) {
            return eligible_expression(*expression.arguments[1]);
        }
        if (expression.left->text == "$::alignof") {
            return expression.arguments.size() == 1 &&
                   expression.arguments.front()->kind == Expr::Kind::Name;
        }
        if (expression.left->text == "$::return_address" ||
            expression.left->text == "$::stack_address") {
            return true;
        }
        if (expression.left->text == "$::expect") {
            return true;
        }
        if (expression.left->text == "$::assume") {
            return true;
        }
        if (expression.left->text == "$::unreachable" ||
            expression.left->text == "$::trap" ||
            expression.left->text == "$::variadic_start" ||
            expression.left->text == "$::variadic_next" ||
            expression.left->text == "$::variadic_copy") {
            return true;
        }
        if (floating_intrinsic(expression) != FloatingIntrinsic::None ||
            bit_intrinsic(expression) != BitIntrinsic::None ||
            memory_intrinsic(expression) != MemoryIntrinsic::None) {
            return std::all_of(expression.arguments.begin(),
                               expression.arguments.end(),
                               [](const auto& argument) {
                                   return eligible_expression(*argument);
                               });
        }
        if (atomic_intrinsic(expression.left->text)) {
            return std::all_of(expression.arguments.begin(),
                               expression.arguments.end(),
                               [](const auto& argument) {
                                   return eligible_expression(*argument);
                               });
        }
        // Target instructions are admitted here so the managed lowerer can
        // issue a precise diagnostic when a form has raw-only semantics.
        if (expression.left->text.starts_with("$::_")) {
            return std::all_of(expression.arguments.begin(),
                               expression.arguments.end(),
                               [](const auto& argument) {
                                   return eligible_expression(*argument);
                               });
        }
        return !expression.left->text.starts_with("$::") &&
               std::all_of(expression.arguments.begin(), expression.arguments.end(),
                           [](const auto& argument) {
                               return eligible_expression(*argument);
                           });
    case Expr::Kind::Character:
        return decode_character_literal(expression.text).has_value();
    case Expr::Kind::String:
        return false;
    case Expr::Kind::AggregateInitializer:
        return std::all_of(
            expression.initializer_entries.begin(),
            expression.initializer_entries.end(),
            [](const Expr::InitializerEntry& entry) {
                const auto valid_value =
                    entry.value &&
                    (entry.value->kind == Expr::Kind::String ||
                     eligible_expression(*entry.value));
                return valid_value &&
                       std::all_of(
                           entry.designators.begin(),
                           entry.designators.end(),
                           [](const Expr::InitializerDesignator& designator) {
                               return !designator.index ||
                                      eligible_expression(*designator.index);
                           });
            });
    }
    return false;
}

bool eligible_array_element_type(const TypePtr& type) {
    if (!type || type->is_atomic) return false;
    if (type->kind == cross::Type::Kind::Array) {
        return type->element &&
               eligible_array_element_type(type->element);
    }
    if (type->kind == cross::Type::Kind::Pointer) return true;
    if (type->kind == cross::Type::Kind::Record) return true;
    if (type->kind == cross::Type::Kind::Vector) {
        return !type->scalable && type->element && type->lanes != 0;
    }
    return type->kind == cross::Type::Kind::Builtin &&
           type->builtin >= BuiltinType::Bool &&
           (type->builtin <= BuiltinType::Fptr ||
            type->builtin == BuiltinType::Label);
}

bool eligible_statement(const Statement& statement) {
    switch (statement.kind) {
    case Statement::Kind::StaticAssert:
        return false; // Must be prepared and removed before runtime lowering.
    case Statement::Kind::Compound:
    case Statement::Kind::DeclarationList:
        return std::all_of(statement.statements.begin(), statement.statements.end(),
                           [](const auto& child) { return eligible_statement(*child); });
    case Statement::Kind::Empty:
        return true;
    case Statement::Kind::Declaration:
        if (!statement.declaration || !statement.declaration->type) return false;
        if (statement.declaration->type->kind ==
            cross::Type::Kind::Array) {
            const auto dynamic =
                statement.declaration->type->lanes == 0;
            return eligible_array_element_type(statement.declaration->type) &&
                   (dynamic ==
                    static_cast<bool>(
                        statement.declaration->dynamic_array_bound)) &&
                   (!dynamic || eligible_expression(
                                    *statement.declaration
                                         ->dynamic_array_bound)) &&
                   (!statement.declaration->initializer ||
                    statement.declaration->initializer->kind ==
                        Expr::Kind::String ||
                    eligible_expression(
                        *statement.declaration->initializer)) &&
                   !statement.declaration->storage_register &&
                   !statement.declaration->location_name;
        }
        return
               ((statement.declaration->type->kind == cross::Type::Kind::Builtin &&
                 statement.declaration->type->builtin >= BuiltinType::Bool &&
                 (statement.declaration->type->builtin <= BuiltinType::Fptr ||
                  statement.declaration->type->builtin == BuiltinType::Label)) ||
                statement.declaration->type->kind == cross::Type::Kind::Pointer ||
                statement.declaration->type->kind == cross::Type::Kind::Record ||
                (statement.declaration->type->kind == cross::Type::Kind::Vector &&
                 !statement.declaration->type->scalable)) &&
               (!statement.declaration->initializer ||
                eligible_expression(*statement.declaration->initializer));
    case Statement::Kind::Expression:
        return !statement.expression || eligible_expression(*statement.expression);
    case Statement::Kind::Return:
        return !statement.expression || eligible_expression(*statement.expression);
    case Statement::Kind::If:
    case Statement::Kind::Switch:
        return statement.condition && eligible_expression(*statement.condition) &&
               statement.first && eligible_statement(*statement.first) &&
               (!statement.second || eligible_statement(*statement.second));
    case Statement::Kind::While:
        return statement.condition && eligible_expression(*statement.condition) &&
               statement.first && eligible_statement(*statement.first);
    case Statement::Kind::DoWhile:
        return statement.first && eligible_statement(*statement.first) &&
               statement.condition && eligible_expression(*statement.condition);
    case Statement::Kind::For:
        return statement.first && eligible_statement(*statement.first) &&
               (!statement.condition || eligible_expression(*statement.condition)) &&
               std::all_of(statement.increments.begin(), statement.increments.end(),
                           [](const auto& increment) { return eligible_expression(*increment); }) &&
               statement.second && eligible_statement(*statement.second);
    case Statement::Kind::Break:
    case Statement::Kind::Continue:
        return true;
    case Statement::Kind::Label:
        return !statement.first || eligible_statement(*statement.first);
    case Statement::Kind::Case:
    case Statement::Kind::Default:
        return !statement.first || eligible_statement(*statement.first);
    case Statement::Kind::Goto:
        return statement.expression && eligible_expression(*statement.expression);
    }
    return false;
}

void collect_address_taken_names(const Expr& expression,
                                 NameSet& names) {
    if (expression.kind == Expr::Kind::Unary && expression.text == "&" &&
        expression.left) {
        const Expr* operand = expression.left.get();
        while (operand->kind == Expr::Kind::Parenthesized && operand->left) {
            operand = operand->left.get();
        }
        if (operand->kind == Expr::Kind::Name) names.insert(name_key(*operand));
    }
    if (expression.left) collect_address_taken_names(*expression.left, names);
    if (expression.right) collect_address_taken_names(*expression.right, names);
    if (expression.third) collect_address_taken_names(*expression.third, names);
    for (const auto& argument : expression.arguments) {
        collect_address_taken_names(*argument, names);
    }
    for (const auto& entry : expression.initializer_entries) {
        if (entry.value) collect_address_taken_names(*entry.value, names);
        for (const auto& designator : entry.designators)
            if (designator.index)
                collect_address_taken_names(*designator.index, names);
    }
}

void collect_address_taken_names(const Statement& statement,
                                 NameSet& names) {
    if (statement.declaration &&
        statement.declaration->dynamic_array_bound) {
        collect_address_taken_names(
            *statement.declaration->dynamic_array_bound, names);
    }
    if (statement.declaration && statement.declaration->initializer) {
        collect_address_taken_names(*statement.declaration->initializer,
                                    names);
    }
    if (statement.expression) {
        collect_address_taken_names(*statement.expression, names);
    }
    if (statement.condition) {
        collect_address_taken_names(*statement.condition, names);
    }
    for (const auto& increment : statement.increments)
        collect_address_taken_names(*increment, names);
    for (const auto& child : statement.statements) {
        collect_address_taken_names(*child, names);
    }
    if (statement.first) collect_address_taken_names(*statement.first, names);
    if (statement.second) collect_address_taken_names(*statement.second, names);
}

void collect_modified_names(const Expr& expression, NameSet& names,
                            const NameSet& vector_parameters, NameMap<const Expr*>& private_cursors) {
    if (control_intrinsic(expression) == ControlIntrinsic::VariadicNext && !expression.arguments.empty()) {
        const auto* cursor = expression.arguments.front().get();
        while (cursor->kind == Expr::Kind::Parenthesized) cursor = cursor->left.get();
        if (cursor->kind == Expr::Kind::Name) {
            const auto key = name_key(*cursor);
            names.insert(key);
            if (auto entry = private_cursors.find(key); entry != private_cursors.end()) {
                if (!entry->second) entry->second = &expression;
                else if (!same_type(entry->second->type, expression.type))
                    private_cursors.erase(entry);
            }
            return;
        }
    }
    // Taking, assigning, copying, restarting or passing the binding
    // requires the actual record. Only uniform direct reads can use a pointer.
    if (!private_cursors.empty() && expression.kind == Expr::Kind::Name)
        private_cursors.erase(name_key(expression));
    const bool modifying = expression.kind == Expr::Kind::Assign ||
        (expression.kind == Expr::Kind::Unary &&
         (expression.text == "++" || expression.text == "--" ||
          expression.text == "post++" || expression.text == "post--"));
    const bool addressing = expression.kind == Expr::Kind::Unary && expression.text == "&";
    if ((modifying || addressing) && expression.left) {
        const Expr* target = expression.left.get();
        while (target->kind == Expr::Kind::Parenthesized && target->left)
            target = target->left.get();
        if (modifying && target->kind == Expr::Kind::Name)
            names.insert(name_key(*target));
        if (target->kind == Expr::Kind::Binary && target->text == "index" && target->left) {
            const auto* vector = target->left.get();
            while (vector->kind == Expr::Kind::Parenthesized && vector->left)
                vector = vector->left.get();
            if (vector->kind == Expr::Kind::Name) {
                const auto name = name_key(*vector);
                if (vector_parameters.contains(name)) names.insert(name);
            }
        }
    }
    if (expression.left) collect_modified_names(*expression.left, names, vector_parameters, private_cursors);
    if (expression.right) collect_modified_names(*expression.right, names, vector_parameters, private_cursors);
    if (expression.third) collect_modified_names(*expression.third, names, vector_parameters, private_cursors);
    for (const auto& argument : expression.arguments)
        collect_modified_names(*argument, names, vector_parameters, private_cursors);
    for (const auto& entry : expression.initializer_entries) {
        if (entry.value) collect_modified_names(*entry.value, names, vector_parameters, private_cursors);
        for (const auto& designator : entry.designators)
            if (designator.index)
                collect_modified_names(*designator.index, names, vector_parameters, private_cursors);
    }
}

void collect_modified_names(const Statement& statement, NameSet& names,
                            const NameSet& vector_parameters, NameMap<const Expr*>& private_cursors) {
    const auto collect = [&](const auto& node) {
        if (node) collect_modified_names(*node, names, vector_parameters, private_cursors);
    };
    if (statement.declaration) {
        collect(statement.declaration->dynamic_array_bound);
        collect(statement.declaration->initializer);
    }
    collect(statement.expression);
    collect(statement.condition);
    for (const auto& increment : statement.increments) collect(increment);
    for (const auto& child : statement.statements) collect(child);
    collect(statement.first);
    collect(statement.second);
}

void collect_local_names(const Statement& statement, NameSet& names) {
    if (statement.declaration)
        names.insert(name_key(*statement.declaration));
    for (const auto& child : statement.statements)
        collect_local_names(*child, names);
    if (statement.first) collect_local_names(*statement.first, names);
    if (statement.second) collect_local_names(*statement.second, names);
}

bool contains_dynamic_array(const Statement& statement) {
    if (statement.declaration &&
        statement.declaration->dynamic_array_bound) {
        return true;
    }
    for (const auto& child : statement.statements) {
        if (contains_dynamic_array(*child)) return true;
    }
    return (statement.first && contains_dynamic_array(*statement.first)) ||
           (statement.second && contains_dynamic_array(*statement.second));
}

} // namespace

bool supported_call_type(const hir::Module& module, hir::TypeId type,
                         CallTypeUse use) {
    const auto& value = module.type(type);
    // A result is a transported value, not a callee parameter cell. Its
    // top-level cv qualifiers need neither mutable nor volatile storage.
    // Keep the original qualified type and all nested/pointee qualifiers.
    // A volatile parameter is a volatile callee cell.
    const bool allow_const = use == CallTypeUse::Result || use == CallTypeUse::Input;
    const bool allow_volatile = use != CallTypeUse::Variadic;
    const bool cv_supported = (!value.is_const || allow_const) &&
                              (!value.is_volatile || allow_volatile);
    if (value.kind == hir::Type::Kind::Pointer)
        return value.is_atomic || !value.is_volatile || allow_volatile;
    if (value.kind == hir::Type::Kind::Vector)
        return cv_supported && !value.is_atomic && !value.scalable &&
               value.element && type_bits(module, type) != 0;
    if (value.kind == hir::Type::Kind::Record)
        return cv_supported && record_value_type(module, type);
    return value.kind == hir::Type::Kind::Builtin &&
           (value.is_atomic || cv_supported) &&
           ((use == CallTypeUse::Result && value.builtin == BuiltinType::Void) ||
            integer_type(module, type) || floating_type(module, type) ||
            label_type(module, type));
}

namespace {

bool eligible_function(const hir::Module& module, const hir::Function& function,
                       const TargetInfo& target) {
    if (!function.definition) return false;
    const auto* abi = find_abi(target, function.abi);
    if (!abi || (!abi->function_selectable && abi->interrupt.empty() && abi->id != module.default_abi) ||
        (function.variadic && !abi->variadic_supported)) return false;
    if (!supported_call_type(module, function.result_type, CallTypeUse::Result)) return false;
    for (const auto& parameter : function.parameters) {
        if (!supported_call_type(module, parameter.type,
                parameter.mode == ParameterMode::In ? CallTypeUse::Input : CallTypeUse::Output))
            return false;
    }
    for (const auto& attribute : function.definition->attributes) {
        if (attribute.name != "abi" && attribute.name != "aligned" &&
            attribute.name != "link_name" &&
            attribute.name != "section" &&
            attribute.name != "raw_inline" &&
            attribute.name != "target" &&
            attribute.name != "always_inline" &&
            attribute.name != "cold" &&
            attribute.name != "hot" &&
            attribute.name != "used" &&
            attribute.name != "retain" &&
            attribute.name != "export" &&
            attribute.name != "weak" &&
            attribute.name != "visibility" &&
            attribute.name != "alias" &&
            attribute.name != "weakref" &&
            attribute.name != "no_stack_protector" &&
            attribute.name != "no_sanitize" &&
            attribute.name != "unique_address" &&
            attribute.name != "noinline" &&
            attribute.name != "noreturn" &&
            attribute.name != "returns_twice" &&
            attribute.name != "interrupt" &&
            attribute.name != "variadic" &&
            attribute.name != "stack_cleanup" &&
            attribute.name != "clobber" &&
            attribute.name != "naked" &&
            attribute.name != "maybe_unused" &&
            attribute.name != "check" &&
            attribute.name != "effects" &&
            attribute.name != "expand" &&
            attribute.name != "fp_exceptions") {
            return false;
        }
    }
    return function.definition->body &&
           eligible_statement(*function.definition->body);
}

} // namespace

ManagedModule ManagedLowerer::run(const BodyRelease& release) {
    const auto publish = [&](hir::Function& function, std::optional<ManagedFunction> lowered) {
        if (!lowered) return;
        // A group holds every body through lowering. Release the
        // unused tail of its largest array before publishing it.
        if (release) lowered->values.shrink_to_fit();
        result_.definitions.insert(function.id.value);
        result_.functions.push_back(std::move(*lowered));
        function.ownership = hir::BodyOwnership::ManagedMir;
    };
    const auto lower = [&](hir::Function& function) {
        auto body = lower_if_eligible(function);
        if (body && release) release(function);
        publish(function, std::move(body));
    };
    if (options_.jobs == 1) {
        for (auto& function : hir_.functions)
            if (function.ownership == hir::BodyOwnership::ManagedAst) lower(function);
        return std::move(result_);
    }
    std::vector<hir::Function*> bodies;
    for (auto& function : hir_.functions)
        if (function.ownership == hir::BodyOwnership::ManagedAst)
            bodies.push_back(&function);
    const auto workers = worker_count(bodies.size(), options_.jobs);
    if (workers < 2) {
        for (auto* function : bodies) lower(*function);
        return std::move(result_);
    }
    if (!hir_.alias_cache_mutex)
        hir_.alias_cache_mutex = std::make_shared<std::recursive_mutex>();
    hir_.index_names();
    struct PendingBody {
        std::optional<ManagedFunction> body;
        DiagnosticBuffer messages;
        bool retry{};
    };
    for (std::size_t first = 0; first < bodies.size();) {
        const auto count = std::min(8 * workers, bodies.size() - first);
        std::vector<PendingBody> pending(count);
        {
            const hir::Module::ExistingTypes types(hir_);
            run_jobs(count, options_.jobs, [&](std::size_t offset) {
                auto& result = pending[offset];
                Diagnostics messages(diagnostics_, result.messages);
                try {
                    result.body = ManagedLowerer(hir_, subtarget_, options_, messages, abi_endpoints_, true)
                        .lower_if_eligible(*bodies[first + offset]);
                    if (result.body && release) release(*bodies[first + offset]);
                } catch (const hir::Module::NewType&) {
                    result.retry = true;
                } catch (const OrderedChange&) {
                    result.retry = true;
                }
            });
        }
        for (std::size_t offset = 0; offset < count; ++offset) {
            auto& function = *bodies[first + offset];
            auto& result = pending[offset];
            if (result.retry) lower(function);
            else {
                result.messages.replay(diagnostics_);
                publish(function, std::move(result.body));
            }
        }
        if (release && first % 1024 + count >= 1024) release_unused_memory();
        first += count;
    }
    return std::move(result_);
}

std::optional<ManagedFunction> ManagedLowerer::lower_if_eligible(const hir::Function& function) {
    if (!check_record_transfer(function.result_type, function.location) ||
        !std::ranges::all_of(function.parameters, [&](const auto& parameter) {
            return check_record_transfer(parameter.type, parameter.location);
        }) ||
        !eligible_function(hir_, function, target_)) return std::nullopt;
    return lower_function(function);
}

bool ManagedLowerer::check_record_transfer(hir::TypeId type, SourceLocation location) const {
    const auto& item = hir_.type(type);
    if (item.kind != hir::Type::Kind::Record || !item.record) return true;
    const auto limit = target_.record_transfer_limit_bytes;
    const auto size = hir_.record(*item.record).size;
    if (size <= limit) return true;
    diagnostics_.error(location, "record transfer of " + std::to_string(size) +
        " bytes exceeds the " + std::to_string(limit) + "-byte limit for " +
        std::string(target_.architecture));
    return false;
}

void ManagedLowerer::collect_control_points(
    const Statement& statement, hir::FunctionId function,
    std::size_t scope_depth,
    std::vector<ActiveDynamicArray>& dynamic_arrays,
    std::size_t& top, std::size_t scope) {
    if (statement.kind == Statement::Kind::Label) {
        if (const auto* label =
                hir_.label(function, statement)) {
            label_control_points_.emplace(
                label->id.value,
                ControlPoint{scope_depth, dynamic_arrays, scope, top});
        }
    } else if (statement.kind == Statement::Kind::Goto ||
               statement.kind == Statement::Kind::Switch ||
               statement.kind == Statement::Kind::Case ||
               statement.kind == Statement::Kind::Default) {
        statement_control_points_.emplace(
            &statement, ControlPoint{scope_depth, dynamic_arrays, scope, top});
        if (statement.kind == Statement::Kind::Goto) {
            const auto* label = statement.expression &&
                    statement.expression->kind == Expr::Kind::Name &&
                    statement.expression->text.find("::") == std::string::npos
                ? hir_.label(function, *statement.expression) : nullptr;
            gotos_.push_back({label ? std::optional{label->id} : std::nullopt, &statement});
        } else if (statement.kind != Statement::Kind::Switch && !switches_.empty()) {
            // A case label enters its switch's body past what precedes it there.
            const auto owner = switches_.back();
            bypass(top, scope_nodes_[owner].parent, owner);
        }
    }
    const auto node = scope_nodes_.size();
    scope_nodes_.push_back({top, &statement, scope});
    top = node;
    if (statement.kind == Statement::Kind::Switch) switches_.push_back(node);
    if (statement.kind == Statement::Kind::DeclarationList) {
        for (const auto& child : statement.statements)
            collect_control_points(*child, function, scope_depth, dynamic_arrays, top, scope);
    } else if (statement.kind == Statement::Kind::Compound) {
        const auto retained = dynamic_arrays.size();
        for (const auto& child : statement.statements) {
            collect_control_points(*child, function, scope_depth + 1,
                                   dynamic_arrays, top, node);
        }
        dynamic_arrays.resize(retained);
    } else if (statement.kind == Statement::Kind::For) {
        const auto retained = dynamic_arrays.size();
        if (statement.first) {
            collect_control_points(*statement.first, function,
                                   scope_depth + 1, dynamic_arrays, top, node);
        }
        if (statement.second) {
            collect_control_points(*statement.second, function,
                                   scope_depth + 1, dynamic_arrays, top, node);
        }
        dynamic_arrays.resize(retained);
    } else {
        if (statement.declaration &&
            statement.declaration->dynamic_array_bound) {
            dynamic_arrays.push_back({&statement, scope_depth});
        }
        if (statement.first) {
            collect_control_points(*statement.first, function, scope_depth,
                                   dynamic_arrays, top, scope);
        }
        if (statement.second) {
            collect_control_points(*statement.second, function, scope_depth,
                                   dynamic_arrays, top, scope);
        }
    }
    if (statement.kind == Statement::Kind::Switch) switches_.pop_back();
    // What runs inside the statement precedes nothing after it.
    top = node;
}

// A jump from where node `source` runs to where node `target` runs
// bypasses the statements that run only before the target: those up
// from the target to the nodes' common ancestor, except `owner`, whose
// own expressions the jump follows (a switch's selector). A node that a
// bypass with the same key marked has its ancestors up to there marked
// already. A case label's climb, which skips its switch, keys its marks
// apart from those of a goto from the same node.
void ManagedLowerer::bypass(std::size_t target, std::size_t source, std::size_t owner) {
    const auto from = owner != 0 ? std::numeric_limits<std::size_t>::max() - owner : source;
    while (target != source) {
        if (target < source) {
            source = scope_nodes_[source].parent;
            continue;
        }
        auto& node = scope_nodes_[target];
        if (node.marked_from == from) break;
        node.marked_from = from;
        if (target != owner) bypassed_statements_.insert(node.statement);
        target = node.parent;
    }
}

// The statements that direct and computed gotos bypass, which the case
// labels of switches added during collection.
void ManagedLowerer::bypass_gotos(const hir::Function& function) {
    for (const auto& [target, statement] : gotos_) {
        const auto& source = statement_control_points_.at(statement);
        if (target) {
            if (const auto point = label_control_points_.find(target->value);
                point != label_control_points_.end()) {
                const auto& to = point->second;
                bypass(to.top, source.top);
                if (source.dynamic_arrays.size() > to.dynamic_arrays.size()) {
                    const auto& first = source.dynamic_arrays[to.dynamic_arrays.size()];
                    if (first.scope_depth <= retained_scopes(source, to))
                        dynamic_marks_.try_emplace(first.declaration);
                }
            }
            continue;
        }
        for (const auto id : function.labels) {
            const auto point = label_control_points_.find(id.value);
            if (computed_goto_target(hir_.labels[id.value]) &&
                point != label_control_points_.end()) {
                bypass(point->second.top, source.top);
            }
        }
    }
}

// Registers `slot` with the innermost scope, whose exit ends it. The
// object of a statement that a jump into the scope bypasses keeps its
// own storage (bypass_scope_).
void ManagedLowerer::add_scope_slot(SlotId slot) {
    scopes_.back().slots.push_back(slot);
    if (bypass_scope_ && scopes_.size() - 1 <= *bypass_scope_)
        current_.slots[slot.value].distinct = true;
}

// Scopes shared by both ends of an edge. Siblings at the same
// nesting depth do not share their objects or dynamic stack marks.
std::size_t ManagedLowerer::retained_scopes(const ControlPoint& from, const ControlPoint& to) const {
    auto left = from.scope, right = to.scope;
    auto depth = from.scope_depth;
    while (left != right) {
        if (left > right) {
            left = scope_nodes_[left].scope;
            --depth;
        } else {
            right = scope_nodes_[right].scope;
        }
    }
    return depth;
}

// `[[musttail]] return callee(arguments);` in a naked body jumps to a
// directly named callee. Each argument must name the bound register or
// the parameter that already holds the callee's parameter, and a result
// must stay where the caller returns its own.
void ManagedLowerer::lower_naked_return(const Statement& statement) {
    const bool musttail = std::ranges::any_of(
        statement.attributes, [](const Attribute& attribute) { return attribute.name == "musttail"; });
    const auto* call = musttail ? returned_call(statement) : nullptr;
    if (!call) {
        diagnostics_.error(statement.location,
                           "ordinary return is not permitted in a naked function; "
                           "use an explicit target control-transfer built-in");
        failed_ = true;
        return;
    }
    const auto refuse = [&](SourceLocation location, const std::string& reason) {
        diagnostics_.error(location, "musttail in a naked function " + reason);
        failed_ = true;
    };
    const auto* callee = call->left && call->left->kind == Expr::Kind::Name &&
                                 !find_local(name_key(*call->left))
                             ? resolve_function(*call->left) : nullptr;
    if (!callee) return refuse(call->location, "requires a directly named callee");
    const auto lookup = [&](const NameKey& name) -> std::optional<NakedBinding> {
        const auto* binding = find_local(name);
        if (!binding) return std::nullopt;
        return NakedBinding{current_.slots[binding->slot.value].physical_location,
                            naked_mode(hir_, binding->type)};
    };
    if (!check_naked_tail(hir_, current_.processor(subtarget_), diagnostics_, hir_.function(current_.source), naked_endpoints_,
                          *callee, endpoint_registers(*callee), *call, lookup)) {
        failed_ = true;
        return;
    }
    const auto address = function_address(*callee, call->location);
    if (!address) {
        failed_ = true;
        return;
    }
    terminate(TerminatorKind::IndirectBranch, statement.location, address, {}, true);
}

EndpointRegisters ManagedLowerer::endpoint_registers(const hir::Function& function) const {
    return naked_endpoints(function, abi_endpoints_ ? abi_endpoints_(function)
                                                   : EndpointRegisters(function.parameters.size() + 1));
}

// Binds a naked parameter to the register its location names; the
// parameter is that register for the whole body. A record, or a value
// that the register holds only in a wider mode, has no name in the body.
void ManagedLowerer::bind_hard_register(const std::string& name, SourceLocation location,
                        hir::TypeId type, std::string_view register_name,
                        const NameKey& key, std::uint32_t index) {
    if (!naked_register_holds(hir_, target_, register_name, type, false)) {
        diagnostics_.error(location,
                           "naked parameter '" + name +
                               "' must name one target register that "
                               "carries its type");
        failed_ = true;
        return;
    }
    if (!naked_register_holds(hir_, target_, register_name, type, true)) return;
    const SlotId slot{static_cast<std::uint32_t>(current_.slots.size())};
    current_.slots.push_back({slot, location, type,
                              "$param." + std::to_string(index),
                              std::string(register_name), false, false,
                              false, 1, index});
    const LocalBinding binding{slot, type, std::nullopt, std::nullopt};
    scopes_.back().bindings.emplace(key, binding);
    add_scope_slot(slot);
}

std::optional<ManagedFunction> ManagedLowerer::lower_function(const hir::Function& function) {
    failed_ = false;
    // A naked body is the programmer's exact code: no instrumentation.
    const bool checked = !function.naked && std::ranges::find(function.no_sanitize, "bounds") == function.no_sanitize.end();
    bounds_checks_ = checked && options_.bounds_trap;
    object_checks_ = checked && options_.object_bounds_trap;
    dynamic_counts_.clear();
    dynamic_marks_.clear();
    current_patch_sinks_.clear();
    current_patch_origins_.clear();
    parameter_values_.clear();
    label_blocks_.clear();
    label_control_points_.clear();
    statement_control_points_.clear();
    bypassed_statements_.clear();
    scope_nodes_.assign(1, {});
    gotos_.clear();
    bypass_scope_.reset();
    case_blocks_.clear();
    path_hints_.clear();
    scopes_.clear();
    loops_.clear();
    copy_outs_.clear();
    variadic_records_.clear();
    variadic_copies_.clear();
    current_ = {};
    current_.source = function.id;
    current_.target_override = function.target_override;
    address_taken_names_.clear();
    collect_address_taken_names(*function.definition->body,
                                address_taken_names_);
    modified_names_.clear();
    NameSet vector_parameters;
    for (const auto& parameter : function.parameters) {
        if (vector_type(hir_, parameter.type)) vector_parameters.insert(name_key(parameter));
    }
    NameMap<const Expr*> private_cursors;
    if (options_.tree_sra) {
        for (const auto& state : function.variadic_bindings)
            if (!state.fields.empty()) private_cursors.emplace(name_key(state), nullptr);
    }
    collect_modified_names(*function.definition->body, modified_names_, vector_parameters, private_cursors);
    variadic_ranges_.clear();
    local_names_.clear();
    for (const auto& parameter : function.parameters)
        local_names_.insert(name_key(parameter));
    collect_local_names(*function.definition->body, local_names_);
    collect_copyout_names(*function.definition->body);
    current_.location = function.location;
    current_.result_type = hir_.unqualified(function.result_type);
    naked_ = function.naked;
    naked_endpoints_.clear();
    if (naked_) naked_endpoints_ = endpoint_registers(function);
    has_dynamic_arrays_ =
        contains_dynamic_array(*function.definition->body);
    std::vector<ActiveDynamicArray> dynamic_arrays;
    std::size_t top = 0;
    collect_control_points(*function.definition->body, function.id, 1,
                           dynamic_arrays, top);
    bypass_gotos(function);
    current_.entry = new_block(function.location, true);
    for (const auto label_id : function.labels) {
        const auto& label = hir_.labels.at(label_id.value);
        const auto target = new_block(label.location);
        label_blocks_.emplace(label_id.value, target);
        current_.labels.push_back({label_id, target, naked_});
    }
    enter(current_.entry);
    scopes_.emplace_back();
    // Without a manual interface an `out`/`inout` parameter is its
    // transport pointer, and its cell copies in and out through it.
    const bool pointer_transport = !hir::manual_interface(function);
    for (std::uint32_t index = 0; index < function.parameters.size(); ++index) {
        const auto& parameter = function.parameters[index];
        if (naked_) {
            // A naked parameter is the register that holds it. One that
            // its ABI places otherwise has no name in the body.
            if (naked_endpoints_[index])
                bind_hard_register(parameter.name, parameter.location,
                                   parameter.type, *naked_endpoints_[index],
                                   name_key(parameter), index);
            continue;
        }
        const bool transport =
            pointer_transport && parameter.mode != ParameterMode::In;
        const auto value = add_value(
            ValueKind::Parameter,
            transport ? hir_.pointer_to(parameter.type) : parameter.type,
            parameter.location);
        current_.values[value.value].parameter_index = index;
        current_.parameters.push_back(value);
        // An atomic- or volatile-qualified parameter is still transported
        // by value, but source semantics require a distinct callee cell
        // of that qualification. An unmodified scalar `in` parameter may
        // stay in SSA. Written parameters and record designators need a
        // distinct callee cell.
        if (parameter.mode == ParameterMode::In &&
            (!parameter.physical_location ||
             *parameter.physical_location == "auto") &&
            !address_taken_names_.contains(name_key(parameter)) &&
            !modified_names_.contains(name_key(parameter)) &&
            !hir_.type(parameter.type).is_atomic &&
            !hir_.type(parameter.type).is_volatile &&
            !record_value_type(hir_, parameter.type)) {
            if (!parameter_values_.emplace(
                    name_key(parameter), value).second) {
                failed_ = true;
            }
            continue;
        }
        const SlotId slot{
            static_cast<std::uint32_t>(current_.slots.size())};
        const auto cell_type = parameter.type;
        current_.slots.push_back(
            {slot, parameter.location, cell_type,
             "$param." + std::to_string(index), std::nullopt,
             hir_.type(cell_type).is_volatile,
             address_taken_names_.contains(name_key(parameter)),
             parameter.mode != ParameterMode::In && !transport, 1,
             index});
        const LocalBinding binding{slot, cell_type, std::nullopt,
                                   std::nullopt};
        if (!scopes_.back().bindings.emplace(name_key(parameter), binding).second) {
            failed_ = true;
        }
        add_scope_slot(slot);
        (void)lifetime(ValueKind::LifetimeStart, slot,
                       parameter.location);
        if (transport) {
            copy_outs_.push_back({binding, value});
            if (parameter.mode == ParameterMode::InOut) {
                require_output_channel(value, parameter.location);
                const auto incoming =
                    load_pointer(value, parameter.location);
                if (!incoming) failed_ = true;
                else (void)store_slot(binding, *incoming, parameter.location);
            }
        } else if (parameter.mode != ParameterMode::Out) {
            (void)store_slot(binding, value, parameter.location);
        }
    }
    for (std::uint32_t index = 0;
         index < function.variadic_bindings.size(); ++index) {
        const auto& state = function.variadic_bindings[index];
        const auto* abi = find_abi(target_, function.abi);
        const auto* state_model =
            abi && state.state.valid() &&
                    state.state.value < abi->variadic_states.size()
                ? &abi->variadic_states[state.state.value]
                : nullptr;
        const auto reads = private_cursors.find(name_key(state));
        const auto range = reads != private_cursors.end() && reads->second && abi && state_model
            ? variadic_range(*abi, *state_model, state, *reads->second) : std::nullopt;
        variadic_ranges_.push_back(range);
        const auto record = state.fields.empty() || range
            ? std::nullopt
            : std::optional(variadic_record(state, state_model));
        variadic_records_.push_back(record);
        const auto value = range ? range->first : variadic_value(state, record, state.location);
        const SlotId slot{
            static_cast<std::uint32_t>(current_.slots.size())};
        current_.slots.push_back(
            {slot, state.location, state.type,
             "$variadic." +
                 (state_model ? state_model->canonical_name
                              : std::to_string(state.state.value)),
             std::nullopt, false,
             address_taken_names_.contains(name_key(state)), false, 1,
             std::nullopt});
        current_.slots.back().variadic_binding = index;
        const LocalBinding binding{slot, state.type, std::nullopt,
                                   std::nullopt};
        if (!scopes_.back().bindings.emplace(
                name_key(state), binding).second) {
            diagnostics_.error(
                state.location,
                "variadic state binding '" + state.name +
                    "' conflicts with another local name");
            failed_ = true;
            continue;
        }
        add_scope_slot(slot);
        (void)lifetime(ValueKind::LifetimeStart, slot,
                       state.location);
        (void)store_slot(binding, value, state.location);
    }
    lower_statement(*function.definition->body);
    if (current_block_ && naked_ && !failed_) {
        diagnostics_.error(function.location,
                           "reachable end of naked function requires an "
                           "explicit target control transfer");
        failed_ = true;
    }
    if (current_block_) {
        if (void_type(hir_, function.result_type) &&
            !function.noreturn()) {
            copy_out_parameters(function.location);
            terminate(TerminatorKind::Return, function.location, std::nullopt, {});
        } else {
            terminate_no_return(function.location);
        }
    }
    if (failed_) {
        current_patch_sinks_.clear();
        return std::nullopt;
    }
    apply_path_hints(current_, path_hints_, diagnostics_);
    prune_unreachable_blocks(current_);
    if (function.effects) check_effects(function);
    for (const auto& sink : current_patch_sinks_) {
        patch_sinks_.insert(sink);
        result_.object_definitions.insert(sink.first);
    }
    current_patch_sinks_.clear();
    return std::move(current_);
}

void ManagedLowerer::check_effects(const hir::Function& function) {
    const auto& effects = *function.effects;
    const auto report = [&](SourceLocation at, std::string_view operation) {
        diagnostics_.error(at, std::string(operation) + " contradicts declared effects of '" +
                               function.source_name + "'");
    };
    // Prove origins on a copy. A parameter can be reassigned and an
    // unreachable operation cannot contradict a contract, even at -O0.
    auto body = current_;
    for (auto& value : current_.values)
        if (value.kind == ValueKind::ConstantInteger) value.object.reset();
    promote_scalar_slots(body, hir_);
    fold_constants(body, hir_, options_.floating_environment, current_.processor(subtarget_).nan_encoding());
    fold_constant_branches(body);
    const AccessAnalysis analysis(body, hir_, target_);
    enum class Storage { Frame, Transport, Argument, Constant, LocalStatic, Named, Unknown };
    struct Location {
        Storage storage;
        const hir::Object* object{};
    };
    const auto named = [&](hir::ObjectId id) -> Location {
        const auto& object = hir_.object(id);
        const auto* target = &object;
        if (object.alias_target) {
            const auto it = std::ranges::find(hir_.objects, *object.alias_target,
                                              &hir::Object::link_symbol);
            if (it == hir_.objects.end()) return {Storage::Named, &object};
            target = &*it;
        }
        if (target->definition) {
            // Array qualifiers can reside on the element type.
            const auto* type = &hir_.type(target->type);
            bool constant = target->literal;
            for (;;) {
                if (type->is_volatile) return {Storage::Named, &object};
                constant |= type->is_const;
                if (type->kind != hir::Type::Kind::Array || !type->element) break;
                type = &hir_.type(*type->element);
            }
            if (constant) return {Storage::Constant, &object};
            if (target->function_local_static()) return {Storage::LocalStatic, &object};
        }
        return {Storage::Named, &object};
    };
    const auto locate = [&](ValueId address) -> Location {
        using B = MemoryAddress::Base;
        for (;;) {
            const auto base = analysis.decompose(address);
            const auto [kind, id] = base.origin.value_or(std::pair{base.base, base.id});
            if (kind == B::Slot) return {Storage::Frame};
            if (kind == B::Object) return named(hir::ObjectId{id});
            const auto& root = body.values[id];
            if (root.kind == ValueKind::GlobalAddress ||
                (root.kind == ValueKind::ConstantInteger && root.object))
                return named(*root.object);
            if (root.kind == ValueKind::Parameter) {
                if (!base.incoming) return {Storage::Frame};
                // Copying out a parameter is exempt, but can publish an address.
                const auto mode = function.parameters[root.parameter_index].mode;
                return {mode == ParameterMode::In ? Storage::Argument : Storage::Transport};
            }
            // A second variable index loses the offset, but not the base.
            if (root.kind != ValueKind::IndexedAddress) return {Storage::Unknown};
            address = root.operands.front();
        }
    };
    const auto name = [](const hir::Object& object) {
        const auto& text = object.source_name;
        return object.function_local_static() ? text.substr(text.find_last_of(':') + 1) : text;
    };
    // Only a static kept under the inaccessible permission must stay private.
    std::vector<const hir::Object*> kept;
    std::vector<std::pair<SourceLocation, const hir::Object*>> escapes;
    const auto check = [&](SourceLocation at, Location location, bool write) {
        const auto allowed = write ? effects.writes : effects.reads;
        if (!write && effects.reads_any) return;
        switch (location.storage) {
        case Storage::Frame:
        case Storage::Transport:
        case Storage::Unknown: return;
        case Storage::Constant:
            if (!write) return;
            break;
        case Storage::Argument:
            if (allowed.arguments) return;
            break;
        case Storage::LocalStatic:
            if (allowed.inaccessible) {
                kept.push_back(location.object);
                return;
            }
            break;
        case Storage::Named: break;
        }
        std::string operation = write ? "memory write" : "memory read";
        if (location.object && !location.object->literal) {
            operation += write ? " to '" : " from '";
            operation += name(*location.object) + "'";
        }
        report(at, operation);
    };
    const auto escape = [&](SourceLocation at, ValueId value) {
        const auto& source = body.values[value.value];
        if (source.kind == ValueKind::Cast && source.cast == CastOperation::Reinterpret)
            value = source.operands.front();
        if (hir_.type(body.values[value.value].type).kind != hir::Type::Kind::Pointer) return;
        const auto location = locate(value);
        if (location.storage == Storage::LocalStatic) escapes.emplace_back(at, location.object);
    };
    if (std::ranges::none_of(body.blocks, [](const ManagedBlock& block) {
            return block.terminator.kind == TerminatorKind::Return;
        })) {
        report(function.location, "no normal return");
        return;
    }
    for (const auto& block : body.blocks) {
        if (block.terminator.kind == TerminatorKind::Trap)
            report(block.terminator.location, "trap");
        if (block.terminator.kind == TerminatorKind::Return && block.terminator.value)
            escape(block.terminator.location, *block.terminator.value);
        for (const auto id : block.values) {
            const auto& op = body.values[id.value];
            if (op.is_volatile_access || op.kind == ValueKind::Atomic) {
                report(op.location, "volatile or atomic access");
            } else if (op.kind == ValueKind::GlobalStore || op.kind == ValueKind::PointerStore) {
                const auto dest = op.object ? named(*op.object) : locate(op.operands.front());
                check(op.location, dest, true);
                if (dest.storage != Storage::Frame && dest.storage != Storage::Unknown)
                    escape(op.location, op.operands.back());
            } else if (op.kind == ValueKind::GlobalLoad || op.kind == ValueKind::PointerLoad ||
                       op.kind == ValueKind::IndexedLoad) {
                check(op.location, op.object ? named(*op.object) : locate(op.operands.front()), false);
            } else if (op.kind == ValueKind::Call && op.callee && hir_.function(*op.callee).noreturn()) {
                report(op.location, "nonreturning call");
            } else if (op.kind == ValueKind::Intrinsic &&
                       (op.intrinsic == IntrinsicOperation::Memcpy ||
                        op.intrinsic == IntrinsicOperation::Memmove ||
                        op.intrinsic == IntrinsicOperation::Memset)) {
                check(op.location, locate(op.operands.front()), true);
                if (op.intrinsic != IntrinsicOperation::Memset)
                    check(op.location, locate(op.operands[1]), false);
            }
        }
    }
    for (const auto& [at, object] : escapes)
        if (std::ranges::find(kept, object) != kept.end())
            report(at, "escape of address of '" + name(*object) + "'");
}

BlockId ManagedLowerer::new_block(SourceLocation location, bool entry) {
    const BlockId id{static_cast<std::uint32_t>(current_.blocks.size())};
    const EffectId effect{static_cast<std::uint32_t>(current_.effects.size())};
    ManagedEffect effect_value;
    effect_value.id = effect;
    effect_value.location = location;
    effect_value.kind = entry ? EffectKind::Entry : EffectKind::Phi;
    current_.effects.push_back(std::move(effect_value));
    ManagedBlock block;
    block.id = id;
    block.location = location;
    block.effect = effect;
    current_.blocks.push_back(std::move(block));
    return id;
}

void ManagedLowerer::enter(BlockId id) {
    current_block_ = id;
    current_effect_ = block(id).effect;
}

ValueId ManagedLowerer::add_value(ValueKind kind, hir::TypeId type, SourceLocation location) {
    if (!current_block_) {
        failed_ = true;
        return {};
    }
    const ValueId id{static_cast<std::uint32_t>(current_.values.size())};
    ManagedValue value;
    value.id = id;
    value.location = location;
    value.type = type;
    value.kind = kind;
    current_.values.push_back(std::move(value));
    // An earlier parameter's checked copy-in can split the entry block.
    block(kind == ValueKind::Parameter ? current_.entry : *current_block_).values.push_back(id);
    return id;
}

ValueId ManagedLowerer::add_effectful(ValueKind kind, hir::TypeId type,
                      SourceLocation location) {
    if (!current_effect_) {
        failed_ = true;
        return {};
    }
    const auto value = add_value(kind, type, location);
    const auto output = EffectId{static_cast<std::uint32_t>(current_.effects.size())};
    ManagedEffect effect;
    effect.id = output;
    effect.location = location;
    effect.kind = EffectKind::Operation;
    effect.input = *current_effect_;
    effect.operation = value;
    current_.effects.push_back(std::move(effect));
    auto& operation = current_.values[value.value];
    operation.effect_input = current_effect_;
    operation.effect_output = output;
    current_effect_ = output;
    return value;
}

// An entry has nowhere to return to, even if an external function
// violates its noreturn contract.
void ManagedLowerer::terminate_no_return(SourceLocation location) {
    const auto& function = hir_.function(current_.source);
    if (find_abi(target_, function.abi)->no_caller) {
        const auto trap = add_effectful(ValueKind::Intrinsic, *hir_.builtin(BuiltinType::Void), location);
        current_.values[trap.value].intrinsic = IntrinsicOperation::Trap;
        terminate(TerminatorKind::Trap, location, std::nullopt, {});
    } else {
        terminate(TerminatorKind::Unreachable, location, std::nullopt, {});
    }
}

void ManagedLowerer::terminate(TerminatorKind kind, SourceLocation location,
               std::optional<ValueId> value, std::vector<BlockId> successors,
               bool naked_must_tail) {
    if (!current_block_) {
        failed_ = true;
        return;
    }
    if (!current_effect_) {
        failed_ = true;
        return;
    }
    auto& current = block(*current_block_);
    current.terminator = {kind, location, value, successors, *current_effect_};
    current.terminator.naked_must_tail = naked_must_tail;
    for (const auto successor : successors) {
        auto& predecessors = block(successor).predecessors;
        if (std::find(predecessors.begin(), predecessors.end(), current.id) ==
            predecessors.end()) predecessors.push_back(current.id);
        current_.effects[block(successor).effect.value].incoming.push_back(
            {current.id, *current_effect_});
    }
    current_block_.reset();
    current_effect_.reset();
}

std::optional<NameKey> ManagedLowerer::local_name(const Expr& expression) const {
    if (expression.kind == Expr::Kind::Name) return name_key(expression);
    if (expression.kind == Expr::Kind::Parenthesized && expression.left) {
        return local_name(*expression.left);
    }
    return std::nullopt;
}

// A naked parameter that no register of its type holds has no name in
// the body; register bindings reach its value.
bool ManagedLowerer::unbound_naked_parameter(const Expr& expression) {
    if (!naked_ || find_local(name_key(expression))) return false;
    const auto& function = hir_.function(current_.source);
    for (std::size_t index = 0; index < function.parameters.size(); ++index) {
        const auto& parameter = function.parameters[index];
        if (name_key(parameter) != name_key(expression)) continue;
        const bool stack = naked_parameter_on_stack(hir_, current_.processor(subtarget_), function, index);
        diagnostics_.error(expression.location, "naked parameter '" + parameter.name +
            (stack ? "' is passed on the stack and has no register binding"
                   : "' is in no register of its type; read it through a register binding"));
        failed_ = true;
        return true;
    }
    return false;
}

const ManagedLowerer::LocalBinding* ManagedLowerer::find_local(const NameKey& name) const {
    for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
        const auto found = scope->bindings.find(name);
        if (found != scope->bindings.end()) return &found->second;
    }
    return nullptr;
}

bool ManagedLowerer::global_scalar(const hir::Object& object) const {
    return managed_value_type(hir_, object.type);
}

bool ManagedLowerer::global_object(const hir::Object& object) const {
    const auto& type = hir_.type(object.type);
    return managed_object_type(hir_, object.type) ||
        (type.kind == hir::Type::Kind::Record && type.record &&
         !hir_.record(*type.record).complete);
}

const hir::Function* ManagedLowerer::exact_function(std::string_view name,
                                    bool local_static) const {
    const auto& caller = hir_.function(current_.source);
    const hir::Function* result = nullptr;
    for (const auto id : hir_.functions_named(name)) {
        const auto& candidate = hir_.functions[id];
        const bool is_local_static = candidate.linkage == Linkage::Static &&
                                     candidate.source_unit == caller.source_unit;
        if (local_static != is_local_static) continue;
        if (!local_static && candidate.linkage == Linkage::Static) continue;
        if (result) return nullptr;
        result = &candidate;
    }
    return result;
}

std::pair<const hir::Function*, const hir::Object*> ManagedLowerer::resolve_value_name(NameUse name) const {
    const auto* source = hir_.function(current_.source).definition;
    const auto candidates = namespace_candidates(name,
        source ? source->source_namespace : std::string{},
        source ? source->imports : std::vector<std::string>{});
    for (const auto& candidate : candidates) {
        const auto* function = exact_function(candidate, true);
        if (!function) function = exact_function(candidate, false);
        const auto* object = exact_object(candidate, true);
        if (!object) object = exact_object(candidate, false);
        if (function || object) return {function, object};
    }
    return {};
}

const hir::Function* ManagedLowerer::resolve_function(NameUse name) const {
    return resolve_value_name(name).first;
}

void ManagedLowerer::collect_copyout_names(const Expr& expression) {
    if (expression.kind == Expr::Kind::Call && expression.left) {
        const auto* callee = expression.left->kind == Expr::Kind::Name &&
                                     !local_names_.contains(name_key(*expression.left))
                                 ? resolve_function(*expression.left)
                                 : nullptr;
        // A machine instruction may write any object operand.
        const bool builtin = expression.left->kind == Expr::Kind::Name &&
            expression.left->text.starts_with("$::") &&
            !expression.left->text.starts_with("$::_");
        for (std::size_t index = 0; index < expression.arguments.size(); ++index) {
            if (builtin ||
                (callee && (index >= callee->parameters.size() ||
                            callee->parameters[index].mode == ParameterMode::In)))
                continue;
            const Expr* actual = expression.arguments[index].get();
            while (actual && actual->kind == Expr::Kind::Parenthesized &&
                   actual->left) actual = actual->left.get();
            // A lane/member output may modify an in parameter's local
            // cell too. Do not leave that root as a value-only SSA binding.
            while (actual && actual->kind == Expr::Kind::Binary && actual->left &&
                   (actual->text == "index" || actual->text == "member")) {
                actual = actual->left.get();
                while (actual->kind == Expr::Kind::Parenthesized && actual->left)
                    actual = actual->left.get();
            }
            if (actual && actual->kind == Expr::Kind::Name)
                modified_names_.insert(name_key(*actual));
        }
    }
    if (expression.left) collect_copyout_names(*expression.left);
    if (expression.right) collect_copyout_names(*expression.right);
    if (expression.third) collect_copyout_names(*expression.third);
    for (const auto& argument : expression.arguments)
        collect_copyout_names(*argument);
    for (const auto& entry : expression.initializer_entries) {
        if (entry.value) collect_copyout_names(*entry.value);
        for (const auto& designator : entry.designators)
            if (designator.index)
                collect_copyout_names(*designator.index);
    }
}

void ManagedLowerer::collect_copyout_names(const Statement& statement) {
    if (statement.declaration) {
        if (statement.declaration->dynamic_array_bound)
            collect_copyout_names(*statement.declaration->dynamic_array_bound);
        if (statement.declaration->initializer)
            collect_copyout_names(*statement.declaration->initializer);
    }
    if (statement.expression) collect_copyout_names(*statement.expression);
    if (statement.condition) collect_copyout_names(*statement.condition);
    for (const auto& increment : statement.increments) collect_copyout_names(*increment);
    for (const auto& child : statement.statements)
        collect_copyout_names(*child);
    if (statement.first) collect_copyout_names(*statement.first);
    if (statement.second) collect_copyout_names(*statement.second);
}

const hir::Object* ManagedLowerer::exact_object(std::string_view name,
                                bool local_static) const {
    const auto& caller = hir_.function(current_.source);
    const hir::Object* result = nullptr;
    for (const auto id : hir_.objects_named(name)) {
        const auto& candidate = hir_.objects[id];
        const bool is_local_static = candidate.linkage == Linkage::Static &&
                                     candidate.source_unit == caller.source_unit;
        if (local_static != is_local_static) continue;
        if (!local_static && candidate.linkage == Linkage::Static) continue;
        if (result) return nullptr;
        result = &candidate;
    }
    return result;
}

const hir::Object* ManagedLowerer::resolve_object(NameUse name) const {
    return resolve_value_name(name).second;
}

const hir::Label* ManagedLowerer::resolve_label(NameUse name) const {
    if (const auto* local = hir_.label(current_.source, name)) {
        return local;
    }
    const auto split = name.spelling.rfind("::");
    if (split == std::string_view::npos) return nullptr;
    NameUse owner_name = name;
    owner_name.spelling = name.spelling.substr(0, split);
    const auto* owner = resolve_function(owner_name);
    if (!owner) return nullptr;
    const auto qualified = owner->source_name + std::string(name.spelling.substr(split));
    name.spelling = qualified;
    return hir_.label(owner->id, name);
}

ValueId ManagedLowerer::label_address(const hir::Label& label,
                      SourceLocation location) {
    if (speculative_) throw OrderedChange{};
    (void)hir::stabilize_label_address(hir_, label.id, location, diagnostics_);
    const auto value = add_value(
        ValueKind::LabelAddress, *hir_.builtin(BuiltinType::Label),
        location);
    current_.values[value.value].label = label.id;
    return value;
}

std::optional<PatchSink> ManagedLowerer::resolve_patch_sink(
    const Expr& expression, PatchAddressRepresentation representation) {
    auto result = resolve_patch_sink_designator(
        expression, hir_, target_, representation,
        [&](NameUse name) { return resolve_object(name); },
        diagnostics_);
    if (!result) {
        failed_ = true;
        return std::nullopt;
    }
    return result;
}

bool ManagedLowerer::callable(const hir::Function& function) const {
    if (!supported_call_type(hir_, function.result_type, CallTypeUse::Result)) {
        return false;
    }
    const auto* abi = find_abi(target_, function.abi);
    if (!abi || (!abi->function_selectable && abi->id != hir_.default_abi) ||
        (function.variadic && !abi->variadic_supported)) return false;
    for (const auto& parameter : function.parameters) {
        if (!supported_call_type(hir_, parameter.type,
                parameter.mode == ParameterMode::In ? CallTypeUse::Input : CallTypeUse::Output))
            return false;
    }
    return true;
}

hir::TypeId ManagedLowerer::function_pointer_type(const hir::Function& function) {
    auto signature = *hir::call_signature(hir_, function.id, {});
    return hir_.pointer_to(hir_.function_type(std::move(signature)));
}

std::optional<ValueId> ManagedLowerer::function_address(const hir::Function& function,
                                        SourceLocation location) {
    if (function.fixed_address)
        return constant(UInt128{*function.fixed_address}, function_pointer_type(function), location);
    if (speculative_) throw OrderedChange{};
    hir::stabilize_function_address(hir_, function.id);
    const auto id = function.id;
    const auto type = function_pointer_type(function);
    const auto value =
        add_value(ValueKind::FunctionAddress, type, location);
    current_.values[value.value].callee = id;
    return value;
}

ValueId ManagedLowerer::lifetime(ValueKind kind, SlotId slot, SourceLocation location) {
    const auto value = add_effectful(kind, *hir_.builtin(BuiltinType::Void),
                                     location);
    current_.values[value.value].slot = slot;
    return value;
}

ValueId ManagedLowerer::dynamic_stack_save(SourceLocation location) {
    return add_effectful(ValueKind::DynamicStackSave,
                         *hir_.builtin(BuiltinType::Uptr), location);
}

ValueId ManagedLowerer::dynamic_alloca(ValueId bytes, hir::TypeId element, unsigned alignment,
                       SourceLocation location) {
    const auto value = add_effectful(
        ValueKind::DynamicAlloca, hir_.pointer_to(element), location);
    auto& allocation = current_.values[value.value];
    allocation.operands.push_back(bytes);
    allocation.integer_high = alignment;
    const auto size = storage_size(hir_, element, target_);
    allocation.memory_alignment = static_cast<unsigned>(std::min<std::uint64_t>(size & (0 - size), 1U << 16));
    return value;
}

ValueId ManagedLowerer::dynamic_stack_restore(ValueId mark,
                              SourceLocation location) {
    const auto value = add_effectful(
        ValueKind::DynamicStackRestore,
        *hir_.builtin(BuiltinType::Void), location);
    current_.values[value.value].operands.push_back(mark);
    return value;
}

ValueId ManagedLowerer::slot_address(const LocalBinding& binding,
                     SourceLocation location) {
    auto& slot = current_.slots[binding.slot.value];
    slot.address_taken = true;
    const auto value = add_value(ValueKind::SlotAddress,
                                 hir_.pointer_to(binding.type), location);
    current_.values[value.value].slot = binding.slot;
    return value;
}

void ManagedLowerer::end_lifetimes_from(std::size_t retained_scopes,
                        SourceLocation location, bool restore_stack) {
    if (!current_block_) return;
    for (std::size_t scope_index = scopes_.size();
         scope_index > retained_scopes; --scope_index) {
        const auto& slots = scopes_[scope_index - 1].slots;
        for (auto slot = slots.rbegin(); slot != slots.rend(); ++slot) {
            (void)lifetime(ValueKind::LifetimeEnd, *slot, location);
        }
        if (const auto mark = scopes_[scope_index - 1].dynamic_stack_mark;
            restore_stack && mark) {
            (void)dynamic_stack_restore(*mark, location);
        }
    }
}

// Runs at a normal return, after the return value is saved.
void ManagedLowerer::copy_out_parameters(SourceLocation location) {
    for (const auto& [cell, pointer] : copy_outs_) {
        require_output_channel(pointer, location);
        const auto value = load_slot(cell, location);
        current_.values[value.value].copy_out_read = true;
        if (!store_pointer(pointer, value, location)) failed_ = true;
    }
}

void ManagedLowerer::mark_path(BlockId block, const Statement& statement) {
    for (const auto& attr : statement.attributes)
        if (attr.name == "likely" || attr.name == "unlikely")
            path_hints_.push_back({block, attr.location, attr.name == "likely"});
}

void ManagedLowerer::lower_statement(const Statement& statement) {
    if (failed_) return;
    forget_types();
    if (current_block_ && statement.kind != Statement::Kind::Label &&
        statement.kind != Statement::Kind::Case && statement.kind != Statement::Kind::Default)
        mark_path(*current_block_, statement);
    // A bypassed statement's objects in the scopes open where it starts,
    // and in a for statement's own, keep their own storage.
    struct BypassScope {
        std::optional<std::size_t>& scope;
        std::optional<std::size_t> saved;
        ~BypassScope() { scope = saved; }
    } restore{bypass_scope_, bypass_scope_};
    if (bypassed_statements_.contains(&statement) && !scopes_.empty()) {
        const auto depth = scopes_.size() - 1 + (statement.kind == Statement::Kind::For ? 1U : 0U);
        bypass_scope_ = std::max(bypass_scope_.value_or(0), depth);
    }
    switch (statement.kind) {
    case Statement::Kind::DeclarationList:
        for (const auto& child : statement.statements) lower_statement(*child);
        return;
    case Statement::Kind::Compound: {
        scopes_.emplace_back();
        for (const auto& child : statement.statements) {
            if (!current_block_ &&
                child->kind != Statement::Kind::Declaration &&
                child->kind != Statement::Kind::DeclarationList &&
                child->kind != Statement::Kind::Label &&
                child->kind != Statement::Kind::Case &&
                child->kind != Statement::Kind::Default &&
                child->kind != Statement::Kind::Compound) {
                if (!contains_entry_label(*child)) continue;
                // Lower an unreachable head so a nested label or case
                // keeps its body; pruning removes the head again.
                enter(new_block(child->location));
            }
            lower_statement(*child);
        }
        if (current_block_) {
            end_lifetimes_from(scopes_.size() - 1, statement.location);
        }
        scopes_.pop_back();
        return;
    }
    case Statement::Kind::Empty:
        return;
    case Statement::Kind::StaticAssert:
        diagnostics_.error(statement.location, "block assertion reached runtime lowering unprepared");
        failed_ = true;
        return;
    case Statement::Kind::Case:
    case Statement::Kind::Default: {
        const auto found = case_blocks_.find(&statement);
        if (found == case_blocks_.end()) { failed_ = true; return; }
        if (current_block_)
            terminate(TerminatorKind::Branch, statement.location, std::nullopt, {found->second});
        enter(found->second);
        if (statement.first) lower_statement(*statement.first);
        return;
    }
    case Statement::Kind::Switch:
        lower_switch(statement);
        return;
    case Statement::Kind::Declaration: {
        if (scopes_.empty()) { failed_ = true; return; }
        const auto& declaration = *statement.declaration;
        // Labels can reenter the block in the scope of a fixed object.
        // A VLA, in contrast, requires execution of its declaration.
        if (!current_block_ && (declaration.dynamic_array_bound ||
            (current_.labels.empty() && case_blocks_.empty()))) return;
        std::optional<std::string> physical_location;
        bool observe_register = false;
        if (declaration.location_name) {
            if (!declaration.storage_register) {
                diagnostics_.error(
                    declaration.location,
                    "an object location requires the register storage "
                    "specifier");
                failed_ = true;
                return;
            }
            const auto* view = find_register(
                target_, *declaration.location_name);
            // A naked body may bind any register an instruction operand
            // can carry, including compiler-owned ones.
            const auto* modes = !view ? nullptr
                                : naked_ || view->managed_read_only() ? &view->instruction_scalar_modes
                                         : &view->hard_scalar_modes;
            const bool vector = naked_ && view && view->instruction_vector_values &&
                                declaration.type->kind == Type::Kind::Vector;
            if (!modes || (modes->empty() && !vector)) {
                diagnostics_.error(
                    declaration.location,
                    "target register '" + *declaration.location_name +
                        "' cannot carry a managed hard-bound scalar");
                failed_ = true;
                return;
            }
            const auto bits = type_bits(hir_, hir_.intern_type(declaration.type));
            const auto floating = is_floating(declaration.type);
            const bool valid_type = vector ? view->bits == bits : std::any_of(
                modes->begin(), modes->end(),
                [&](const RegisterEntry::ScalarMode& mode) {
                    return mode.bits == bits &&
                           mode.floating == floating;
                });
            if (!valid_type) {
                diagnostics_.error(
                    declaration.location,
                    "hard register '" +
                        *declaration.location_name +
                        "' does not match object type '" +
                        type_name(declaration.type) + "'");
                failed_ = true;
                return;
            }
            for (const auto& scope : scopes_) {
                for (const auto& [name, binding] :
                     scope.bindings) {
                    (void)name;
                    if (binding.dynamic_address) continue;
                    const auto& active =
                        current_.slots[binding.slot.value];
                    if (!active.physical_location) continue;
                    const auto* active_view = find_register(
                        target_, *active.physical_location);
                    // A named parameter of a naked function observes its
                    // incoming register. A local can prepare a new value
                    // there for the next transfer.
                    if (naked_ && active.source_parameter) continue;
                    if (active_view &&
                        view->storage == active_view->storage) {
                        diagnostics_.error(
                            declaration.location,
                            "overlapping hard register object '" +
                                std::string(view->storage) +
                                "'");
                        failed_ = true;
                        return;
                    }
                }
            }
            physical_location = *declaration.location_name;
            // Keep observations of compiler state ordered with calls and
            // dynamic stack changes. A zero register never changes.
            observe_register = view->compiler_owned;
        } else if (naked_ && !declaration.storage_static) {
            diagnostics_.error(
                declaration.location,
                "ordinary automatic and stack objects are not permitted "
                "in a naked function; bind the object to a register");
            failed_ = true;
            return;
        } else if (declaration.storage_register) {
            // `register` without a fixed location remains an optimizer
            // preference and uses an ordinary managed slot.
        }
        const auto type = hir_.intern_type(declaration.type);
        const bool array = array_type(hir_, type);
        const bool record = hir_.type(type).kind ==
                            hir::Type::Kind::Record;
        const bool aggregate = array || record;
        if (aggregate && (declaration.storage_register ||
                          declaration.location_name)) {
            diagnostics_.error(
                declaration.location,
                "an aggregate object cannot be bound to a machine register");
            failed_ = true;
            return;
        }
        const Expr* initializer_source = declaration.initializer.get();
        if (initializer_source) {
            const auto unbraced = initializer::unbrace(*initializer_source, hir_, type);
            if (!unbraced.value) {
                if (unbraced.error) diagnostics_.error(unbraced.error_location, unbraced.error);
                failed_ = true;
                return;
            }
            initializer_source = unbraced.value;
        }
        const bool string_array_initializer =
            array && initializer_source &&
            initializer_source->kind == Expr::Kind::String &&
            hir_.type(type).lanes != 0 &&
            hir_.type(type).element &&
            hir_.type(*hir_.type(type).element).kind ==
                hir::Type::Kind::Builtin &&
            hir_.type(*hir_.type(type).element).builtin ==
                BuiltinType::U8;
        if (hir_.type(type).is_atomic &&
            !atomic_object_type(hir_, type)) {
            diagnostics_.error(
                declaration.location,
                "atomic qualifier requires an integer, floating, or pointer object type");
            failed_ = true;
            return;
        }
        if (hir_.type(type).is_atomic && physical_location) {
            diagnostics_.error(
                declaration.location,
                "an atomic object cannot be bound to a machine register");
            failed_ = true;
            return;
        }
        if (!managed_object_type(hir_, type) ||
            scopes_.back().bindings.contains(name_key(declaration))) {
            failed_ = true;
            return;
        }
        const bool dynamic_array =
            array && hir_.type(type).lanes == 0;
        if (dynamic_array) {
            if (!declaration.dynamic_array_bound) {
                diagnostics_.error(
                    declaration.location,
                    "variable-length array has no runtime bound");
                failed_ = true;
                return;
            }
            auto bound = lower_expression(
                *declaration.dynamic_array_bound);
            if (!bound ||
                !integer_type(hir_, current_.values[bound->value].type)) {
                diagnostics_.error(
                    declaration.dynamic_array_bound->location,
                    "variable-length array bound must have integer type");
                failed_ = true;
                return;
            }
            if (type_bits(
                    hir_, current_.values[bound->value].type) > 64) {
                diagnostics_.error(
                    declaration.dynamic_array_bound->location,
                    "variable-length array bound cannot exceed pointer width");
                failed_ = true;
                return;
            }
            const auto element = *hir_.type(type).element;
            const auto element_size =
                storage_size(hir_, element, target_);
            const auto alignment = std::max(
                storage_alignment(hir_, element, target_), declaration.explicit_alignment);
            if (element_size == 0) {
                diagnostics_.error(
                    declaration.location,
                    "variable-length array element has no fixed storage size");
                failed_ = true;
                return;
            }
            // A backward goto can leave just the last VLA of a scope.
            auto& mark = scopes_.back().dynamic_stack_mark;
            const auto partial = dynamic_marks_.find(&statement);
            if (!mark || partial != dynamic_marks_.end()) {
                const auto saved = dynamic_stack_save(declaration.location);
                if (!mark) mark = saved;
                if (partial != dynamic_marks_.end()) partial->second = saved;
            }
            const auto dynamic_count = cast(
                *bound, *hir_.builtin(BuiltinType::Uptr),
                declaration.location);
            // One comparison rejects zero, a negative bound and a size
            // that does not fit in an address.
            const auto uptr = *hir_.builtin(BuiltinType::Uptr);
            const auto space = std::uint64_t{UINT64_MAX} >> (64U - hir_.address_bits);
            const auto most = std::min(space / element_size,
                is_signed_integer(hir_, current_.values[bound->value].type) ? space >> 1 : space);
            const auto binary = [&](BinaryOperation operation, hir::TypeId result, ValueId left, std::uint64_t right) {
                const auto other = constant(right, current_.values[left.value].type, declaration.location);
                const auto value = add_value(ValueKind::Binary, result, declaration.location);
                current_.values[value.value].binary = operation;
                current_.values[value.value].operands = {left, other};
                return value;
            };
            const auto count = type_bits(hir_, current_.values[bound->value].type) >= hir_.address_bits
                ? *bound : dynamic_count;
            const auto before = binary(BinaryOperation::Subtract, current_.values[count.value].type, count, 1);
            require_bounds_condition(binary(BinaryOperation::UnsignedLess, *hir_.builtin(BuiltinType::Bool),
                                            before, most), declaration.location);
            auto dynamic_size = dynamic_count;
            if (element_size != 1)
                dynamic_size = binary(BinaryOperation::Multiply, uptr, dynamic_size, element_size);
            const auto address = dynamic_alloca(dynamic_size, element, alignment, declaration.location);
            const LocalBinding binding{{}, type, address, dynamic_size};
            dynamic_counts_.emplace(address.value, dynamic_count);
            if (initializer_source &&
                !initialize_dynamic_array(
                    binding, *initializer_source, dynamic_count)) {
                failed_ = true;
                return;
            }
            scopes_.back().bindings.emplace(name_key(declaration), binding);
            forget_types();
            return;
        }
        const SlotId slot{static_cast<std::uint32_t>(current_.slots.size())};
        current_.slots.push_back({slot, declaration.location, type,
                                  declaration.name,
                                  std::move(physical_location),
                                  declaration.type->is_volatile || observe_register,
                                  address_taken_names_.contains(
                                      name_key(declaration)),
                                  false, 1, std::nullopt});
        current_.slots.back().minimum_alignment =
            current_.slots.back().physical_location || declaration.type->is_volatile
                ? declaration.explicit_alignment
                : std::max(declaration.explicit_alignment, unit_slot_alignment(type));
        current_.slots.back().declared = true;
        current_.slots.back().provides_storage = std::any_of(
            declaration.attributes.begin(), declaration.attributes.end(),
            [](const Attribute& attribute) { return attribute.name == "storage"; });
        current_.slots.back().distinct = declaration.storage_stack;
        const LocalBinding binding{slot, type, std::nullopt,
                                   std::nullopt,
                                   declaration.storage_register};
        scopes_.back().bindings.emplace(name_key(declaration), binding);
        forget_types();
        add_scope_slot(slot);
        if (!current_block_) return;
        (void)lifetime(ValueKind::LifetimeStart, slot, declaration.location);
        if (initializer_source) {
            if (string_array_initializer) {
                if (!initialize_string_array(
                        binding, *initializer_source)) {
                    diagnostics_.error(
                        initializer_source->location,
                        "aggregate array initializers are not implemented yet");
                    failed_ = true;
                }
                return;
            }
            if (initializer_source->kind ==
                Expr::Kind::AggregateInitializer) {
                (void)initialize_aggregate(binding,
                                           *initializer_source);
                return;
            }
            // A literal of the object's type initializes it in place.
            if (const auto* list = literal_initializer(*initializer_source, type);
                list && !hir_.type(type).is_volatile) {
                (void)initialize_aggregate(binding, *list);
                return;
            }
            auto initializer = lower_expression(*initializer_source, type);
            if (!initializer) { failed_ = true; return; }
            (void)store_slot(binding, *initializer, declaration.location);
        }
        return;
    }
    case Statement::Kind::Expression:
        discarded_expression_ = statement.expression.get();
        if (statement.expression && !lower_expression(*statement.expression)) {
            failed_ = true;
        }
        discarded_expression_ = nullptr;
        return;
    case Statement::Kind::Return: {
        if (!current_block_) { failed_ = true; return; }
        if (naked_) {
            lower_naked_return(statement);
            return;
        }
        const Attribute* musttail{};
        for (const auto& attribute : statement.attributes) {
            if (attribute.name == "musttail") musttail = &attribute;
        }
        if (musttail) {
            if (!returned_call(statement)) {
                diagnostics_.error(
                    musttail->location,
                    "musttail requires returning a call expression directly");
                failed_ = true;
                return;
            }
        }
        std::optional<ValueId> result;
        if (statement.expression) {
            musttail_call_ = musttail ? returned_call(statement) : nullptr;
            result = lower_expression(*statement.expression, current_.result_type);
            musttail_call_ = nullptr;
        }
        if (result && pointer_type(hir_, current_.result_type) &&
            (!variadic_records_.empty() || !variadic_copies_.empty())) {
            auto id = *result;
            while (current_.values[id.value].kind == ValueKind::Cast)
                id = current_.values[id.value].operands.front();
            const auto& value = current_.values[id.value];
            if (value.slot &&
                ((value.kind == ValueKind::Load && current_.slots[value.slot->value].variadic_binding) ||
                 (value.kind == ValueKind::SlotAddress &&
                  std::ranges::find(variadic_copies_, *value.slot) != variadic_copies_.end())))
                diagnostics_.warning(Warning::Varargs, statement.location,
                    "returning a variadic cursor that expires when this definition returns");
        }
        if (musttail && result) {
            auto& call = current_.values[result->value];
            if (call.kind != ValueKind::Call) {
                diagnostics_.error(
                    returned_call(statement)->location,
                    "musttail requires the returned value to be the direct result of the call");
                failed_ = true;
                return;
            }
            const auto signature = hir::call_signature(
                hir_, call.callee, call.call_signature);
            const auto& caller = hir_.function(current_.source);
            const bool caller_outputs = std::any_of(
                caller.parameters.begin(), caller.parameters.end(),
                [](const hir::Parameter& parameter) {
                    return parameter.mode != ParameterMode::In;
                });
            const bool callee_outputs =
                !signature || std::any_of(
                    signature->parameters.begin(),
                    signature->parameters.end(),
                    [](const hir::Parameter& parameter) {
                        return parameter.mode != ParameterMode::In;
                    });
            if (!target_.supports_manual_tail_outputs && (caller_outputs || callee_outputs) &&
                (!signature || hir::manual_interface(caller) ||
                 hir::manual_interface(*signature))) {
                diagnostics_.error(
                    call.location,
                    "musttail output-parameter forwarding through manual "
                    "endpoints is not implemented");
                failed_ = true;
                return;
            }
            // The call may end the lifetimes of its own argument cells.
            const auto& values =
                current_.blocks[current_block_->value].values;
            const auto last = std::find(values.rbegin(), values.rend(),
                                        *result);
            if (last == values.rend() ||
                !std::all_of(values.rbegin(), last, [&](ValueId value) {
                    return current_.values[value.value].kind ==
                           ValueKind::LifetimeEnd;
                })) {
                diagnostics_.error(
                    call.location,
                    "musttail call requires work after the call and cannot be a tail transfer");
                failed_ = true;
                return;
            }
            call.must_tail = true;
        }
        const bool void_result = void_type(hir_, current_.result_type);
        if ((!result && !void_result) ||
            (result && void_result &&
             !void_type(hir_, current_.values[result->value].type))) {
            failed_ = true;
            return;
        }
        // A tail call has already delivered or forwarded every output.
        if (!musttail) copy_out_parameters(statement.location);
        end_lifetimes_from(0, statement.location, !musttail);
        terminate(TerminatorKind::Return, statement.location,
                  void_result ? std::nullopt : result, {});
        return;
    }
    case Statement::Kind::If:
        lower_if(statement);
        return;
    case Statement::Kind::While:
        lower_while(statement);
        return;
    case Statement::Kind::DoWhile:
        lower_do_while(statement);
        return;
    case Statement::Kind::For:
        lower_for(statement);
        return;
    case Statement::Kind::Label: {
        const auto* label =
            hir_.label(current_.source, statement);
        if (!label) { failed_ = true; return; }
        const auto found = label_blocks_.find(label->id.value);
        if (found == label_blocks_.end()) { failed_ = true; return; }
        if (current_block_) {
            terminate(TerminatorKind::Branch, statement.location,
                      std::nullopt, {found->second});
        }
        enter(found->second);
        if (statement.first) lower_statement(*statement.first);
        return;
    }
    case Statement::Kind::Goto: {
        if (!current_block_ || !statement.expression) {
            failed_ = true;
            return;
        }
        if (statement.expression->kind == Expr::Kind::Name &&
            statement.expression->text.find("::") == std::string::npos) {
            if (const auto* label = hir_.label(
                    current_.source, *statement.expression)) {
                const auto found = label_blocks_.find(label->id.value);
                if (found == label_blocks_.end()) {
                    failed_ = true;
                    return;
                }
                const auto& from = statement_control_points_.at(&statement);
                const auto& to = label_control_points_.at(label->id.value);
                if (to.dynamic_arrays.size() > from.dynamic_arrays.size() ||
                    !std::equal(to.dynamic_arrays.begin(), to.dynamic_arrays.end(),
                                from.dynamic_arrays.begin())) {
                    diagnostics_.error(statement.location,
                        "direct goto would enter or change variable-length array storage state");
                    failed_ = true;
                    return;
                }
                if (label->definition) mark_path(*current_block_, *label->definition);
                const auto retained = retained_scopes(from, to);
                end_lifetimes_from(retained, statement.location);
                if (from.dynamic_arrays.size() > to.dynamic_arrays.size()) {
                    const auto& first = from.dynamic_arrays[to.dynamic_arrays.size()];
                    // A declaration in unreachable code has no allocation.
                    if (first.scope_depth <= retained)
                        if (const auto mark = dynamic_marks_.at(first.declaration))
                            (void)dynamic_stack_restore(*mark, statement.location);
                }
                terminate(TerminatorKind::Branch, statement.location,
                          std::nullopt, {found->second});
                return;
            }
            if (resolved_label_binding(*statement.expression).kind == LabelBinding::Kind::Reference) {
                diagnostics_.error(statement.expression->location,
                    "goto target does not name a visible label in its retained source binding");
                failed_ = true;
                return;
            }
        }
        auto destination = lower_expression(*statement.expression);
        if (naked_ && destination) {
            const auto entry = bitwise_origin(*destination);
            if (current_.values[entry.value].kind == ValueKind::FunctionAddress) {
                terminate(TerminatorKind::IndirectBranch, statement.location, entry, {});
                return;
            }
        }
        if (!destination ||
            !label_type(hir_, current_.values[destination->value].type)) {
            diagnostics_.error(statement.expression->location,
                "goto target does not name a visible label or label-valued expression");
            failed_ = true;
            return;
        }
        const auto& destination_value = current_.values[destination->value];
        if (destination_value.kind == ValueKind::LabelAddress && destination_value.label &&
            hir_.labels.at(destination_value.label->value).owner != current_.source) {
            if (check_label_transfer(hir_.label(*destination_value.label), statement.expression->location))
                terminate(TerminatorKind::IndirectBranch, statement.location, *destination, {});
            return;
        }
        // Only labels at the same dynamic stack state. After group
        // lowering narrow_indirect_branches filters by address use.
        std::vector<BlockId> targets;
        targets.reserve(current_.labels.size());
        bool incompatible = false, compatible = false;
        for (const auto& label : current_.labels) {
            if (has_dynamic_arrays_) {
                const bool possible = destination_value.label ? *destination_value.label == label.label
                    : computed_goto_target(hir_.label(label.label));
                if (statement_control_points_.at(&statement).dynamic_arrays !=
                    label_control_points_.at(label.label.value).dynamic_arrays) {
                    incompatible |= possible;
                    continue;
                }
                compatible |= possible;
            }
            targets.push_back(label.block);
        }
        if (incompatible && !compatible) {
            diagnostics_.error(statement.location,
                "computed goto would change variable-length array storage state");
            failed_ = true;
            return;
        }
        terminate(TerminatorKind::IndirectBranch, statement.location,
                  *destination, std::move(targets));
        return;
    }
    case Statement::Kind::Break:
        if (loops_.empty() || !current_block_) { failed_ = true; return; }
        end_lifetimes_from(loops_.back().retained_scopes, statement.location);
        terminate(TerminatorKind::Branch, statement.location, std::nullopt,
                  {loops_.back().break_target});
        return;
    case Statement::Kind::Continue: {
        if (loops_.empty() || !current_block_) { failed_ = true; return; }
        const auto loop = std::find_if(loops_.rbegin(), loops_.rend(),
                                      [](const LoopContext& context) { return !context.is_switch; });
        if (loop == loops_.rend()) { failed_ = true; return; }
        end_lifetimes_from(loop->retained_scopes, statement.location);
        terminate(TerminatorKind::Branch, statement.location, std::nullopt,
                  {loop->continue_target});
        return;
    }
    default:
        failed_ = true;
        return;
    }
}

// The variable-length array whose scope a jump from the switch to `label`
// would enter, if any.
const Statement* ManagedLowerer::entered_dynamic_array(const Statement& switch_statement,
                                       const Statement& label) const {
    const auto source = statement_control_points_.find(&switch_statement);
    const auto destination = statement_control_points_.find(&label);
    if (source == statement_control_points_.end() ||
        destination == statement_control_points_.end()) {
        return nullptr;
    }
    const auto& active = source->second.dynamic_arrays;
    for (const auto& array : destination->second.dynamic_arrays) {
        if (std::find(active.begin(), active.end(), array) == active.end()) {
            return array.declaration;
        }
    }
    return nullptr;
}

void ManagedLowerer::lower_switch(const Statement& statement) {
    auto selector = lower_expression(*statement.condition);
    if (!selector || !integer_type(hir_, current_.values[selector->value].type)) {
        diagnostics_.error(statement.location, "switch requires an integer or enumeration selector");
        failed_ = true;
        return;
    }
    const auto type = *promote(current_.values[selector->value].type);
    selector = cast(*selector, type, statement.location);
    const auto end = new_block(statement.location);
    auto fallback = end;
    const Statement* default_label = nullptr;
    std::unordered_map<std::uint32_t, const Statement*> hints;
    std::vector<std::pair<UInt128, BlockId>> cases;
    const auto collect = [&](const auto& self, const Statement& node) -> void {
        if (node.kind == Statement::Kind::Switch) return;
        if (node.kind == Statement::Kind::Case || node.kind == Statement::Kind::Default) {
            if (const auto* array = entered_dynamic_array(statement, node)) {
                diagnostics_.error(
                    node.location,
                    std::string(node.kind == Statement::Kind::Case ? "case" : "default") +
                        " label would enter the scope of variable-length array '" +
                        array->declaration->name + "'");
                failed_ = true;
            }
            const auto block = new_block(node.location);
            case_blocks_.emplace(&node, block);
            if (node.kind == Statement::Kind::Default) {
                fallback = block;
                default_label = &node;
                if (node.first) self(self, *node.first);
                return;
            }
            const auto parsed = patch_initial(*node.expression, hir_.address_bits);
            if (!parsed) {
                diagnostics_.error(node.location, "case requires a translation-time integer constant");
                failed_ = true;
                return;
            }
            const IntegerType source_type{builtin_bits(parsed->type, hir_.address_bits), builtin_signed(parsed->type)};
            const IntegerType destination_type{type_bits(hir_, type), signed_type(hir_, type)};
            const auto value = convert_integer(parsed->value, source_type, destination_type);
            if (convert_integer(value, destination_type, source_type) != parsed->value ||
                integer_negative(value, destination_type) != integer_negative(parsed->value, source_type)) {
                diagnostics_.error(node.location, "case value is not representable in the promoted selector type");
                failed_ = true;
            }
            if (std::any_of(cases.begin(), cases.end(), [&](const auto& entry) { return entry.first == value; })) {
                diagnostics_.error(node.location, "duplicate case value");
                failed_ = true;
            }
            if (!node.attributes.empty()) hints.emplace(block.value, &node);
            cases.emplace_back(value, block);
            if (node.first) self(self, *node.first);
            return;
        }
        for (const auto& child : node.statements) self(self, *child);
        if (node.first) self(self, *node.first);
        if (node.second) self(self, *node.second);
    };
    collect(collect, *statement.first);
    if (failed_) return;
    if (!hints.empty()) {
        std::stable_partition(cases.begin(), cases.end(), [&](const auto& entry) {
            const auto hint = hints.find(entry.second.value);
            return hint != hints.end() && hint->second->attributes.front().name == "likely";
        });
    }
    const auto bound = unsigned_upper_bound_at_exit(current_, *selector, *current_block_);
    if (bound && bound->high == 0 && bound->low <= cases.size()) {
        bool covered = true;
        for (std::uint64_t value = 0; value < bound->low; ++value)
            covered &= std::any_of(cases.begin(), cases.end(),
                [&](const auto& entry) { return entry.first == UInt128{value}; });
        if (covered) {
            default_label = nullptr;
            fallback = new_block(statement.location);
            current_.blocks[fallback.value].terminator.kind = TerminatorKind::Unreachable;
            current_.blocks[fallback.value].terminator.effect = current_.blocks[fallback.value].effect;
            current_.blocks[fallback.value].terminator.location = statement.location;
        }
    }
    const auto test = [&](ValueId input, hir::TypeId input_type, UInt128 value,
                          BlockId match, BlockId miss) {
        const auto literal = constant(value, input_type, statement.location);
        const auto condition = integer_binary(BinaryOperation::Equal,
            *hir_.builtin(BuiltinType::Bool), input, literal, statement.location);
        terminate(TerminatorKind::ConditionalBranch, statement.location, condition,
                  {match, miss});
    };
    const auto ladder = [&](ValueId input, hir::TypeId input_type,
                            const auto& labels) {
        for (const auto& [value, block] : labels) {
            const auto next = new_block(statement.location);
            // Mark only the dispatch edge, never a fallthrough.
            if (const auto hint = hints.find(block.value); hint != hints.end()) {
                const auto match = new_block(statement.location);
                test(input, input_type, value, match, next);
                mark_path(match, *hint->second);
                enter(match);
                terminate(TerminatorKind::Branch, statement.location, std::nullopt, {block});
            } else test(input, input_type, value, block, next);
            enter(next);
        }
        if (default_label) mark_path(*current_block_, *default_label);
        terminate(TerminatorKind::Branch, statement.location, std::nullopt, {fallback});
    };
    // On a word-only target, compare each distinct high word once.
    // The matching group is then an ordinary narrow switch, which can
    // use a table or stay a ladder. The two words are in value order.
    if (type_bits(hir_, type) == 64 && current_.processor(subtarget_).selected_integer_bits() == 32 &&
        cases.size() > 1) {
        using Cases = decltype(cases);
        std::vector<std::pair<std::uint32_t, Cases>> groups;
        std::unordered_map<std::uint32_t, std::size_t> positions;
        for (const auto& [value, block] : cases) {
            const auto high = static_cast<std::uint32_t>(value.low >> 32);
            const auto [position, inserted] = positions.try_emplace(high, groups.size());
            if (inserted) groups.emplace_back(high, Cases{});
            groups[position->second].second.emplace_back(
                UInt128{static_cast<std::uint32_t>(value.low)}, block);
        }
        if (groups.size() < cases.size()) {
            const auto word = *hir_.builtin(BuiltinType::U32);
            const auto wide = *hir_.builtin(BuiltinType::U64);
            const auto bits = cast(*selector, wide, statement.location);
            const auto low = cast(bits, word, statement.location);
            const auto shift = constant(UInt128{32}, wide, statement.location);
            const auto high = cast(integer_binary(BinaryOperation::ShiftRightLogical,
                wide, bits, shift, statement.location), word, statement.location);
            for (const auto& [value, labels] : groups) {
                const auto match = new_block(statement.location);
                const auto miss = new_block(statement.location);
                test(high, word, UInt128{value}, match, miss);
                enter(match);
                ladder(low, word, labels);
                enter(miss);
            }
            if (default_label) mark_path(*current_block_, *default_label);
            terminate(TerminatorKind::Branch, statement.location, std::nullopt, {fallback});
        } else {
            ladder(*selector, type, cases);
        }
    } else {
        ladder(*selector, type, cases);
    }
    enter(new_block(statement.location));
    loops_.push_back({end, {}, scopes_.size(), true});
    lower_statement(*statement.first);
    loops_.pop_back();
    if (current_block_) terminate(TerminatorKind::Branch, statement.location, std::nullopt, {end});
    enter(end);
}

void ManagedLowerer::lower_while(const Statement& statement) {
    const auto test = new_block(statement.location);
    const auto body = new_block(statement.first->location);
    const auto end = new_block(statement.location);
    terminate(TerminatorKind::Branch, statement.location, std::nullopt, {test});

    enter(test);
    auto condition = lower_expression(*statement.condition);
    if (!condition) { failed_ = true; return; }
    condition = booleanize(*condition, statement.condition->location);
    terminate(TerminatorKind::ConditionalBranch, statement.location, *condition,
              {body, end});

    enter(body);
    loops_.push_back({end, test, scopes_.size()});
    lower_statement(*statement.first);
    loops_.pop_back();
    if (current_block_) {
        terminate(TerminatorKind::Branch, statement.location, std::nullopt, {test});
    }
    enter(end);
}

void ManagedLowerer::lower_do_while(const Statement& statement) {
    const auto body = new_block(statement.first->location);
    const auto test = new_block(statement.condition->location);
    const auto end = new_block(statement.location);
    terminate(TerminatorKind::Branch, statement.location, std::nullopt, {body});

    enter(body);
    loops_.push_back({end, test, scopes_.size()});
    lower_statement(*statement.first);
    loops_.pop_back();
    if (current_block_) {
        terminate(TerminatorKind::Branch, statement.location, std::nullopt, {test});
    }

    enter(test);
    auto condition = lower_expression(*statement.condition);
    if (!condition) { failed_ = true; return; }
    condition = booleanize(*condition, statement.condition->location);
    terminate(TerminatorKind::ConditionalBranch, statement.location, *condition,
              {body, end});
    enter(end);
}

void ManagedLowerer::lower_for(const Statement& statement) {
    scopes_.emplace_back();
    lower_statement(*statement.first);
    if (!current_block_) { failed_ = true; scopes_.pop_back(); return; }
    const auto test = new_block(statement.location);
    const auto body = new_block(statement.second->location);
    const auto increment = new_block(statement.location);
    const auto end = new_block(statement.location);
    terminate(TerminatorKind::Branch, statement.location, std::nullopt, {test});

    enter(test);
    if (statement.condition) {
        auto condition = lower_expression(*statement.condition);
        if (!condition) { failed_ = true; scopes_.pop_back(); return; }
        condition = booleanize(*condition, statement.condition->location);
        terminate(TerminatorKind::ConditionalBranch, statement.location,
                  *condition, {body, end});
    } else {
        terminate(TerminatorKind::Branch, statement.location, std::nullopt, {body});
    }

    enter(body);
    loops_.push_back({end, increment, scopes_.size()});
    lower_statement(*statement.second);
    loops_.pop_back();
    if (current_block_) {
        terminate(TerminatorKind::Branch, statement.location, std::nullopt,
                  {increment});
    }

    enter(increment);
    for (const auto& expression : statement.increments) {
        if (current_block_ && !lower_expression(*expression)) {
            failed_ = true;
            scopes_.pop_back();
            return;
        }
    }
    if (current_block_) {
        terminate(TerminatorKind::Branch, statement.location, std::nullopt, {test});
    }
    enter(end);
    end_lifetimes_from(scopes_.size() - 1, statement.location);
    scopes_.pop_back();
}

void ManagedLowerer::lower_if(const Statement& statement) {
    auto condition = lower_expression(*statement.condition);
    if (!condition || !current_block_) { failed_ = true; return; }
    condition = booleanize(*condition, statement.condition->location);
    const auto then_block = new_block(statement.first->location);
    const auto else_block = new_block(statement.second ? statement.second->location
                                                       : statement.location);
    const auto merge_block = new_block(statement.location);
    terminate(TerminatorKind::ConditionalBranch, statement.location, *condition,
              {then_block, else_block});

    // The jump out of an arm does not repeat the test.
    auto leave = statement.location;
    leave.moved = true;
    enter(then_block);
    lower_statement(*statement.first);
    bool then_reaches = current_block_.has_value();
    if (then_reaches) terminate(TerminatorKind::Branch, leave, std::nullopt, {merge_block});

    enter(else_block);
    if (statement.second) lower_statement(*statement.second);
    bool else_reaches = current_block_.has_value();
    if (else_reaches) terminate(TerminatorKind::Branch, leave, std::nullopt, {merge_block});

    if (then_reaches || else_reaches) {
        enter(merge_block);
    } else {
        enter(merge_block);
        terminate(TerminatorKind::Unreachable, statement.location,
                  std::nullopt, {});
    }
}

namespace {

// Once the whole group is lowered, every label address is known: a computed
// goto keeps its edges to the labels it can reach, and one that can reach
// none cannot execute.
void narrow_indirect_branches(ManagedFunction& function,
                              const hir::Module& hir_module) {
    std::vector<bool> reachable(function.blocks.size());
    for (const auto& label : function.labels)
        reachable[label.block.value] =
            computed_goto_target(hir_module.label(label.label));
    for (auto& block : function.blocks) {
        auto& terminator = block.terminator;
        if (terminator.kind != TerminatorKind::IndirectBranch) continue;
        std::erase_if(terminator.successors, [&](BlockId successor) {
            if (reachable[successor.value]) return false;
            auto& target = function.blocks[successor.value];
            std::erase(target.predecessors, block.id);
            std::erase_if(function.effects[target.effect.value].incoming,
                          [&](const EffectIncoming& incoming) {
                              return incoming.predecessor == block.id;
                          });
            return true;
        });
        if (terminator.successors.empty() && !external_label_transfer(function, terminator, hir_module)) {
            terminator.kind = TerminatorKind::Unreachable;
            terminator.value.reset();
        }
    }
    // Any other label is an ordinary branch target from here on.
    std::erase_if(function.labels, [&](const ManagedLabel& label) {
        return !computed_goto_target(hir_module.label(label.label));
    });
}

} // namespace

NakedMode naked_mode(const hir::Module& module, hir::TypeId type) {
    return {type_bits(module, type), floating_type(module, type), signed_type(module, type)};
}

const ManagedFunction* ManagedModule::find(hir::FunctionId id) const {
    for (const auto& function : functions) if (function.source == id) return &function;
    return nullptr;
}

bool has_memory_intrinsics(const ManagedFunction& function) {
    return std::ranges::any_of(function.values, [](const ManagedValue& value) {
        return value.kind == ValueKind::Intrinsic && memory_intrinsic_operation(value.intrinsic);
    });
}

// Ends each block at its first call that ENDS says never returns.
template<class Ends>
static void end_blocks_at_calls(ManagedFunction& function, Ends ends) {
    if (!function.labels.empty()) return;
    bool changed = false;
    for (auto& block : function.blocks) {
        const auto call = std::ranges::find_if(block.values, [&](ValueId id) {
            const auto& value = function.values[id.value];
            return !value.must_tail && ends(value);
        });
        auto& terminator = block.terminator;
        if (call == block.values.end() ||
            (std::next(call) == block.values.end() && terminator.kind == TerminatorKind::Unreachable)) continue;
        terminator.effect = *function.values[call->value].effect_output;
        block.values.erase(std::next(call), block.values.end());
        for (const auto successor : std::exchange(terminator.successors, {})) {
            auto& next = function.blocks[successor.value];
            std::erase(next.predecessors, block.id);
            const auto leaves = [&](const auto& incoming) { return incoming.predecessor == block.id; };
            std::erase_if(function.effects[next.effect.value].incoming, leaves);
            for (const auto id : next.values) erase_if(function.values[id.value].incoming, leaves);
        }
        terminator.kind = TerminatorKind::Unreachable;
        terminator.value.reset();
        changed = true;
    }
    if (!changed) return;
    eliminate_unreachable_blocks(function);
    compact_effects(function);
    compact_managed_values(function);
    refresh_debug_bindings(function);
}

// A call of a function without a path to a return ends its block, as one of
// a [[noreturn]] function does.
static void end_blocks_at_final_calls(ManagedModule& module, const hir::Module& hir_module,
                                      const CompilerOptions& options) {
    // A function whose body binds its calls returns once a path to a return
    // turns up that passes only calls that return.
    std::vector<bool> returns(hir_module.functions.size(), true);
    std::vector<const ManagedFunction*> bodies(returns.size());
    std::vector<std::vector<std::uint32_t>> callers(returns.size());
    std::vector<std::uint32_t> pending;
    for (const auto& function : module.functions) {
        const auto& entity = hir_module.function(function.source);
        const auto id = function.source.value;
        for (const auto& value : function.values) {
            if (value.kind != ValueKind::Call || !value.callee) continue;
            auto& known = callers[value.callee->value];
            if (known.empty() || known.back() != id) known.push_back(id);
        }
        if (!can_infer_call_effects(entity, options)) continue;
        returns[id] = false;
        bodies[id] = &function;
        pending.push_back(id);
    }
    const auto ends = [&](const ManagedValue& value) {
        return value.kind == ValueKind::Call && value.callee && !returns[value.callee->value];
    };
    const auto reaches_return = [&](const ManagedFunction& function) {
        std::vector<bool> seen(function.blocks.size());
        std::vector<BlockId> paths{function.entry};
        while (!paths.empty()) {
            const auto& block = function.blocks[paths.back().value];
            paths.pop_back();
            if (seen[block.id.value]) continue;
            seen[block.id.value] = true;
            if (std::ranges::any_of(block.values, [&](ValueId id) { return ends(function.values[id.value]); }))
                continue;
            const auto kind = block.terminator.kind;
            if (kind == TerminatorKind::Return || kind == TerminatorKind::IndirectBranch) return true;
            paths.insert(paths.end(), block.terminator.successors.begin(), block.terminator.successors.end());
        }
        return false;
    };
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (returns[id] || !reaches_return(*bodies[id])) continue;
        returns[id] = true;
        for (const auto caller : callers[id])
            if (!returns[caller]) pending.push_back(caller);
    }
    if (std::ranges::all_of(returns, std::identity{})) return;
    run_jobs(module.functions.size(), options.jobs, [&](std::size_t index) {
        end_blocks_at_calls(module.functions[index], ends);
    });
}

ManagedModule lower_managed(hir::Module& hir_module,
                            const Subtarget& subtarget,
                            const CompilerOptions& options,
                            Diagnostics& diagnostics,
                            const hir::AbiEndpoints& abi_endpoints,
                            const BodyRelease& release) {
    auto module = ManagedLowerer(
        hir_module, subtarget, options, diagnostics, abi_endpoints).run(release);
    run_jobs(module.functions.size(), options.jobs, [&](std::size_t index) {
        auto& function = module.functions[index];
        // Stack verification needs the byte count even at -O0 when a
        // naked body adjusts its stack by a constant expression.
        const bool bound_stack = hir_module.function(function.source).naked &&
            std::ranges::any_of(function.slots, [](const auto& slot) {
                return slot.is_volatile && slot.physical_location;
            });
        if (bound_stack || has_memory_intrinsics(function))
            (void)fold_constants(function, hir_module, options.floating_environment,
                                 subtarget.nan_encoding());
        narrow_indirect_branches(function, hir_module);
        if (options.debug_info && options.debug_info->variables)
            describe_debug_variables(function, hir_module);
    });
    (void)verify(module, hir_module, diagnostics, options.jobs);
    const auto check_assignment = [&](const ManagedFunction& function, Diagnostics& messages) {
        check_out_assignment(function, hir_module, subtarget.target(), messages);
        check_automatic_assignment(function, hir_module, subtarget.target(), messages);
        check_variadic_reuse(function, hir_module, messages);
    };
    const auto expand_for_assignment = [](const ManagedFunction& function) {
        return has_memory_intrinsics(function) &&
            std::ranges::any_of(function.values, [](const ManagedValue& value) {
                return value.kind == ValueKind::SlotAddress;
            });
    };
    std::vector<DiagnosticBuffer> assignments;
    if (worker_count(module.functions.size(), options.jobs) > 1) {
        assignments.resize(module.functions.size());
        run_jobs(assignments.size(), options.jobs, [&](std::size_t index) {
            const auto& function = module.functions[index];
            if (expand_for_assignment(function)) return;
            Diagnostics messages(diagnostics, assignments[index]);
            check_assignment(function, messages);
        });
    }
    for (std::size_t index = 0; index < module.functions.size(); ++index) {
        const auto& function = module.functions[index];
        if (expand_for_assignment(function)) {
            // The source checks use the individual reads and writes to
            // cells. Keep their view independent of the codegen pipeline.
            auto assignment = function;
            (void)expand_memory_intrinsics(assignment, hir_module, subtarget, options,
                                           MemoryExpansion::Assignment);
            check_assignment(assignment, diagnostics);
        } else if (assignments.empty()) {
            check_assignment(function, diagnostics);
        } else assignments[index].replay(diagnostics);
    }
    if (options.ipa_modref) end_blocks_at_final_calls(module, hir_module, options);
    return module;
}

} // namespace cross::mir
