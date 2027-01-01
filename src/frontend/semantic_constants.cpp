// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "frontend/semantic.hpp"
#include "frontend/semantic_constants.hpp"
#include "common/uint128.hpp"
#include "frontend/evaluation_task.hpp"
#include "frontend/intrinsic_constraints.hpp"
#include "frontend/semantic_attributes.hpp"
#include "frontend/semantic_clone.hpp"
#include "frontend/semantic_constraints.hpp"
#include "frontend/semantic_evaluator.hpp"
#include "frontend/semantic_generics.hpp"
#include "frontend/semantic_labels.hpp"
#include "frontend/semantic_lookup.hpp"
#include "frontend/semantic_values.hpp"
#include "frontend/semantic_warnings.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cross {

void Program::published_constant_name(const std::string& name) {
    if (!evaluation_constant_values) return;
    auto& revisions = evaluation_constant_values->revisions;
    if (const auto prior = revisions.find(name); prior != revisions.end())
        prior->second = evaluation_phase + 1;
}

template<class Key>
Evaluator::Cell* Evaluator::lookup_cell(const Key& key) {
    for (auto index = scopes_.size(); index > frame_base_;) {
        auto& scope = scopes_[--index];
        const auto found = scope.find(key);
        if (found != scope.end()) return &found->second;
    }
    return nullptr;
}

Evaluator::Cell* Evaluator::lookup_mutable(const Expr& expression) {
    if (scopes_.size() <= frame_base_) return nullptr;
    if (expression.name_context) {
        const auto& binding = expression.name_context->value_binding;
        if (binding.kind == ValueBinding::Kind::Local && binding.placement) {
            const auto at = expression.location;
            const auto* origin = at.file ? at.file->token_origin_at(at.offset) : nullptr;
            return lookup_cell(PlacedLocal{binding.placement.get(), binding.mark,
                                           origin ? origin->fresh.get() : nullptr});
        }
    }
    return lookup_cell(name_key(expression));
}

bool Evaluator::translation_cell(const Cell& cell, SourceLocation location) {
    if (!cell.type_only) return true;
    fail(location, "runtime local or parameter is not a translation-time value");
    return false;
}

bool Evaluator::readable_cell(const Cell& cell, SourceLocation location) {
    if (!translation_cell(cell, location)) return false;
    if (cell.storage) return true;
    if (!cell.initialized) {
        fail(location, "read of uninitialized value during translation-time evaluation");
        return false;
    }
    if (cell.value.type->is_volatile || cell.value.type->is_atomic) {
        fail(location, "volatile or atomic access is not permitted during translation-time evaluation");
        return false;
    }
    if (cell.value.extra().buffer && cell.value.extra().buffer->frozen) {
        fail(location, "buffer handle was used after freeze");
        return false;
    }
    return true;
}

EvaluationTask<std::optional<EvalValue>> Evaluator::read_cell_async(const Cell& cell, SourceLocation location) {
    if (!readable_cell(cell, location)) co_return std::nullopt;
    if (cell.storage) {
        EvalValue storage{UInt128{}, cell.value.type};
        storage.edit().object = cell.storage;
        co_return (co_await read_meta_pointer_async(object_pointer(storage), location));
    }
    if (cell.value.extra().object)
        co_return co_await read_meta_pointer_async(object_pointer(cell.value, meta_leaf_const(cell.value.type)), location);
    co_return cell.value;
}

