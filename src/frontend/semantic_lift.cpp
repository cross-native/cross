// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_lift.hpp"
#include "common/uint128.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_inference.hpp"
#include "frontend/semantic_initializer.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_literals.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/source_type_query.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross {

namespace {

class StaticLocalLifter {
public:
    explicit StaticLocalLifter(Program& program) : program_(program) {}

    void run(FunctionDecl& function) {
        if (!function.body) return;
        function_ = &function;
        scopes_.emplace_back();
        for (const auto& parameter : function.parameters) {
            scopes_.back()[name_key(parameter)] = {};
        }
        rewrite(*function.body);
        for (const auto& requirement : function.required_types) {
            rewrite_type(requirement.type);
            rewrite_type(requirement.compatible_with);
        }
        for (auto& record : program_.records) {
            if (!record.nominal_identity || record.nominal_identity->function_scope != function.function_scope) continue;
            rewrite_attributes(record.attributes);
            for (auto& member : record.members) {
                rewrite_type(member.type);
                rewrite(member.bit_width);
                rewrite_attributes(member.attributes);
            }
        }
    }

private:
    const std::string* replacement(const Expr& expression) const {
        const auto key = name_key(expression);
        for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
            const auto found = scope->find(key);
            if (found == scope->end()) continue;
            return found->second.empty() ? nullptr : &found->second;
        }
        // Detached type requirements retain resolved local declaration keys,
        // even after traversal has left their original lexical block.
        if (const auto found = lifted_.find(key); found != lifted_.end())
            return &found->second;
        return nullptr;
    }

    template <typename Expression>
    void rewrite(std::shared_ptr<Expression>& expression) {
        if (!expression) return;
        auto copy = clone_expr(*expression);
        rewrite(copy);
        expression = std::move(copy);
    }

    void rewrite_type(const TypePtr& type) {
        if (!type || !rewritten_types_.insert(type.get()).second) return;
        rewrite(type->array_bound);
        if (auto* rare = type->rare.get()) {
            rewrite(rare->vector_bound);
            for (auto& request : rare->alignment_requests) rewrite(request);
        }
        rewrite_type(type->element);
        rewrite_type(type->pointee);
        if (type->function) {
            rewrite_type(type->function->result);
            for (const auto& parameter : type->function->parameters) {
                rewrite_type(parameter.type);
                rewrite_type(parameter.declared_array_type);
            }
        }
    }

    void rewrite_attributes(std::vector<Attribute>& attributes) {
        for (auto& attribute : attributes) {
            rewrite(attribute.expression_argument);
            for (const auto& binding : attribute.variadic_bindings) rewrite_type(binding.type);
        }
    }

    void rewrite(std::unique_ptr<Expr>& expression) {
        if (!expression) return;
        rewrite_type(expression->type);
        if (expression->kind == Expr::Kind::Name) {
            if (const auto* name = replacement(*expression)) {
                bind_exact_name(*expression, *name);
            }
        }
        rewrite(expression->left);
        rewrite(expression->right);
        rewrite(expression->third);
        for (auto& argument : expression->arguments) rewrite(argument);
        for (auto& argument : generic_arguments(*expression)) {
            rewrite_type(argument.type);
            rewrite(argument.value);
        }
        visit_initializer_children(
            *expression,
            [&](std::unique_ptr<Expr>& child) { rewrite(child); });
    }

    void rewrite(Statement& statement) {
        const bool scoped = statement.kind == Statement::Kind::Compound ||
                            statement.kind == Statement::Kind::For;
        if (scoped) scopes_.emplace_back();
        if (statement.kind == Statement::Kind::For && statement.first)
            rewrite(*statement.first);
        if (statement.declaration) {
            auto& declaration = *statement.declaration;
            if (declaration.storage_static) {
                const auto local_name = declaration.name;
                const auto lifted_name =
                    function_->name + "::$static" +
                    std::to_string(ordinal_++) + "::" + local_name;
                scopes_.back()[name_key(declaration)] = lifted_name;
                if (name_key(declaration).binding.kind == ValueBinding::Kind::Local)
                    lifted_[name_key(declaration)] = lifted_name;
                rewrite_type(declaration.type);
                rewrite_attributes(declaration.attributes);
                rewrite(declaration.initializer);
                auto object = std::make_unique<ObjectDecl>();
                object->location = declaration.location;
                object->name = lifted_name;
                object->source_unit = function_->source_unit;
                object->lexical_function = function_->function_scope;
                object->type = std::move(declaration.type);
                object->initializer = std::move(declaration.initializer);
                object->linkage = Linkage::Static;
                object->attributes = std::move(declaration.attributes);
                program_.objects.push_back(std::move(object));
                statement.declaration.reset();
                statement.kind = Statement::Kind::Empty;
            } else {
                rewrite_type(declaration.type);
                rewrite_attributes(declaration.attributes);
                rewrite(declaration.dynamic_array_bound);
                rewrite(declaration.initializer);
                scopes_.back()[name_key(declaration)] = {};
            }
        }
        rewrite(statement.expression);
        rewrite(statement.condition);
        for (auto& increment : statement.increments) rewrite(increment);
        if (statement.first && statement.kind != Statement::Kind::For)
            rewrite(*statement.first);
        for (auto& child : statement.statements) rewrite(*child);
        if (statement.second) rewrite(*statement.second);
        if (scoped) scopes_.pop_back();
    }

    Program& program_;
    FunctionDecl* function_{};
    unsigned ordinal_{};
    std::vector<NameMap<std::string>> scopes_;
    NameMap<std::string> lifted_;
    std::unordered_set<const Type*> rewritten_types_;
};

} // namespace

void lift_static_locals(Program& program, FunctionDecl& function) {
    StaticLocalLifter(program).run(function);
}

// The adapter supplies the rest of the destination interface: ABI,
// endpoints, result location, clobbers, and stack cleanup.
bool matches_adapter_signature(const FunctionDecl& source,
                           const FunctionType& destination) {
    if (source.variadic != destination.variadic ||
        source.parameters.size() != destination.parameters.size() ||
        !same_type(callable_result_type(source.return_type),
                   callable_result_type(destination.result))) {
        return false;
    }
    for (std::size_t index = 0; index < source.parameters.size(); ++index) {
        if (source.parameters[index].mode !=
                destination.parameters[index].mode ||
            !same_type(callable_parameter_type(source.parameters[index].type,
                                               source.parameters[index].mode),
                       callable_parameter_type(destination.parameters[index].type,
                                               destination.parameters[index].mode))) {
            return false;
        }
    }
    return true;
}