// The value of the initializer of a constant object as an object of its type.
EvaluationTask<std::optional<EvalValue>> Evaluator::initial_value_async(const ObjectDecl& object, const Expr& initializer,
                                                             SourceLocation location) {
    auto type = object.type;
    if (type->kind == Type::Kind::Array && !type->lanes) co_await complete_initializer_extent_async(type);
    const auto* source = unbrace_initializer(initializer, type).value;
    if (!source || (type->kind == Type::Kind::Array && !type->lanes)) {
        fail(location, "constant object '" + object.name + "' has no complete translation-time value");
        co_return std::nullopt;
    }
    const bool bytes = type->kind == Type::Kind::Array && type->element &&
        type->element->kind == Type::Kind::Builtin && type->element->builtin == BuiltinType::U8;
    const bool provides_storage = has_attribute(object.attributes, "storage");
    if (source->kind == Expr::Kind::AggregateInitializer || is_scalar(type) ||
        (bytes && source->kind == Expr::Kind::String))
        co_return co_await initialize_object_async(initializer, type, nullptr, provides_storage);
    if (source->kind == Expr::Kind::ByteSequence && !source->type) {
        auto value = co_await new_object_async(type, location, true, provides_storage);
        if (!value || source->rare->string_value.size() != value->extra().object->data.size()) {
            fail(location, "materialized byte count does not match the u8 array bound");
            co_return std::nullopt;
        }
        value->extra().object->data = source->rare->string_value;
        co_return value;
    }
    auto value = co_await expression_async(*source);
    if (!value) co_return std::nullopt;
    if (bytes && value->extra().bytes) {
        auto object_value = co_await new_object_async(type, location, true, provides_storage);
        if (!object_value || value->extra().byte_length != object_value->extra().object->data.size()) {
            fail(location, "materialized byte count does not match the u8 array bound");
            co_return std::nullopt;
        }
        object_value->extra().object->data = value->extra().bytes->substr(value->extra().byte_offset, value->extra().byte_length);
        co_return object_value;
    }
    co_return co_await convert_async(*value, type, location);
}

// Whether a constant object's value depends on literals alone: an
// arithmetic scalar or array of them with literal bounds, initialized by
// numeric literals, strings for u8 arrays, operators, conversions to
// arithmetic types, conditions, braces, or a relocation-free image. No
// declaration, binding, layout, or lifting changes such a value.
bool Evaluator::literal_constant(const ObjectDecl& object) {
    const auto arithmetic = [](const TypePtr& type) {
        return (is_integer(type) || is_floating(type)) && !is_nominal(type);
    };
    bool bytes{};
    for (auto type = object.type;; type = type->element) {
        if (!type || type->array_bound || type->rare->vector_bound || !type->rare->alignment_requests.empty())
            return false;
        if (type->kind == Type::Kind::Array) continue;
        if (!arithmetic(type)) return false;
        bytes = type->builtin == BuiltinType::U8;
        break;
    }
    std::vector<const Expr*> pending{object.initializer.get()};
    while (!pending.empty()) {
        const auto* node = pending.back();
        pending.pop_back();
        if (!node) return false;
        switch (node->kind) {
        case Expr::Kind::Integer:
        case Expr::Kind::Floating:
        case Expr::Kind::Character:
            // A materialized enumerator keeps its enumeration's type.
            if (node->type && !arithmetic(node->type)) return false;
            break;
        case Expr::Kind::String:
            if (!bytes) return false;
            break;
        case Expr::Kind::ByteSequence:
            if (!node->rare->object_relocations.empty()) return false;
            break;
        case Expr::Kind::Cast:
            if (!arithmetic(node->type)) return false;
            pending.push_back(node->left.get());
            break;
        case Expr::Kind::Parenthesized:
            pending.push_back(node->left.get());
            break;
        case Expr::Kind::Unary:
        case Expr::Kind::Binary:
            if (!operator_arity(node->text, node->kind == Expr::Kind::Unary ? 1 : 2) &&
                node->text != "&&" && node->text != "||") return false;
            pending.push_back(node->left.get());
            if (node->kind == Expr::Kind::Binary) pending.push_back(node->right.get());
            break;
        case Expr::Kind::Conditional:
            pending.push_back(node->left.get());
            pending.push_back(node->right.get());
            pending.push_back(node->third.get());
            break;
        case Expr::Kind::AggregateInitializer:
            for (const auto& entry : node->initializer_entries) {
                pending.push_back(entry.value.get());
                for (const auto& designator : entry.designators)
                    if (designator.kind != Expr::InitializerDesignator::Kind::Index) return false;
                    else for (const auto* bound : designator.bounds()) pending.push_back(bound->get());
            }
            break;
        default:
            return false;
        }
    }
    return true;
}

// Whether an expression names a generic function or record instance,
// applies an operator that a binding may replace, or calls a function
// whose body may need either.
bool Evaluator::unprepared_syntax(const Expr& root) {
    std::vector<const Expr*> pending{&root};
    while (!pending.empty()) {
        const auto* node = pending.back();
        pending.pop_back();
        if (!node) continue;
        if (!node->rare->generic_arguments.empty() || node->rare->deferred_generic_signature ||
            node->kind == Expr::Kind::Call) return true;
        if ((node->kind == Expr::Kind::Unary || node->kind == Expr::Kind::Binary) &&
            operator_arity(node->text, node->kind == Expr::Kind::Unary ? 1 : 2)) return true;
        pending.push_back(node->left.get());
        pending.push_back(node->right.get());
        pending.push_back(node->third.get());
        for (const auto& argument : node->arguments) pending.push_back(argument.get());
        for (const auto& entry : node->initializer_entries) pending.push_back(entry.value.get());
    }
    return false;
}

bool Evaluator::reuse_published_value(const ConstantWork& work, const EvaluationConstantValues& cache,
                          std::uint64_t last_read) const {
    for (const auto& name : work.reads.names)
        if (cache.revisions.at(name) > last_read) return false;
    for (const auto& [object, warm] : work.warm) {
        const auto found = cache.values.find(object);
        if (found == cache.values.end() || cache.active.contains(object)) return false;
        if ((found->second.literal || found->second.phase == program_.evaluation_phase) != warm)
            return false;
    }
    // Preserve the cold read's charges. If a limit would be crossed,
    // execute it normally to diagnose the original instruction and stack.
    return steps_ <= step_limit() && work.steps <= step_limit() - steps_ &&
        work.memory <= program_.evaluation_limits.memory - meta_bytes_ - token_bytes_ &&
        work.peak_depth <= program_.evaluation_limits.depth - depth_ &&
        std::ranges::all_of(work.calls, [&](const auto& call) {
            return source_validated_.contains(call.first) == call.second;
        });
}

void Evaluator::include_constant_work(const ConstantWork* nested, bool cold) {
    if (!work_) return;
    if (!nested) {
        work_->reads.repeatable = false;
        return;
    }
    work_->reads.names.insert(nested->reads.names.begin(), nested->reads.names.end());
    if (!cold) return;
    work_->warm.insert(nested->warm.begin(), nested->warm.end());
    work_->calls.insert(nested->calls.begin(), nested->calls.end());
    work_->peak_depth = std::max(work_->peak_depth, depth_ + nested->peak_depth);
}

bool Evaluator::may_interpose(Linkage linkage) const {
    return resource_reporting_ == ResourceReporting::Speculative &&
           program_.evaluation_layout.interpose_globals && linkage == Linkage::Global;
}

bool Evaluator::default_visibility(const Attribute* visibility) {
    return !visibility || visibility->arguments.size() != 1 ||
           decode_string_literal(visibility->arguments.front()) == "default";
}

bool Evaluator::interposable(const ObjectDecl& object) const {
    return may_interpose(object.linkage) &&
           default_visibility(object_entity_attribute(program_, object, "visibility"));
}

bool Evaluator::interposable(const FunctionDecl& function) const {
    return may_interpose(function.linkage) &&
           default_visibility(function_entity_attribute(program_, function, "visibility"));
}