namespace {

class FunctionPointerAdapterLifter {
public:
    FunctionPointerAdapterLifter(Program& program,
                                 std::string_view default_abi)
        : program_(program), default_abi_(default_abi) {}

    void run() {
        const auto object_count = program_.objects.size();
        for (std::size_t index = 0; index < object_count; ++index) {
            caller_ = object_lexical_function(program_, *program_.objects[index]);
            source_unit_ = program_.objects[index]->source_unit;
            rewrite(program_.objects[index]->initializer,
                    program_.objects[index]->type);
        }
        const auto function_count = program_.functions.size();
        for (std::size_t index = 0; index < function_count; ++index) {
            caller_ = program_.functions[index].get();
            source_unit_ = caller_->source_unit;
            scopes_.clear();
            scopes_.emplace_back();
            for (const auto& parameter : caller_->parameters) {
                scopes_.back().emplace(name_key(parameter), parameter.type);
            }
            for (const auto& attribute : caller_->attributes)
                for (const auto& binding : attribute.variadic_bindings)
                    scopes_.back().emplace(name_key(binding), binding.type);
            if (caller_->body) rewrite(*caller_->body);
        }
        caller_ = nullptr;
        scopes_.clear();
    }

private:
    static const FunctionType* pointed_function(const TypePtr& type) {
        return type && type->kind == Type::Kind::Pointer && type->pointee &&
                       type->pointee->kind == Type::Kind::Function
                   ? type->pointee->function.get()
                   : nullptr;
    }

    static std::string explicit_abi(const FunctionDecl& function) {
        const auto* attribute = function.attribute("abi");
        if (!attribute || attribute->arguments.size() != 1) return {};
        return decode_string_literal(attribute->arguments.front())
            .value_or(std::string{});
    }

    // A dynamic function whose address becomes a pointer of exactly its own
    // interface with the selected registered ABI takes that ABI, so the
    // pointer designates the function itself, as C compilers give an
    // address-taken static function the platform's convention; other
    // interfaces still get adapters.
    void adopt_registered_abi(const FunctionDecl& source, const TypePtr& destination) {
        if (!source.definition() || source.linkage == Linkage::Global ||
            !explicit_abi(source).empty() ||
            !same_interface(source, default_abi_, destination)) {
            return;
        }
        for (auto& function : program_.functions) {
            if (function.get() != &source) continue;
            function->attributes.push_back(
                {"abi", {"\"" + default_abi_ + "\""}, source.location, true});
            return;
        }
    }

    // A non-dynamic function whose complete interface already matches the
    // destination keeps its own address.
    bool already_stable(const FunctionDecl& source,
                        const TypePtr& destination) const {
        const auto source_abi = explicit_abi(source);
        const bool dynamic = source.definition() && !source.variadic &&
                             source.linkage != Linkage::Global;
        if (dynamic && source_abi.empty()) return false;
        return same_interface(source, source_abi, destination);
    }

    // Whether SOURCE, with ABI SOURCE_ABI (the selected one when empty), has
    // exactly the interface that DESTINATION points to.
    bool same_interface(const FunctionDecl& source, std::string_view source_abi,
                        const TypePtr& destination) const {
        const auto canonical = [&](std::string_view abi) -> std::optional<std::string> {
            const auto effective = abi.empty() ? std::string_view(default_abi_) : abi;
            if (program_.canonical_callable_abi) return program_.canonical_callable_abi(effective);
            return std::string(effective);
        };
        auto own = source_function_type(source);
        auto wanted = clone_type(destination);
        const auto own_abi = canonical(source_abi);
        const auto wanted_abi = canonical(wanted->function->abi);
        if (!own_abi || !wanted_abi) return false;
        own->function->abi = *own_abi;
        wanted->function->abi = *wanted_abi;
        return compare_source_types(own, wanted) != TypeComparison::Different;
    }

    TypePtr lookup(const Expr& expression) const {
        const auto key = name_key(expression);
        for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
            const auto found = scope->find(key);
            if (found != scope->end()) return found->second;
        }
        if (const auto* object = resolve_object(program_, caller_, expression)) return object->type;
        return {};
    }

    template<class TypeOf>
    TypePtr infer_step(const Expr& expression, const TypeOf& type_of) const {
        switch (expression.kind) {
        case Expr::Kind::VoidValue: return builtin_type(BuiltinType::Void);
        case Expr::Kind::Quote: return {};
        case Expr::Kind::ByteSequence: return {};
        case Expr::Kind::Address:
            return expression.type;
        case Expr::Kind::Integer:
            return expression.evaluated_integer
                       ? builtin_type(expression.evaluated_integer->type)
                       : builtin_type(BuiltinType::I32);
        case Expr::Kind::Floating:
            return builtin_type(expression.text.ends_with("f32")
                                    ? BuiltinType::F32
                                    : BuiltinType::F64);
        case Expr::Kind::String:
            return pointer_type(builtin_type(BuiltinType::U8, true));
        case Expr::Kind::Character:
            return builtin_type(BuiltinType::U32);
        case Expr::Kind::Name:
            return lookup(expression);
        case Expr::Kind::Parenthesized:
            return expression.left ? type_of(*expression.left) : TypePtr{};
        case Expr::Kind::Cast:
        case Expr::Kind::CompoundLiteral:
            return expression.type;
        case Expr::Kind::Sizeof:
        case Expr::Kind::Alignof:
        case Expr::Kind::Offsetof:
            return builtin_type(BuiltinType::Uptr);
        case Expr::Kind::Unary: {
            const auto operand = expression.left ? type_of(*expression.left)
                                                 : TypePtr{};
            if (expression.text == "&" && operand) {
                return pointer_type(operand);
            }
            if (expression.text == "*" && operand &&
                operand->kind == Type::Kind::Pointer) {
                return operand->pointee;
            }
            if (expression.text == "!") return builtin_type(BuiltinType::Bool);
            return operand;
        }
        case Expr::Kind::Binary: {
            if (expression.text == "member" || expression.text == "pointer_member") {
                TypePtr owner;
                const auto* member = source_record_member(expression, program_,
                    [&](const Expr& operand) { return type_of(operand); }, &owner);
                if (!member || !member->type) return {};
                auto result = std::make_shared<Type>(
                    *member_storage_type(program_, member->type, owner->byte_order));
                result->is_const = result->is_const || owner->is_const;
                result->is_volatile = result->is_volatile || owner->is_volatile;
                return result;
            }
            if (expression.text == "index" && expression.left) {
                const auto aggregate = type_of(*expression.left);
                if (aggregate && aggregate->kind == Type::Kind::Pointer) {
                    return aggregate->pointee;
                }
                if (aggregate && (aggregate->kind == Type::Kind::Array || aggregate->kind == Type::Kind::Vector)) {
                    return qualified_element_type(aggregate);
                }
                // An unavailable element type stays unavailable. Falling back
                // through generic binary inference repeats the whole prefix.
                return {};
            }
            if (expression.text == "==" || expression.text == "!=" ||
                expression.text == "<" || expression.text == "<=" ||
                expression.text == ">" || expression.text == ">=" ||
                expression.text == "&&" || expression.text == "||") {
                return builtin_type(BuiltinType::Bool);
            }
            const auto left = expression.left ? type_of(*expression.left)
                                              : TypePtr{};
            const auto right = expression.right ? type_of(*expression.right)
                                                : TypePtr{};
            return same_type(left, right) ? left : (left ? left : right);
        }
        case Expr::Kind::Assign:
            return expression.left ? type_of(*expression.left) : TypePtr{};
        case Expr::Kind::Conditional: {
            const auto left = expression.right ? type_of(*expression.right)
                                               : TypePtr{};
            const auto right = expression.third ? type_of(*expression.third)
                                               : TypePtr{};
            if (left && right && (left->kind == Type::Kind::Pointer || right->kind == Type::Kind::Pointer))
                return conditional_pointer_type(left, right, *expression.right, *expression.third);
            return same_type(left, right) ? left : TypePtr{};
        }
        case Expr::Kind::AggregateInitializer:
            return {};
        case Expr::Kind::Call:
            if (expression.left &&
                expression.left->kind == Expr::Kind::Name) {
                if (const auto* function = resolve_function(
                        program_, caller_, *expression.left,
                        [](const FunctionDecl&) { return true; })) {
                    return function->return_type;
                }
            } else if (expression.left) {
                if (const auto signature = pointed_function(
                        type_of(*expression.left))) {
                    return signature->result;
                }
            }
            return {};
        }
        return {};
    }