// Evaluate an initializer in the object's own scope and without the
// reader's invocation. A cycle through initializers is an error.
EvaluationTask<const EvalValue*> Evaluator::constant_value_async(const ObjectDecl& object, SourceLocation location) {
    // Required evaluation can already have cached the local initializer.
    // A runtime read through a folded call must still see the linked object.
    if (interposable(object)) {
        fail(location, "the loader can replace constant object '" + object.name + "'");
        co_return nullptr;
    }
    if (constant_phase_ != program_.evaluation_phase) {
        constant_values_.clear();
        constant_phase_ = program_.evaluation_phase;
    }
    if (const auto found = constant_values_.find(&object); found != constant_values_.end()) {
        if (work_) work_->reads.repeatable = false;
        co_return &found->second;
    }
    if (!program_.evaluation_constant_values)
        program_.evaluation_constant_values = std::make_shared<EvaluationConstantValues>();
    const auto shared = program_.evaluation_constant_values;
    if (shared->phase != program_.evaluation_phase) {
        std::erase_if(shared->values, [](const auto& entry) {
            return !entry.second.literal && !entry.second.work;
        });
        shared->phase = program_.evaluation_phase;
    }
    const auto found = shared->values.find(&object);
    // A later declaration of the object may still make it unreadable.
    const bool current = found != shared->values.end() && found->second.phase == program_.evaluation_phase;
    if (work_) {
        work_->reads.names.insert(object.name);
        work_->warm.try_emplace(&object, current || (found != shared->values.end() && found->second.literal));
    }
    if (current) {
        if (!found->second.literal) include_constant_work(found->second.work.get(), false);
        co_return &found->second.value;
    }
    if (const auto* reason = constant_object_error(program_, object)) {
        fail(location, "runtime/static storage cannot be read during translation-time evaluation: '" +
            object.name + "' " + reason);
        co_return nullptr;
    }
    if (found != shared->values.end()) {
        auto& entry = found->second;
        if (entry.literal || (entry.work && reuse_published_value(*entry.work, *shared, entry.phase))) {
            if (!entry.literal) {
                include_constant_work(entry.work.get(), true);
                steps_ += entry.work->steps;
                meta_bytes_ += entry.work->memory;
                for (const auto& [callee, warm] : entry.work->calls) source_validated_.insert(callee);
                for (const auto& [nested, warm] : entry.work->warm)
                    shared->values.at(nested).phase = program_.evaluation_phase;
            }
            entry.phase = program_.evaluation_phase;
            co_return &entry.value;
        }
        shared->values.erase(found);
    }
    const auto cycle = "the initializer of constant object '" + object.name + "' depends on its own value";
    if (!shared->active.insert(&object).second) {
        fail(location, cycle);
        co_return nullptr;
    }
    struct Active {
        EvaluationConstantValues& constants;
        const ObjectDecl* object;
        ~Active() { constants.active.erase(object); }
    } active{*shared, &object};
    const auto entry_depth = depth_;
    if (++depth_ > program_.evaluation_limits.depth) {
        fail_resource(location, depth_limit_note, "translation-time recursion depth exceeded " +
            std::to_string(program_.evaluation_limits.depth));
        --depth_;
        co_return nullptr;
    }
    const auto phase = program_.evaluation_phase;
    std::unique_ptr<ConstantWork> measured;
    if (program_.evaluation_prepare_expression) {
        measured = std::make_unique<ConstantWork>();
        measured->peak_depth = depth_;
        measured->reads.names.insert(object.name);
    }
    const auto start_steps = steps_;
    const auto start_memory = meta_bytes_;
    const auto start_tokens = token_bytes_;
    const auto warnings = diagnostics_.warnings();
    const auto functions = program_.functions.size();
    const auto records = program_.records.size();
    struct Recording {
        Evaluator& evaluator;
        ConstantWork* outer;
        ExpansionConstantReads* reads;
        ~Recording() {
            evaluator.work_ = outer;
            evaluator.program_.expansion_constant_reads = reads;
        }
    } recording{*this, std::exchange(work_, measured.get()),
        std::exchange(program_.expansion_constant_reads, measured ? &measured->reads : nullptr)};
    if (program_.evaluation_prepare_object) {
        const auto errors = diagnostics_.errors();
        const auto prepare = program_.evaluation_prepare_object;
        const bool prepared = co_await prepare.async(const_cast<ObjectDecl&>(object));
        if (!prepared) {
            fail(location, diagnostics_.errors() != errors
                ? "the initializer of constant object '" + object.name + "' is invalid" : cycle);
            --depth_;
            co_return nullptr;
        }
    }
    // A file-scope object's names resolve in its own source unit.
    auto* owner = object_lexical_function(program_, object);
    FunctionDecl unit;
    unit.source_namespace = namespace_prefix(object.name);
    unit.source_unit = object.source_unit;
    GenericExpansionState owner_scope;
    if (owner) collect_function_types(*owner, owner_scope);
    const auto previous_base = frame_base_;
    const auto* previous_function = current_function_;
    auto previous_namespace = std::move(current_namespace_);
    const bool previous_procedural = std::exchange(procedural_, false);
    auto previous_macro_context = std::move(macro_context_);
    auto previous_call_context = std::move(call_context_);
    auto previous_syntax_parse = std::exchange(syntax_parse_, {});
    frame_base_ = scopes_.size();
    current_function_ = owner ? owner : &unit;
    current_namespace_ = current_function_->source_namespace;
    push_source_types(owner_scope.local_types);
    call_stack_.push_back({object.name, location, true});
    // An expansion prepares the generic code and operator bindings of the
    // initializer in a copy.
    std::unique_ptr<Expr> prepared;
    std::optional<EvalValue> value;
    if (program_.evaluation_prepare_expression && unprepared_syntax(*object.initializer)) {
        prepared = clone_expr(*object.initializer);
        const auto prepare = program_.evaluation_prepare_expression;
        if (!(co_await prepare.async(prepared, current_function_, owner_scope.local_types))) prepared.reset();
        else value = co_await initial_value_async(object, *prepared, location);
    } else {
        value = co_await initial_value_async(object, *object.initializer, location);
    }
    call_stack_.pop_back();
    pop_scope();
    syntax_parse_ = std::move(previous_syntax_parse);
    call_context_ = std::move(previous_call_context);
    macro_context_ = std::move(previous_macro_context);
    procedural_ = previous_procedural;
    current_namespace_ = std::move(previous_namespace);
    current_function_ = previous_function;
    frame_base_ = previous_base;
    --depth_;
    if (!value) {
        if (recording.outer) recording.outer->reads.repeatable = false;
        co_return nullptr;
    }
    // A value with only relocatable addresses serves the other evaluators
    // of its phase.
    const bool relocatable = std::all_of(value->extra().object->pointers.begin(), value->extra().object->pointers.end(),
        [](const EvalBuffer::PointerObject& slot) {
            return slot.value->extra().address || slot.value->extra().label_address || slot.value->extra().string ||
                (slot.value->extra().meta_pointer && slot.value->extra().meta_pointer->constant_object);
        });
    work_ = recording.outer;
    if (relocatable && phase == program_.evaluation_phase) {
        const bool literal = literal_constant(object);
        if (measured && measured->reads.repeatable && warnings == diagnostics_.warnings() &&
            functions == program_.functions.size() && records == program_.records.size() &&
            start_tokens == token_bytes_) {
            measured->steps = steps_ - start_steps;
            measured->memory = meta_bytes_ - start_memory;
            measured->peak_depth -= entry_depth;
            for (const auto& name : measured->reads.names) shared->revisions.try_emplace(name, phase);
        } else measured.reset();
        include_constant_work(measured.get(), true);
        if (literal) measured.reset();
        co_return &shared->values.emplace(&object, EvaluationConstantValues::Value{
            std::move(*value), phase, literal, std::move(measured)}).first->second.value;
    }
    if (work_) work_->reads.repeatable = false;
    co_return &constant_values_.emplace(&object, std::move(*value)).first->second;
}