    TypePtr infer(const Expr& expression) const {
        return classify_source_type(expression, false,
            [&](const Expr& source, bool, const auto& type_of) { return infer_step(source, type_of); },
            [] { return false; });
    }

    std::string make_adapter(const FunctionDecl& source,
                             const TypePtr& destination,
                             SourceLocation location) {
        const auto& signature = *destination->function;
        const auto adapter_abi = signature.abi.empty()
                                     ? default_abi_
                                     : signature.abi;
        // Spellings of one interface share an adapter, preserving address
        // identity across conversions.
        auto identity = clone_type(destination);
        if (program_.canonical_callable_abi)
            identity->function->abi =
                program_.canonical_callable_abi(adapter_abi).value_or(adapter_abi);
        const auto key = source.name + '#' +
                         (source.linkage == Linkage::Static ? source.source_unit : "") + '#' +
                         canonical_type_name(identity, TypeSpelling::Identity);
        if (const auto found = adapters_.find(key); found != adapters_.end()) {
            return found->second;
        }

        // Named after the function and the ABI it bridges to, as GCC names
        // a function's clones, so symbol tables show whose adapter it is.
        auto adapter = std::make_unique<FunctionDecl>();
        adapter->location = location;
        adapter->name = source.name + '.' + adapter_abi;
        if (const auto repeat = ordinals_[adapter->name]++; repeat != 0)
            adapter->name += '.' + std::to_string(repeat);
        adapter->source_unit = source.source_unit;
        adapter->adapted_function = &source;
        adapter->return_type = clone_type(signature.result);
        adapter->linkage = Linkage::Static;
        adapter->variadic = signature.variadic;
        adapter->attributes.push_back(
            {"abi", {"\"" + adapter_abi + "\""}, location});
        adapter->result_location = signature.result_location;
        if (!signature.clobbers.empty()) {
            Attribute clobber{"clobber", {}, location};
            for (const auto& resource : signature.clobbers)
                clobber.arguments.push_back("\"" + resource + "\"");
            adapter->attributes.push_back(std::move(clobber));
        }
        if (signature.stack_cleanup)
            adapter->attributes.push_back(
                {"stack_cleanup", {"\"" + *signature.stack_cleanup + "\""}, location});

        auto call = std::make_unique<Expr>();
        call->kind = Expr::Kind::Call;
        call->location = location;
        call->left = std::make_unique<Expr>();
        call->left->kind = Expr::Kind::Name;
        call->left->location = location;
        call->left->text = source.name;
        for (std::size_t index = 0; index < signature.parameters.size();
             ++index) {
            auto parameter = signature.parameters[index];
            parameter.name = "$argument." + std::to_string(index);
            parameter.location = location;
            adapter->parameters.push_back(parameter);
            auto argument = std::make_unique<Expr>();
            argument->kind = Expr::Kind::Name;
            argument->location = location;
            argument->text = parameter.name;
            auto context = std::make_shared<NameLookupContext>();
            context->kind = NameLookupContext::Kind::Local;
            context->value_binding = name_key(parameter).binding;
            argument->name_context = std::move(context);
            call->arguments.push_back(std::move(argument));
        }

        adapter->body = std::make_unique<Statement>();
        adapter->body->kind = Statement::Kind::Compound;
        adapter->body->location = location;
        const bool returns_void =
            signature.result &&
            signature.result->kind == Type::Kind::Builtin &&
            signature.result->builtin == BuiltinType::Void;
        if (returns_void) {
            auto invoke = std::make_unique<Statement>();
            invoke->kind = Statement::Kind::Expression;
            invoke->location = location;
            invoke->expression = std::move(call);
            adapter->body->statements.push_back(std::move(invoke));
            auto return_statement = std::make_unique<Statement>();
            return_statement->kind = Statement::Kind::Return;
            return_statement->location = location;
            adapter->body->statements.push_back(std::move(return_statement));
        } else {
            auto return_statement = std::make_unique<Statement>();
            return_statement->kind = Statement::Kind::Return;
            return_statement->location = location;
            return_statement->expression = std::move(call);
            adapter->body->statements.push_back(std::move(return_statement));
        }

        const auto name = adapter->name;
        adapters_.emplace(key, name);
        program_.functions.push_back(std::move(adapter));
        return name;
    }

    const FunctionDecl* named_function(const Expr& expression) const {
        if (expression.kind == Expr::Kind::Address && expression.rare->evaluated_address)
            return expression.rare->evaluated_address->function;
        if (expression.kind != Expr::Kind::Name) return nullptr;
        return resolve_function(program_, caller_, expression,
                                [](const FunctionDecl&) { return true; });
    }

    // The pointer to a named function's own interface, else null.
    TypePtr own_pointer_type(const Expr& expression) const {
        const auto* selected = &expression;
        while (selected->left && (selected->kind == Expr::Kind::Parenthesized ||
               (selected->kind == Expr::Kind::Unary && selected->text == "&")))
            selected = selected->left.get();
        const auto* source = named_function(*selected);
        return source ? pointer_type(source_function_type(*source)) : TypePtr{};
    }

    bool adapt(std::unique_ptr<Expr>& expression,
               const TypePtr& destination) {
        const auto* signature = pointed_function(destination);
        if (!expression || !signature) return false;
        if (expression->kind == Expr::Kind::Parenthesized &&
            expression->left) {
            return adapt(expression->left, destination);
        }
        if (expression->kind == Expr::Kind::Unary && expression->text == "&" &&
            expression->left) {
            return adapt(expression->left, destination);
        }
        const bool address = expression->kind == Expr::Kind::Address &&
                             expression->rare->evaluated_address;
        const auto* source = named_function(*expression);
        if (!source || evaluation_only(*source) || source->variadic ||
            !matches_adapter_signature(*source, *signature)) {
            return false;
        }
        adopt_registered_abi(*source, destination->pointee);
        if (already_stable(*source, destination->pointee)) return false;
        bind_exact_name(*expression, make_adapter(*source, destination->pointee,
                                                  expression->location));
        if (address) {
            expression->rare.edit().evaluated_address->function = resolve_function(
                program_, nullptr, expression->text,
                [](const FunctionDecl&) { return true; });
        }
        return true;
    }

    void rewrite(std::unique_ptr<Expr>& expression,
                 const TypePtr& destination = {}) {
        if (!expression) return;
        if (expression->kind == Expr::Kind::Address)
            (void)adapt(expression, expression->type);
        (void)adapt(expression, destination);
        // An implicit conversion to an embedded member's type becomes an
        // explicit cast, which static data and lowering apply.
        if (destination && destination->kind == Type::Kind::Pointer && expression->kind != Expr::Kind::Cast)
            if (const auto source = infer(*expression); source && source->kind == Type::Kind::Pointer)
                if (const auto embedded = embedded_pointer_conversion(program_, source, destination, false);
                    embedded && !embedded->path.ambiguous &&
                    !embedded_conversion_qualifier_error(*embedded, source, destination)) {
                    auto cast = std::make_unique<Expr>();
                    cast->kind = Expr::Kind::Cast;
                    cast->location = expression->location;
                    cast->type = clone_type(destination);
                    cast->left = std::move(expression);
                    expression = std::move(cast);
                    rewrite(expression->left);
                    return;
                }
        switch (expression->kind) {
        case Expr::Kind::Assign: {
            rewrite(expression->left);
            rewrite(expression->right,
                    expression->left ? infer(*expression->left) : TypePtr{});
            return;
        }
        case Expr::Kind::Conditional:
            // A conditional chooses no adapter: a named arm only decays to
            // its own stable pointer, and both arms must share one interface.
            rewrite(expression->left);
            rewrite(expression->right, own_pointer_type(*expression->right));
            rewrite(expression->third, own_pointer_type(*expression->third));
            return;
        case Expr::Kind::Cast:
            rewrite(expression->left, expression->type);
            return;
        case Expr::Kind::CompoundLiteral:
            if (expression->left) rewrite_initializer(*expression->left, expression->type);
            return;
        case Expr::Kind::AggregateInitializer:
            rewrite_initializer(*expression, destination);
            return;
        case Expr::Kind::Binary:
            if (expression->text == "==" || expression->text == "!=") {
                const auto left = expression->left ? infer(*expression->left) : TypePtr{};
                const auto right = expression->right ? infer(*expression->right) : TypePtr{};
                // A function designator compared with a typed callback needs
                // the same stable interface conversion as an initializer.
                // Otherwise the comparison observes the private implementation
                // address on one side and its ABI adapter on the other.
                rewrite(expression->left, pointed_function(right) ? right : TypePtr{});
                rewrite(expression->right, pointed_function(left) ? left : TypePtr{});
                return;
            }
            break;
        case Expr::Kind::Call: {
            const FunctionType* signature{};
            if (expression->left &&
                expression->left->kind == Expr::Kind::Name) {
                if (const auto* callee = resolve_function(
                        program_, caller_, *expression->left,
                        [](const FunctionDecl&) { return true; })) {
                    for (std::size_t index = 0;
                         index < expression->arguments.size(); ++index) {
                        rewrite(expression->arguments[index],
                                index < callee->parameters.size()
                                    ? callee->parameters[index].type
                                    : TypePtr{});
                    }
                } else {
                    for (auto& argument : expression->arguments) {
                        rewrite(argument);
                    }
                }
            } else if (expression->left) {
                signature = pointed_function(infer(*expression->left));
                for (std::size_t index = 0;
                     index < expression->arguments.size(); ++index) {
                    rewrite(expression->arguments[index],
                            signature && index < signature->parameters.size()
                                ? signature->parameters[index].type
                                : TypePtr{});
                }
            }
            rewrite(expression->left);
            for (auto& argument : generic_arguments(*expression)) {
                rewrite(argument.value);
            }
            return;
        }
        default:
            break;
        }
        rewrite(expression->left);
        rewrite(expression->right);
        rewrite(expression->third);
        for (auto& argument : expression->arguments) rewrite(argument);
        for (auto& argument : generic_arguments(*expression)) {
            rewrite(argument.value);
        }
    }

    // The element or member type a designator chain selects, if known.
    TypePtr designated_type(TypePtr type,
                            const std::vector<Expr::InitializerDesignator>& designators) const {
        for (const auto& designator : designators) {
            if (!type) return {};
            if (designator.kind == Expr::InitializerDesignator::Kind::Index) {
                type = type->kind == Type::Kind::Array ? qualified_element_type(type) : TypePtr{};
                continue;
            }
            const auto record = type->kind == Type::Kind::Record
                ? program_.record_definition(type->nominal_key()) : nullptr;
            if (!record) return {};
            const auto lookup = find_record_member(program_, *record, designator.member_name());
            type = lookup.member() ? lookup.member()->type : TypePtr{};
        }
        return type;
    }