// A read-only pointer of type `type` to `offset` bytes into the value of
// a constant object. It remains that object's relocatable address.
EvaluationTask<std::optional<EvalValue>> Evaluator::constant_view_async(const ObjectDecl& object, std::int64_t offset,
                                                             TypePtr type, SourceLocation location) {
    const auto* value = co_await constant_value_async(object, location);
    if (!value) co_return std::nullopt;
    if (offset < 0 || static_cast<std::uint64_t>(offset) > value->extra().object->data.size()) {
        fail(location, "translation-time pointer is outside its constant object");
        co_return std::nullopt;
    }
    type = clone_type(type);
    type->pointee = clone_type(type->pointee);
    type->pointee->is_const = true;
    EvalValue view{UInt128{}, std::move(type)};
    EvalMetaPointer pointer;
    pointer.mutable_buffer = value->extra().object;
    pointer.view_length = value->extra().object->data.size();
    pointer.position = static_cast<std::size_t>(offset);
    pointer.constant_object = &object;
    view.edit().meta_pointer = std::move(pointer);
    co_return view;
}

// The view through which a pointer reads, if it is the address of a
// constant object.
EvaluationTask<std::optional<EvalValue>> Evaluator::constant_pointer_async(const EvalValue& pointer, SourceLocation location) {
    if (!pointer.extra().address || pointer.extra().address->kind != AddressConstant::Kind::Object ||
        !pointer.extra().address->object || !pointer.type || pointer.type->kind != Type::Kind::Pointer)
        co_return std::nullopt;
    co_return co_await constant_view_async(*pointer.extra().address->object, pointer.extra().address->addend,
                                           pointer.type, location);
}