    // Each entry of a brace list receives its element or member type, so a
    // function name in a table is adapted like any other initializer. As in
    // the initializer planner, the first designator of an entry sets the next
    // positional member, also for a chain such as `.a.first`.
    void rewrite_initializer(Expr& initializer, const TypePtr& destination) {
        const auto record = destination && destination->kind == Type::Kind::Record
            ? program_.record_definition(destination->nominal_key()) : nullptr;
        const auto named_members = [&](auto&& visit) {
            std::size_t logical = 0;
            for (const auto& member : record->members)
                if (member.initialized() && visit(member, logical++)) return;
        };
        std::optional<std::size_t> position = 0;
        for (auto& entry : initializer.initializer_entries) {
            for (auto& designator : entry.designators)
                for (auto* bound : designator.bounds()) rewrite(*bound);
            TypePtr target;
            if (!entry.designators.empty()) {
                target = designated_type(destination, entry.designators);
                position.reset();
                const auto& first = entry.designators.front();
                if (record && first.kind == Expr::InitializerDesignator::Kind::Member)
                    if (const auto selected = designated_position(program_, *record, first.member_name()))
                        position = *selected + 1;
            } else if (destination && destination->kind == Type::Kind::Array) {
                target = qualified_element_type(destination);
            } else if (is_scalar(destination)) {
                target = destination; // braces around a scalar's value
            } else if (record && position) {
                named_members([&](const RecordMemberDecl& member, std::size_t logical) {
                    if (logical != *position) return false;
                    target = member.type;
                    return true;
                });
                ++*position;
            }
            rewrite(entry.value, target);
        }
    }

    void rewrite(Statement& statement) {
        const bool scoped = statement.kind == Statement::Kind::Compound ||
                            statement.kind == Statement::Kind::For;
        if (scoped) scopes_.emplace_back();
        if (statement.declaration) {
            rewrite(statement.declaration->dynamic_array_bound);
            rewrite(statement.declaration->initializer,
                    statement.declaration->type);
            scopes_.back()[name_key(*statement.declaration)] =
                statement.declaration->type;
        }
        rewrite(statement.expression,
                statement.kind == Statement::Kind::Return && caller_
                    ? caller_->return_type
                    : TypePtr{});
        rewrite(statement.condition);
        for (auto& increment : statement.increments) rewrite(increment);
        if (statement.first) rewrite(*statement.first);
        for (auto& child : statement.statements) rewrite(*child);
        if (statement.second) rewrite(*statement.second);
        if (scoped) scopes_.pop_back();
    }

    Program& program_;
    std::string default_abi_;
    FunctionDecl* caller_{};
    std::string source_unit_;
    // Per source unit, so that one unit's adapters do not rename another's.
    std::unordered_map<std::string, std::uint64_t> ordinals_;
    std::unordered_map<std::string, std::string> adapters_;
    std::vector<NameMap<TypePtr>> scopes_;
};

} // namespace

void lift_function_pointer_adapters(Program& program,
                                    std::string_view default_abi) {
    FunctionPointerAdapterLifter(program, default_abi).run();
}

// A [[constructor]] or [[destructor]] function becomes the initializer of a
// static entry object of its table, a pointer to a function without
// parameters or result under the table's ABI, for which adapter lifting
// bridges another ABI. HIR places such objects in the table's section.
void lift_initializer_table_entries(Program& program, Diagnostics& diagnostics) {
    const auto table_abi = [&](const Attribute& attribute) -> const std::optional<std::string>& {
        return attribute.name == "constructor" ? program.constructor_abi
                                               : program.destructor_abi;
    };
    const auto available = [&](const Attribute& attribute) {
        if (table_abi(attribute)) return true;
        diagnostics.error(attribute.location,
            "the selected profile names no " + attribute.name + " table");
        return false;
    };
    for (const auto& object : program.objects)
        for (const auto& attribute : object->attributes)
            if (table_attribute(attribute.name)) (void)available(attribute);
    std::unordered_map<std::string, std::uint64_t> ordinals;
    std::vector<std::unique_ptr<ObjectDecl>> entries;
    for (auto& function : program.functions) {
        for (const auto& attribute : function->attributes) {
            if (!table_attribute(attribute.name) || !available(attribute)) continue;
            auto entry = std::make_unique<ObjectDecl>();
            entry->location = attribute.location;
            entry->name = "$" + attribute.name + '.' +
                std::to_string(stable_hash(function->source_unit)) + '.' +
                std::to_string(ordinals[function->source_unit]++);
            entry->source_unit = function->source_unit;
            entry->linkage = Linkage::Static;
            entry->type = pointer_type(function_type(
                builtin_type(BuiltinType::Void), {}, false, *table_abi(attribute)));
            entry->attributes.push_back(attribute);
            entry->initializer = std::make_unique<Expr>();
            entry->initializer->kind = Expr::Kind::Name;
            entry->initializer->location = function->location;
            bind_exact_name(*entry->initializer, function->name);
            entries.push_back(std::move(entry));
        }
        std::erase_if(function->attributes, [](const Attribute& attribute) {
            return table_attribute(attribute.name);
        });
    }
    for (auto& entry : entries) program.objects.push_back(std::move(entry));
}