EvaluationTask<std::optional<EvalValue>> Evaluator::lookup_nonlocal_async(const Expr& expression) {
    const auto& name = expression.text;
    const auto location = expression.location;
    if (const auto* object = resolve_object(program_, current_function_, expression);
        object && object->compound_literal && object->initializer && constant_object_error(program_, *object)) {
        // A read-only view of the initial value; its address stays symbolic.
        auto value = co_await compound_literal_async(object->type, *object->initializer);
        if (!value) co_return std::nullopt;
        auto pointer = object_pointer(*value);
        pointer.type->pointee->is_const = true;
        co_return (co_await read_meta_pointer_async(pointer, location));
    }
    if (expression.name_context && expression.name_context->label_address) {
        if (const auto* error = label_address_error(*expression.name_context->label_address)) {
            fail(location, error);
            co_return std::nullopt;
        }
        EvalValue value{UInt128{}, builtin_type(BuiltinType::Label)};
        value.edit().label_address = expression.name_context->label_address;
        co_return value;
    }
    auto found = resolve_enumerator(program_, current_function_, current_namespace_, expression);
    if (found && !found->enumerator->value && program_.evaluation_prepare_enumerator) {
        if (work_) work_->reads.repeatable = false;
        const Program::EnumerationPosition position{
            static_cast<std::size_t>(found->enumeration - program_.enumerations.data()),
            static_cast<std::size_t>(found->enumerator - found->enumeration->enumerators.data())};
        const bool prepared = co_await program_.evaluation_prepare_enumerator.async(position);
        found = prepared ? resolve_enumerator(program_, current_function_, current_namespace_, expression)
                         : std::nullopt;
    }
    if (found && found->enumerator->value) {
        co_return EvalValue{
            found->enumerator->value->value,
            enum_type(*found->enumeration)};
    }
    if (const auto known = predeclared_constant(program_, current_function_, current_namespace_, expression))
        co_return EvalValue{UInt128{*known}, builtin_type(BuiltinType::Bool)};
    const auto* object = resolve_object(program_, current_function_, expression);
    if (object && !constant_object_error(program_, *object)) {
        if (object->type->kind != Type::Kind::Array) {
            const auto view = co_await constant_view_async(*object, 0, pointer_type(object->type), location);
            if (!view) co_return std::nullopt;
            co_return co_await read_meta_pointer_async(*view, location);
        }
        // An array designates its first element by a relocatable address.
        EvalValue value{UInt128{}, expression_type(expression)};
        value.edit().address = AddressConstant{AddressConstant::Kind::Object, {}, object, nullptr, 0};
        co_return value;
    }
    if (pointer_resolver_) {
        auto source = clone_expr(expression);
        const auto type = expression_type(*source);
        if (object && object->type->kind != Type::Kind::Array) {
            fail(location, "runtime/static storage cannot be read during translation-time evaluation: '" +
                object->name + "' " + constant_object_error(program_, *object));
            co_return std::nullopt;
        }
        if (type && type->kind == Type::Kind::Pointer) {
            const bool function = direct_function(*source) != nullptr;
            auto value = co_await resolve_pointer_async(std::move(source), type);
            if (value) value->edit().function_designator = function;
            co_return value;
        }
    }
    if (auto label = resolve_label_constant(expression, current_function_, program_, nullptr,
            [&](SourceLocation at) { return step(at); })) {
        if (const auto* error = label_address_error(*label)) {
            fail(location, error);
            co_return std::nullopt;
        }
        if (!charge_meta_bytes(64 + label->global_name.size(), location)) co_return std::nullopt;
        EvalValue value{UInt128{}, builtin_type(BuiltinType::Label)};
        value.edit().label_address = std::move(label);
        co_return value;
    }
    fail(location, "expression is not a translation-time value: '" +
                   std::string(name) + "' has no value in this syntax context");
    co_return std::nullopt;
}