namespace {

void collect_patch_expressions(const Expr& expression,
                               std::vector<const Expr*>& patches) {
    if (expression.kind == Expr::Kind::Call && expression.left &&
        expression.left->kind == Expr::Kind::Name &&
        expression.left->text == "$::patch") {
        patches.push_back(&expression);
    }
    if (expression.left) collect_patch_expressions(*expression.left, patches);
    if (expression.right) collect_patch_expressions(*expression.right, patches);
    if (expression.third) collect_patch_expressions(*expression.third, patches);
    for (const auto& argument : expression.arguments) {
        collect_patch_expressions(*argument, patches);
    }
    visit_initializer_children(expression, [&](const Expr& child) {
        collect_patch_expressions(child, patches);
    });
}

void collect_patch_expressions(const Statement& statement,
                               std::vector<const Expr*>& patches) {
    for (const auto& child : statement.statements) {
        collect_patch_expressions(*child, patches);
    }
    if (statement.declaration) {
        if (statement.declaration->dynamic_array_bound) {
            collect_patch_expressions(
                *statement.declaration->dynamic_array_bound, patches);
        }
        if (statement.declaration->initializer) {
            collect_patch_expressions(*statement.declaration->initializer,
                                      patches);
        }
    }
    if (statement.expression) {
        collect_patch_expressions(*statement.expression, patches);
    }
    if (statement.condition) {
        collect_patch_expressions(*statement.condition, patches);
    }
    for (const auto& increment : statement.increments)
        collect_patch_expressions(*increment, patches);
    if (statement.first) collect_patch_expressions(*statement.first, patches);
    if (statement.second) collect_patch_expressions(*statement.second, patches);
}

void resolve_raw_inline_expr(std::unique_ptr<Expr>& expression,
                             FunctionDecl& caller, Program& program,
                             Diagnostics& diagnostics) {
    if (!expression) return;
    if (expression->left) {
        resolve_raw_inline_expr(expression->left, caller, program, diagnostics);
    }
    if (expression->right) {
        resolve_raw_inline_expr(expression->right, caller, program, diagnostics);
    }
    if (expression->third) {
        resolve_raw_inline_expr(expression->third, caller, program, diagnostics);
    }
    for (auto& argument : expression->arguments) {
        resolve_raw_inline_expr(argument, caller, program, diagnostics);
    }
    visit_initializer_children(*expression,
        [&](std::unique_ptr<Expr>& child) {
            resolve_raw_inline_expr(child, caller, program, diagnostics);
        });
    if (expression->kind != Expr::Kind::Call || !expression->left ||
        expression->left->kind != Expr::Kind::Name) {
        return;
    }
    auto* callee = resolve_function(
        program, &caller, *expression->left,
        [](const FunctionDecl& candidate) {
            return candidate.attribute("raw_inline") != nullptr;
        });
    if (!callee) return;
    if (callee->parameters.size() != expression->arguments.size()) {
        diagnostics.error(expression->location,
                          "raw_inline argument count does not match '" +
                              callee->name + "'");
        return;
    }
    // Raw-compatible calls deliberately survive as structured AST until
    // target legalization.  Canonicalizing the source name here retains the
    // frontend's namespace/import resolution while allowing the raw backend
    // to clone the complete managed body (locals and control flow included)
    // under the naked caller's resource contract.
    bind_exact_name(*expression->left, callee->name);
}

void resolve_raw_inline_statement(Statement& statement, FunctionDecl& caller,
                                  Program& program, Diagnostics& diagnostics) {
    for (auto& child : statement.statements) {
        resolve_raw_inline_statement(*child, caller, program, diagnostics);
    }
    if (statement.declaration) {
        if (statement.declaration->dynamic_array_bound) {
            resolve_raw_inline_expr(statement.declaration->dynamic_array_bound,
                                    caller, program, diagnostics);
        }
        if (statement.declaration->initializer) {
            resolve_raw_inline_expr(statement.declaration->initializer,
                                    caller, program, diagnostics);
        }
    }
    if (statement.expression) {
        resolve_raw_inline_expr(statement.expression, caller, program,
                                diagnostics);
    }
    if (statement.condition) {
        resolve_raw_inline_expr(statement.condition, caller, program,
                                diagnostics);
    }
    for (auto& increment : statement.increments)
        resolve_raw_inline_expr(increment, caller, program, diagnostics);
    if (statement.first) {
        resolve_raw_inline_statement(*statement.first, caller, program,
                                     diagnostics);
    }
    if (statement.second) {
        resolve_raw_inline_statement(*statement.second, caller, program,
                                     diagnostics);
    }
}

} // namespace

bool expand_raw_inline(Program& program, Diagnostics& diagnostics) {
    for (const auto& function : program.functions) {
        if (!function->attribute("always_inline") && !function->attribute("raw_inline")) continue;
        std::vector<const Expr*> patches;
        if (function->body) {
            collect_patch_expressions(*function->body, patches);
        }
        const auto sink_patch = std::find_if(
            patches.begin(), patches.end(), [](const Expr* expression) {
                return expression->arguments.size() == 2;
            });
        if (function->attribute("always_inline") &&
            sink_patch != patches.end()) {
            diagnostics.error(
                (*sink_patch)->location,
                "always_inline function cannot contain a sink-bearing "
                "$::patch");
        }
        if (!function->attribute("raw_inline")) continue;
        if (sink_patch != patches.end()) {
            diagnostics.error(
                (*sink_patch)->location,
                "raw_inline function cannot contain a sink-bearing "
                "$::patch");
        }
        if (function->variadic) {
            diagnostics.error(function->location,
                              "raw_inline function cannot be variadic");
        }
        for (const auto& parameter : function->parameters) {
            if (parameter.mode != ParameterMode::In) {
                diagnostics.error(parameter.location,
                                  "raw_inline parameters must use 'in'");
            }
        }
    }
    for (auto& function : program.functions) {
        if ((!function->attribute("naked") &&
             !function->attribute("raw_inline")) ||
            !function->body) {
            continue;
        }
        resolve_raw_inline_statement(*function->body, *function, program,
                                     diagnostics);
    }
    return diagnostics.errors() == 0;
}

void StringPoolLifter::pointer_argument(std::unique_ptr<Expr>& expression,
                      const FunctionDecl* caller) {
    source_unit_ = caller ? caller->source_unit : std::string{};
    scope_ = caller ? caller->function_scope : nullptr;
    rewrite(expression);
}

// Lifts the strings that initialize pointers of the constant objects,
// so that their values hold relocatable string addresses.
void StringPoolLifter::constant_pointers() {
    const auto object_count = program_.objects.size();
    static_initializer_ = pointers_ = true;
    for (std::size_t index = 0; index < object_count; ++index) {
        auto* object = program_.objects[index].get();
        if (object->literal || constant_object_error(program_, *object)) continue;
        source_unit_ = object->source_unit;
        scope_ = object->lexical_function;
        rewrite(object->initializer, object->type);
    }
    static_initializer_ = pointers_ = false;
}

void StringPoolLifter::run() {
    const auto object_count = program_.objects.size();
    for (std::size_t index = 0; index < object_count; ++index) {
        auto* object = program_.objects[index].get();
        source_unit_ = object->source_unit;
        scope_ = object->lexical_function;
        static_initializer_ = true;
        rewrite(object->initializer, object->type);
    }
    static_initializer_ = false;
    for (auto& assertion : program_.static_assertions) {
        source_unit_.clear();
        scope_ = assertion.lexical_function;
        rewrite(assertion.condition);
    }
    for (auto& function : program_.functions) {
        source_unit_ = function->source_unit;
        scope_ = function->function_scope;
        if (function->body) rewrite(*function->body);
    }
}

// Unique in the group, and independent of other units' literals.
std::string StringPoolLifter::unit_ordinal(const std::string& unit) {
    return std::to_string(stable_hash(unit)) + '.' +
           std::to_string(program_.literal_ordinals[unit]++);
}

bool StringPoolLifter::u8_array_string(const TypePtr& type,
                            const std::unique_ptr<Expr>& initializer) {
    return type && type->kind == Type::Kind::Array && type->element &&
           type->element->kind == Type::Kind::Builtin &&
           type->element->builtin == BuiltinType::U8 && initializer &&
           initializer->kind == Expr::Kind::String;
}

void StringPoolLifter::rewrite(std::unique_ptr<Expr>& expression,
             const TypePtr& destination) {
    if (!expression) return;
    if (expression->kind == Expr::Kind::ByteSequence && expression->type) {
        if (static_initializer_) return;
        auto object = std::make_unique<ObjectDecl>();
        object->location = expression->location;
        object->source_unit = source_unit_.empty() && expression->location.file
            ? expression->location.file->source_unit_at(expression->location.line) : source_unit_;
        const auto name = "$value." + unit_ordinal(object->source_unit);
        object->name = name;
        object->type = clone_type(expression->type);
        object->type->is_const = true;
        object->initializer = std::move(expression);
        object->linkage = Linkage::Static;
        object->literal = true;
        program_.objects.push_back(std::move(object));
        expression = std::make_unique<Expr>();
        expression->kind = Expr::Kind::Name;
        expression->location = program_.objects.back()->location;
        bind_exact_name(*expression, name);
        return;
    }
    if (u8_array_string(destination, expression)) return;
    if (expression->kind == Expr::Kind::CompoundLiteral) {
        rewrite(expression->left, expression->type);
        return;
    }
    if (expression->kind == Expr::Kind::AggregateInitializer) {
        // A string in braces initializes a u8 array as the string alone does.
        if (destination && destination->kind == Type::Kind::Array &&
            unbrace_initializer(*expression, destination).value != expression.get()) return;
        std::size_t cursor{};
        for (auto& entry : expression->initializer_entries) {
            for (auto& designator : entry.designators) {
                for (auto* bound : designator.bounds()) rewrite(*bound);
            }
            // A base has the list's own type, as a u8 array's leading string does.
            if (entry.base || (&entry == &expression->initializer_entries.front() &&
                               entry.designators.empty() && u8_array_string(destination, entry.value))) {
                rewrite(entry.value, destination);
                continue;
            }
            const auto* first = entry.designators.empty()
                                    ? nullptr
                                    : &entry.designators.front();
            std::size_t selected = cursor;
            if (first && first->kind ==
                             Expr::InitializerDesignator::Kind::Index &&
                first->final_index() && first->final_index()->evaluated_integer &&
                first->final_index()->evaluated_integer->value.high == 0) {
                selected = static_cast<std::size_t>(
                    first->final_index()->evaluated_integer->value.low);
            } else if (first && first->kind ==
                                    Expr::InitializerDesignator::Kind::Member &&
                       destination &&
                       destination->kind == Type::Kind::Record) {
                if (const auto record = program_.record_definition(destination->nominal_key()))
                    if (const auto position = designated_position(program_, *record, first->member_name()))
                        selected = *position;
            }
            auto child = initializer_child_type(program_, destination,
                                                 first, selected);
            cursor = selected + 1;
            for (std::size_t index = first ? 1 : 0;
                 child && index < entry.designators.size(); ++index) {
                child = initializer_child_type(
                    program_, child, &entry.designators[index], 0);
            }
            rewrite(entry.value, child);
        }
        return;
    }
    // Only the strings a pointer takes directly.
    if (pointers_ && expression->kind != Expr::Kind::String) {
        if (!destination || destination->kind != Type::Kind::Pointer) return;
        if (expression->kind == Expr::Kind::Parenthesized) rewrite(expression->left, destination);
        else if (expression->kind == Expr::Kind::Cast && expression->type &&
                 expression->type->kind == Type::Kind::Pointer) rewrite(expression->left, expression->type);
        else if (expression->kind == Expr::Kind::Conditional) {
            rewrite(expression->right, destination);
            rewrite(expression->third, destination);
        }
        return;
    }
    if (pointers_ && (!destination || destination->kind != Type::Kind::Pointer)) return;
    if (expression->kind == Expr::Kind::String) {
        const auto* object = emitted_string(program_, expression->rare->literal_storage.get(), scope_.get());
        if (!object) object = &lift_string_object(program_, std::move(expression), source_unit_, scope_);
        expression = std::make_unique<Expr>();
        expression->kind = Expr::Kind::Name;
        expression->location = object->location;
        bind_exact_name(*expression, object->name);
        return;
    }
    rewrite(expression->left);
    rewrite(expression->right);
    rewrite(expression->third);
    for (auto& argument : expression->arguments) rewrite(argument);
    for (auto& argument : generic_arguments(*expression)) {
        rewrite(argument.value);
    }
    visit_initializer_children(
        *expression,
        [&](std::unique_ptr<Expr>& child) { rewrite(child); });
}

void StringPoolLifter::rewrite(Statement& statement) {
    if (statement.declaration) {
        rewrite(statement.declaration->dynamic_array_bound);
        rewrite(statement.declaration->initializer,
                statement.declaration->type);
    }
    rewrite(statement.expression);
    rewrite(statement.condition);
    for (auto& increment : statement.increments) rewrite(increment);
    if (statement.first) rewrite(*statement.first);
    for (auto& child : statement.statements) rewrite(*child);
    if (statement.second) rewrite(*statement.second);
}

void lift_string_literals(Program& program) {
    StringPoolLifter(program).run();
}

void CompoundLiteralLifter::run() {
    for (std::size_t index = 0; index < program_.objects.size(); ++index) {
        auto* object = program_.objects[index].get();
        file_scope_ = !object->lexical_function;
        source_unit_ = object->source_unit;
        rewrite(object->initializer, object->type);
    }
}

bool CompoundLiteralLifter::same_value_type(const TypePtr& literal, const TypePtr& destination) {
    if (!literal || !destination || literal->kind != destination->kind ||
        (literal->kind != Type::Kind::Record && literal->kind != Type::Kind::Vector &&
         !is_scalar(literal))) return false;
    auto left = without_alignment(literal), right = without_alignment(destination);
    left->is_const = left->is_volatile = right->is_const = right->is_volatile = false;
    return same_type(left, right);
}