bool source_constant_candidate(const Expr& expression) {
    // Eligibility is independent of optional folding. This is not a proof:
    // the isolated sandbox must resolve a direct visible helper and evaluate
    // constant inputs without borrowing caller runtime cells. Its own local
    // storage/effects remain permitted. Keep this syntax walk off the native
    // stack, including nested helper arguments and literal aggregate inputs.
    std::vector<const Expr*> work{&expression};
    while (!work.empty()) {
        const auto* node = work.back();
        work.pop_back();
        if (!node) return false;
        if (node->evaluated_integer) continue;
        switch (node->kind) {
        case Expr::Kind::Integer:
        case Expr::Kind::Floating:
        case Expr::Kind::Character:
        case Expr::Kind::String:
        case Expr::Kind::Quote:
        case Expr::Kind::ByteSequence:
        case Expr::Kind::Address:
        case Expr::Kind::Name:
        case Expr::Kind::Sizeof:
        case Expr::Kind::Alignof:
        case Expr::Kind::Offsetof:
            break;
        case Expr::Kind::Parenthesized:
        case Expr::Kind::Cast:
            work.push_back(node->left.get());
            break;
        case Expr::Kind::Unary:
            if (node->text != "+" && node->text != "-" && node->text != "~" && node->text != "!" &&
                node->text != "&" && node->text != "*") return false;
            work.push_back(node->left.get());
            break;
        case Expr::Kind::Binary:
            work.push_back(node->right.get());
            work.push_back(node->left.get());
            break;
        case Expr::Kind::Conditional:
            work.push_back(node->third.get());
            work.push_back(node->right.get());
            work.push_back(node->left.get());
            break;
        case Expr::Kind::Call:
            // These existing required/type-only forms own their operand rules.
            if (atomic_builtin(*node) == AtomicBuiltin::IsLockFree ||
                (node->left && node->left->kind == Expr::Kind::Name &&
                 node->left->text == "$::eval" && node->arguments.size() == 1)) break;
            if (!node->left) return false;
            for (auto argument = node->arguments.rbegin(); argument != node->arguments.rend(); ++argument)
                work.push_back(argument->get());
            break;
        case Expr::Kind::AggregateInitializer:
            for (auto entry = node->initializer_entries.rbegin(); entry != node->initializer_entries.rend(); ++entry) {
                work.push_back(entry->value.get());
                for (auto designator = entry->designators.rbegin(); designator != entry->designators.rend(); ++designator)
                    if (designator->kind == Expr::InitializerDesignator::Kind::Index)
                        { work.push_back(designator->last_index.get()); work.push_back(designator->index.get()); }
            }
            break;
        default: return false;
        }
    }
    return true;
}

} // namespace cross