std::optional<std::vector<CompoundLiteralLifter::Step>> CompoundLiteralLifter::steps(TypePtr type, const Expr::InitializerEntry& entry,
                                       std::size_t position) const {
    std::vector<Step> result;
    if (entry.designators.empty()) {
        if (type && type->kind == Type::Kind::Array) result.emplace_back(ArraySelection{position, position});
        else if (const auto record = type && type->kind == Type::Kind::Record
                     ? program_.record_definition(type->nominal_key()) : nullptr) {
            std::size_t logical{};
            for (const auto& member : record->members)
                if (member.initialized() && logical++ == position) result.emplace_back(&member);
        }
        if (result.empty()) return std::nullopt;
        return result;
    }
    for (const auto& designator : entry.designators) {
        if (!type) return std::nullopt;
        if (designator.kind == Expr::InitializerDesignator::Kind::Index) {
            if (type->kind != Type::Kind::Array) return std::nullopt;
            const auto bound = [](const Expr* value) -> std::optional<std::uint64_t> {
                if (value && value->evaluated_integer && value->evaluated_integer->value.high == 0)
                    return value->evaluated_integer->value.low;
                return {};
            };
            result.emplace_back(ArraySelection{bound(designator.index.get()), bound(designator.final_index())});
            type = type->element;
            continue;
        }
        const auto record = type->kind == Type::Kind::Record ? program_.record_definition(type->nominal_key()) : nullptr;
        const auto lookup = record ? find_record_member(program_, *record, designator.member_name()) : MemberLookup{};
        if (!lookup.member()) return std::nullopt;
        for (const auto* member : lookup.members) {
            result.emplace_back(member);
            type = member->type;
        }
    }
    return result;
}

// Whether a later entry of a list of `type` initializes a part of the
// destination of entry `index`, which is at `position`.
bool CompoundLiteralLifter::replaced_later(const Expr& list, std::size_t index, const TypePtr& type, std::size_t position) const {
    const auto mine = steps(type, list.initializer_entries[index], position);
    if (!mine) return false;
    for (auto later = index + 1; later < list.initializer_entries.size(); ++later) {
        if (list.initializer_entries[later].designators.empty()) continue;
        const auto theirs = steps(type, list.initializer_entries[later], 0);
        if (!theirs || theirs->size() <= mine->size()) continue;
        bool prefix = true;
        for (std::size_t step = 0; prefix && step < mine->size(); ++step) {
            const auto* a = std::get_if<ArraySelection>(&(*mine)[step]);
            const auto* b = std::get_if<ArraySelection>(&(*theirs)[step]);
            if (!a || !b) prefix = (*mine)[step] == (*theirs)[step];
            else prefix = (!a->first || !b->last || *a->first <= *b->last) &&
                          (!b->first || !a->last || *b->first <= *a->last);
        }
        if (prefix) return true;
    }
    return false;
}

void CompoundLiteralLifter::rewrite(std::unique_ptr<Expr>& expression, const TypePtr& destination) {
    if (!expression || expression->kind == Expr::Kind::Sizeof ||
        expression->kind == Expr::Kind::Alignof) return;
    if (expression->kind == Expr::Kind::Parenthesized) {
        // Parentheses keep the destination; a literal flattened inside
        // them is the destination's brace list.
        rewrite(expression->left, destination);
        if (expression->left && expression->left->kind == Expr::Kind::AggregateInitializer)
            expression = std::move(expression->left);
        return;
    }
    if (expression->kind == Expr::Kind::CompoundLiteral && expression->type && expression->left) {
        if (same_value_type(expression->type, destination)) {
            expression = std::move(expression->left);
            rewrite(expression, destination);
            return;
        }
        if (file_scope_) {
            auto object = std::make_unique<ObjectDecl>();
            object->location = expression->location;
            object->source_unit = source_unit_;
            object->name = "$compound." + std::to_string(stable_hash(source_unit_)) + '.' +
                std::to_string(program_.literal_ordinals[source_unit_]++);
            object->type = std::move(expression->type);
            object->initializer = std::move(expression->left);
            object->linkage = Linkage::Static;
            object->compound_literal = true;
            const auto name = object->name;
            program_.objects.push_back(std::move(object));
            expression = std::make_unique<Expr>();
            expression->kind = Expr::Kind::Name;
            expression->location = program_.objects.back()->location;
            bind_exact_name(*expression, name);
            return;
        }
    }
    if (expression->kind == Expr::Kind::AggregateInitializer) {
        std::size_t cursor{};
        for (std::size_t at = 0; at < expression->initializer_entries.size(); ++at) {
            auto& entry = expression->initializer_entries[at];
            const auto* first = entry.designators.empty() ? nullptr : &entry.designators.front();
            std::size_t selected = cursor;
            if (first && first->kind == Expr::InitializerDesignator::Kind::Index && first->final_index() &&
                first->final_index()->evaluated_integer && first->final_index()->evaluated_integer->value.high == 0)
                selected = static_cast<std::size_t>(first->final_index()->evaluated_integer->value.low);
            else if (first && first->kind == Expr::InitializerDesignator::Kind::Member &&
                     destination && destination->kind == Type::Kind::Record)
                if (const auto record = program_.record_definition(destination->nominal_key()))
                    if (const auto position = designated_position(program_, *record, first->member_name()))
                        selected = *position;
            auto child = initializer_child_type(program_, destination, first, selected);
            cursor = selected + 1;
            for (std::size_t index = first ? 1 : 0; child && index < entry.designators.size(); ++index)
                child = initializer_child_type(program_, child, &entry.designators[index], 0);
            for (auto& designator : entry.designators)
                for (auto* bound : designator.bounds()) rewrite(*bound);
            // A literal whose part a later entry replaces stays a value.
            const auto* literal = entry.value.get();
            while (literal && literal->kind == Expr::Kind::Parenthesized) literal = literal->left.get();
            const bool kept = literal && literal->kind == Expr::Kind::CompoundLiteral &&
                replaced_later(*expression, at, destination, selected);
            rewrite(entry.value, kept ? TypePtr{} : child);
        }
        return;
    }
    rewrite(expression->left);
    rewrite(expression->right);
    rewrite(expression->third);
    for (auto& argument : expression->arguments) rewrite(argument);
    for (auto& argument : generic_arguments(*expression)) rewrite(argument.value);
}

void lift_pointer_argument_strings(Program& program, std::unique_ptr<Expr>& expression,
                                   const FunctionDecl* caller) {
    StringPoolLifter(program).pointer_argument(expression, caller);
}

} // namespace cross
