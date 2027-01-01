// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "middle/hir.hpp"

#include "common/sample_profile.hpp"
#include "frontend/semantic.hpp"
#include "frontend/record_constraints.hpp"
#include "middle/initializer.hpp"
#include "model/model.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace cross::hir {

static bool marked(const Function& function, std::string_view name) {
    return (function.definition && function.definition->attribute(name)) ||
        std::ranges::any_of(function.declarations, [name](const FunctionDecl* decl) {
            return decl->attribute(name) != nullptr;
        });
}

bool Function::noreturn() const { return marked(*this, "noreturn"); }
bool Function::returns_twice() const { return marked(*this, "returns_twice"); }

namespace {

std::string decode_attribute_string(const Attribute* attribute) {
    if (!attribute || attribute->arguments.size() != 1) return {};
    return decode_string_literal(attribute->arguments.front()).value_or(std::string{});
}

std::string sanitize(std::string_view text) {
    std::string result;
    for (const char ch : text) {
        const bool safe = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                          (ch >= '0' && ch <= '9');
        result.push_back(safe ? ch : '_');
    }
    return result;
}

std::uint64_t stable_hash(std::string_view text) {
    std::uint64_t value = 1469598103934665603ULL;
    for (const char ch : text) {
        value ^= static_cast<unsigned char>(ch);
        value *= 1099511628211ULL;
    }
    return value;
}

std::string entity_key(Linkage linkage, std::string_view source_unit,
                       std::string_view name) {
    if (linkage != Linkage::Static) return std::string(name);
    return std::string(source_unit) + '\n' + std::string(name);
}

std::string_view parameter_mode_name(ParameterMode mode) {
    switch (mode) {
    case ParameterMode::In: return "in";
    case ParameterMode::Out: return "out";
    case ParameterMode::InOut: return "inout";
    }
    return {};
}

// Gensym link stems number the expansions of each source unit from one in
// expansion order, so that one unit's expansions never rename another's
// symbols.
using FreshRanks = std::map<std::pair<std::string, std::uint64_t>, std::uint64_t>;

std::string fresh_link_stem(const FreshIdentifier& fresh, const FreshRanks& ranks) {
    auto local = fresh;
    if (const auto found = ranks.find({fresh.source_unit, fresh.expansion.value});
        found != ranks.end()) local.expansion = {found->second};
    return fresh_identifier_link_stem(local);
}

std::string model_entity_name(std::string_view qualified_name, const FreshIdentifier* fresh,
                              const FreshRanks& ranks) {
    if (!fresh) return std::string(qualified_name);
    // A private identifier is reusable in distinct lexical namespaces. Its
    // opaque leaf identity must not erase the enclosing entity placement from
    // the name passed to the selected model (or private-symbol serializer).
    const auto separator = qualified_name.rfind("::");
    auto result = separator == std::string_view::npos ? std::string{}
        : std::string(qualified_name.substr(0, separator + 2));
    result += fresh_link_stem(*fresh, ranks);
    return result;
}

// Adds `base`, or the first free name `base.N`, to `names`; returns N or 0.
std::uint32_t first_free_name(std::unordered_set<std::string>& names, const std::string& base) {
    std::uint32_t ordinal = 0;
    auto name = base;
    while (!names.insert(name).second) name = base + '.' + std::to_string(++ordinal);
    return ordinal;
}

// The internal symbol of a compilation-group entity. A named group's symbols
// carry its name, so several groups in one object keep them apart.
std::string group_symbol(const CompilerOptions& options, std::string_view name) {
    return "__cross_group_" + (options.group.empty() ? std::string{} : options.group + '.') +
           sanitize(name);
}

std::string resolved_link_name(const FunctionDecl& function,
                               const CompilerOptions& options, const FreshRanks& ranks) {
    if (const auto exact = decode_attribute_string(function.attribute("link_name"));
        !exact.empty()) return exact;
    const auto model_name = model_entity_name(function.name, function.fresh.get(), ranks);
    if (function.linkage == Linkage::Global ||
        (function.linkage != Linkage::Static && !function.definition())) {
        std::vector<ManglingParameter> parameters;
        parameters.reserve(function.parameters.size());
        for (const auto& parameter : function.parameters) {
            parameters.push_back(
                {.spelling = canonical_type_name(
                     callable_parameter_type(parameter.type, parameter.mode)),
                 .mode = std::string(parameter_mode_name(parameter.mode))});
        }
        return encode_model_link_name(
            {.qualified_name = model_name,
             .kind = "function",
             .result = canonical_type_name(callable_result_type(function.return_type)),
             .parameters = parameters,
             .variadic = function.variadic},
            false, options.mangling);
    }
    if (const auto local = encode_model_local_name(
            {.qualified_name = model_name,
             .kind = "function",
             .result = canonical_type_name(callable_result_type(function.return_type)),
             .parameters = {},
             .variadic = function.variadic},
            options.mangling)) {
        return *local;
    }
    if (function.linkage == Linkage::Static) {
        return "__cross_static_" + std::to_string(stable_hash(function.source_unit)) + '_' +
               sanitize(model_name);
    }
    return group_symbol(options, model_name);
}

const Attribute* object_attribute(const ObjectDecl& object, std::string_view name) {
    for (const auto& attribute : object.attributes) {
        if (attribute.name == name) return &attribute;
    }
    return nullptr;
}

// Whether the entity is a definition that is not global and has no explicit
// name, so that its link name may repeat. An undefined reference keeps the
// name under which another group or object defines the entity.
template <typename Entity>
bool has_repeatable_name(const Entity& entity) {
    if (entity.linkage == Linkage::Global || !(entity.definition || entity.alias_target)) return false;
    const auto* declaration = entity.definition ? entity.definition : entity.declarations.back();
    if constexpr (requires { declaration->attribute("link_name"); })
        return decode_attribute_string(declaration->attribute("link_name")).empty();
    else
        return decode_attribute_string(object_attribute(*declaration, "link_name")).empty();
}

std::string resolved_link_name(const ObjectDecl& object,
                               const CompilerOptions& options, const FreshRanks& ranks) {
    if (const auto exact = decode_attribute_string(object_attribute(object, "link_name"));
        !exact.empty()) return exact;
    const auto model_name = model_entity_name(object.name, object.fresh.get(), ranks);
    if (object.linkage == Linkage::Global ||
        (object.linkage != Linkage::Static && !object.initializer)) {
        return encode_model_link_name(
            {.qualified_name = model_name,
             .kind = "object",
             .result = canonical_type_name(object.type),
             .parameters = {},
             .variadic = false},
            false, options.mangling);
    }
    if (const auto local = encode_model_local_name(
            {.qualified_name = model_name,
             .kind = "object",
             .result = canonical_type_name(object.type),
             .parameters = {},
             .variadic = false},
            options.mangling)) {
        return *local;
    }
    if (object.linkage == Linkage::Static) {
        return "__cross_static_" + std::to_string(stable_hash(object.source_unit)) + '_' +
               sanitize(model_name);
    }
    return group_symbol(options, model_name);
}

std::vector<std::string> decoded_clobbers(const FunctionDecl& function) {
    std::vector<std::string> result;
    for (const auto& attribute : function.attributes) {
        if (attribute.name != "clobber") continue;
        for (const auto& argument : attribute.arguments) {
            if (const auto value = decode_string_literal(argument)) result.push_back(*value);
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

TypePtr variadic_state_type(std::string_view spelling) {
    unsigned pointers{};
    while (spelling.ends_with('*')) {
        ++pointers;
        spelling.remove_suffix(1);
    }
    const auto kind = builtin_kind(spelling);
    if (!kind) return {};
    auto result = builtin_type(*kind);
    while (pointers-- != 0) result = pointer_type(result);
    return result;
}

std::string source_namespace(std::string_view name) {
    const auto separator = name.rfind("::");
    return separator == std::string_view::npos
               ? std::string{}
               : std::string(name.substr(0, separator));
}

enum class LayoutViewCoverage { PendingAllowed, Complete, Closed };

// Resolves each by-value record of the graph once per call, so a changed
// provider, owner or completeness is always observed. Closed stops at a
// complete record: an extended view completed its members with it.
bool layout_view_matches_records(const Module& module, const Program& program,
                                 const TypePtr& source, LayoutViewCoverage coverage) {
    if (module.address_bits != program.address_bits) return false;
    // Holding each definition keeps the member types on the work list alive.
    std::vector<std::shared_ptr<const RecordDecl>> definitions;
    std::vector<const cross::Type*> work{source.get()};
    std::vector<bool> visited(module.records.size());
    std::unordered_set<NominalTypeKey, NominalTypeKeyHash> uncached;
    while (!work.empty()) {
        const auto* type = work.back();
        work.pop_back();
        if (!type) continue;
        if (type->kind == cross::Type::Kind::Array || type->kind == cross::Type::Kind::Vector) {
            work.push_back(type->element.get());
        } else if (type->kind == cross::Type::Kind::Record) {
            const auto key = type->nominal_key();
            if (key.identity && key.identity->function_scope &&
                (!module.evaluation_layout_scope ||
                 module.evaluation_layout_scope != program.evaluation_layout_scope)) return false;
            const auto* cached = module.record(key);
            if (cached ? visited[cached->id.value] : !uncached.insert(key).second) continue;
            if (cached) visited[cached->id.value] = true;
            auto definition = program.record_definition(key);
            if (!definition) return false;
            if (coverage != LayoutViewCoverage::PendingAllowed && (!cached || !cached->complete)) return false;
            if (cached && cached->complete && cached->definition != definition.get()) return false;
            if (coverage == LayoutViewCoverage::Closed) continue;
            for (const auto& member : definition->members) work.push_back(member.type.get());
            definitions.push_back(std::move(definition));
        }
        // The layout of a pointer does not depend on its pointee's shape.
    }
    return true;
}

// Windows compilers place bit-fields by Microsoft's rules, others by those of
// System V, unless the option decides.
bool uses_microsoft_bit_fields(const CompilerOptions& options) {
    const auto* option = find_resolved_option(options, "m.ms-bitfields");
    return option && option->origin != OptionOrigin::Default ? std::get<bool>(option->value)
        : format_for_triple(options.target) == ObjectFormat::Coff;
}

class Builder {
public:
    Builder(Program& program, const CompilerOptions& options,
            const TargetInfo& target, Diagnostics& diagnostics,
            Module seed = {}, RecordSourceProofs* proofs = nullptr)
        : program_(program), options_(options), target_(target), diagnostics_(diagnostics),
          record_source_proofs_(proofs ? proofs : &own_record_source_proofs_),
          microsoft_bit_fields_(uses_microsoft_bit_fields(options)) {
        if (seed.evaluation_layout_scope && seed.evaluation_layout_scope == program_.evaluation_layout_scope) {
            module_ = std::move(seed);
            seeded_records_ = module_.records.size();
            return;
        }
        module_.evaluation_layout_scope = program_.evaluation_layout_scope;
        const auto* abi = find_abi(target_, options_.abi, options_.target);
        if (abi) module_.default_abi = abi->id;
        // Resolve through the registry: a name shared by several address
        // models denotes the entry of this target triple.
        const auto add_abi_name = [&](const std::string& name) {
            if (const auto* entry = find_abi(target_, name, options_.target))
                module_.abi_names.emplace(name, entry->id);
        };
        for (const auto& entry : model_registry().abis()) {
            if (entry.architecture != target_.architecture) continue;
            add_abi_name(entry.canonical_name);
            for (const auto& alias : entry.aliases) add_abi_name(alias);
        }
        module_.abi_names["default"] = module_.default_abi;
        module_.address_bits = abi && abi->address_bits != 0
                                   ? abi->address_bits
                                   : 64U;
        module_.natural_alignment_limit =
            abi ? abi->natural_alignment_limit : 0U;
        module_.vector_alignment_limit =
            abi ? abi->vector_alignment_limit : 0U;
        module_.has_sample_profile = !options_.profile_sample_use.empty();
        if (options_.section_group) module_.first_patch_identity = options_.section_group << 20;
        for (unsigned kind = static_cast<unsigned>(BuiltinType::Void);
             kind <= static_cast<unsigned>(BuiltinType::Label); ++kind) {
            (void)intern_type(builtin_type(static_cast<BuiltinType>(kind)));
        }
    }

    ContinuationTask<Module> run_async() {
        validate_target_types();
        collect_record_shells();
        co_await finish_records_async();
        if (resource_failed()) co_return std::move(module_);
        collect_functions();
        if (resource_failed()) co_return std::move(module_);
        collect_objects();
        if (resource_failed()) co_return std::move(module_);
        co_await finish_functions_async();
        if (resource_failed()) co_return std::move(module_);
        finish_global_labels();
        co_await finish_objects_async();
        if (resource_failed()) co_return std::move(module_);
        finish_symbol_indirections();
        co_await finish_patch_sink_indices_async();
        if (resource_failed()) co_return std::move(module_);
        number_local_names();
        diagnose_symbol_collisions();
        co_return std::move(module_);
    }

    ContinuationTask<Module> constant_context_async(ConstantContextProofs* proofs) {
        constant_context_proofs_ = proofs;
        if (proofs && program_.evaluation_prepare_type) proofs->reusable = false;
        collect_record_shells();
        co_await finish_records_async();
        if (resource_failed()) co_return std::move(module_);
        collect_functions(true);
        if (resource_failed()) co_return std::move(module_);
        collect_objects(true);
        if (resource_failed()) co_return std::move(module_);
        co_await finish_functions_async();
        if (resource_failed()) co_return std::move(module_);
        co_await finish_objects_async();
        co_return std::move(module_);
    }

    ContinuationTask<Module> record_layout_context_async() {
        collect_record_shells();
        co_await finish_records_async();
        co_return std::move(module_);
    }

    ContinuationTask<Module> required_layout_context_async(TypePtr type, EvaluationLayoutKind kind) {
        // Interning creates the shells of the records this query reaches;
        // layout resolves their definitions.
        required_layout_query_ = true;
        // Nested source probes replace the dynamically scoped callback. Keep
        // this callable alive until its continuation has fully returned.
        const auto prepare = program_.evaluation_prepare_layout;
        if (prepare && !(co_await prepare.async(type, kind)))
            co_return std::move(module_);
        if (resource_failed()) co_return std::move(module_);
        if (kind == EvaluationLayoutKind::Alignment)
            (void)co_await required_alignment_async(type, {});
        else if (co_await resolve_member_bounds_async(type, {}, true))
            (void)co_await storage_layout_async(intern_type(type), {});
        co_return std::move(module_);
    }

    void validate_target_types() {
        // Parameter adjustment does not apply to results. Check the
        // resolved type, including typedefs and nested function pointers.
        const auto result = [&](const TypePtr& type, SourceLocation location) {
            if (!type) return;
            if (type->kind == cross::Type::Kind::Function || type->kind == cross::Type::Kind::Array)
                diagnostics_.error(location, "a function cannot return a function or array by value");
        };
        std::unordered_set<const cross::Type*> visited;
        std::unordered_set<std::string> reported;
        std::vector<const Expr*> retained_bounds;
        const auto type = [&](const auto& self, const TypePtr& source,
                              SourceLocation fallback) -> void {
            if (!source || !visited.insert(source.get()).second) return;
            if (source->array_bound) retained_bounds.push_back(source->array_bound.get());
            if (source->rare->vector_bound) retained_bounds.push_back(source->rare->vector_bound.get());
            if (target_.max_source_integer_vector_lane_bits &&
                source->kind == cross::Type::Kind::Vector && is_integer(source->element)) {
                const auto& lane = source->element;
                const auto bits = lane->builtin == BuiltinType::Iptr || lane->builtin == BuiltinType::Uptr
                    ? module_.address_bits : type_bits(lane);
                if (bits > *target_.max_source_integer_vector_lane_bits) {
                    const auto location = source->rare->vector_bound
                        ? source->rare->vector_bound->location : fallback;
                    diagnostics_.error(location, std::string(target_.architecture) +
                        " does not support " + std::to_string(bits) + "-bit integer vector lanes");
                }
            }
            for (const auto& request : source->rare->alignment_requests) retained_bounds.push_back(request.get());
            if (source->rare->pending_address_space) {
                diagnostics_.error(source->rare->pending_address_space->second,
                                   "address_space requires a pointer declarator");
            }
            if (source->kind == cross::Type::Kind::Pointer) {
                if (const auto issue = address_space_type_error(target_, source->address_space)) {
                    const auto location =
                        source->rare->address_space_location.valid()
                            ? source->rare->address_space_location
                            : fallback;
                    const auto key =
                        std::to_string(reinterpret_cast<std::uintptr_t>(
                            location.file)) + ':' +
                        std::to_string(location.offset) + ':' +
                        std::to_string(source->address_space);
                    if (reported.insert(key).second) {
                        diagnostics_.error(location, *issue);
                    }
                }
                if (const auto* space = model_address_space(source->address_space);
                    space && (space->pointer_bits > module_.address_bits ||
                              !fits_unsigned(UInt128{space->base}, module_.address_bits))) {
                    diagnostics_.error(source->rare->address_space_location.valid() ? source->rare->address_space_location : fallback,
                        "address_space model '" + space->canonical_name + "' exceeds the selected address width");
                }
                self(self, source->pointee, fallback);
            } else if (source->kind == cross::Type::Kind::Array ||
                       source->kind == cross::Type::Kind::Vector) {
                self(self, source->element, fallback);
            } else if (source->kind == cross::Type::Kind::Function &&
                       source->function) {
                result(source->function->result, fallback);
                self(self, source->function->result, fallback);
                for (const auto& parameter : source->function->parameters) {
                    self(self, parameter.type, parameter.location);
                    self(self, parameter.declared_array_type, parameter.location);
                }
            }
        };
        const auto expression = [&](const auto& self,
                                    const Expr* source) -> void {
            if (!source) return;
            type(type, source->type, source->location);
            self(self, source->left.get());
            self(self, source->right.get());
            self(self, source->third.get());
            for (const auto& argument : source->arguments)
                self(self, argument.get());
            for (const auto& argument : source->rare->generic_arguments) {
                type(type, argument.type, source->location);
                self(self, argument.value.get());
            }
            for (const auto& entry : source->initializer_entries) {
                for (const auto& designator : entry.designators)
                    self(self, designator.index.get());
                self(self, entry.value.get());
            }
        };
        const auto attributes = [&](const std::vector<Attribute>& values) {
            for (const auto& attribute : values) {
                expression(expression,
                           attribute.expression_argument.get());
                for (const auto& binding : attribute.variadic_bindings)
                    type(type, binding.type, attribute.location);
            }
        };
        const auto statement = [&](const auto& self,
                                   const Statement* source) -> void {
            if (!source) return;
            attributes(source->attributes);
            if (source->declaration) {
                type(type, source->declaration->type,
                     source->declaration->location);
                attributes(source->declaration->attributes);
                expression(expression,
                           source->declaration->dynamic_array_bound.get());
                expression(expression,
                           source->declaration->initializer.get());
            }
            expression(expression, source->expression.get());
            expression(expression, source->condition.get());
            for (const auto& increment : source->increments) expression(expression, increment.get());
            self(self, source->first.get());
            self(self, source->second.get());
            for (const auto& child : source->statements)
                self(self, child.get());
        };
        for (const auto& record : program_.records) {
            attributes(record.attributes);
            for (const auto& member : record.members) {
                type(type, member.type, member.location);
                attributes(member.attributes);
                expression(expression, member.bit_width.get());
            }
        }
        for (const auto& enumeration : program_.enumerations) {
            attributes(enumeration.attributes);
            for (const auto& item : enumeration.enumerators)
                expression(expression, item.initializer.get());
        }
        for (const auto& assertion : program_.static_assertions)
            expression(expression, assertion.condition.get());
        for (const auto& label : program_.global_labels)
            attributes(label.attributes);
        for (const auto& function : program_.functions) {
            result(function->return_type, function->name_location.valid() ? function->name_location : function->location);
            type(type, function->return_type, function->location);
            for (const auto& requirement : function->required_types) {
                type(type, requirement.type, requirement.location);
                type(type, requirement.compatible_with, requirement.location);
            }
            for (const auto& parameter : function->parameters) {
                type(type, parameter.type, parameter.location);
                type(type, parameter.declared_array_type, parameter.location);
            }
            for (const auto& parameter : function->generic_parameters)
                type(type, parameter.value_type, function->location);
            attributes(function->attributes);
            statement(statement, function->body.get());
        }
        for (const auto& object : program_.objects) {
            type(type, object->type, object->location);
            attributes(object->attributes);
            expression(expression, object->initializer.get());
        }
        for (const auto& requirement : program_.required_types) {
            type(type, requirement.type, requirement.location);
            type(type, requirement.compatible_with, requirement.location);
        }
        while (!retained_bounds.empty()) {
            const auto* bound = retained_bounds.back();
            retained_bounds.pop_back();
            expression(expression, bound);
        }
    }

private:
    // Object-producing required values must not rebuild the same record graph
    // through member/initializer services independently of their sizeof view.
    // A nominal key alone does not identify invocation-private prepared layout.
    bool share_layout_type(const TypePtr& source) const {
        return layout_view_matches_records(module_, program_, source, LayoutViewCoverage::PendingAllowed);
    }

    struct LayoutServiceScope {
        Program& program;
        decltype(Program::evaluation_member_layout) member_layout;
        decltype(Program::evaluation_initializer_plan) initializer_plan;
        decltype(Program::evaluation_initializer_types) initializer_types;

        LayoutServiceScope(Builder& builder, SourceLocation location)
            : program(builder.program_), member_layout(std::move(program.evaluation_member_layout)),
              initializer_plan(std::move(program.evaluation_initializer_plan)),
              initializer_types(std::move(program.evaluation_initializer_types)) {
            program.evaluation_member_layout = [&builder, previous = member_layout, location](
                const TypePtr& owner, const MemberName& name)
                -> ContinuationTask<std::optional<EvaluationMemberLayout>> {
                if (builder.resource_failed()) co_return {};
                if (!builder.share_layout_type(owner)) {
                    if (previous) co_return co_await previous.async(owner, name);
                    co_return {};
                }
                const auto id = builder.intern_type(owner);
                if (!(co_await builder.storage_layout_async(id, location)).first) co_return {};
                if (!builder.share_layout_type(owner)) {
                    if (previous) co_return co_await previous.async(owner, name);
                    co_return {};
                }
                const auto& type = builder.module_.type(id);
                if (!type.record) co_return {};
                const auto* selected = builder.module_.member(*type.record, name);
                if (!selected) co_return {};
                co_return EvaluationMemberLayout{selected->offset, selected->alignment,
                    selected->bit_width, selected->bit_offset, selected->unit_bytes};
            };
            program.evaluation_initializer_plan = [&builder, previous = initializer_plan, location](
                const Expr& expression, const TypePtr& destination)
                -> ContinuationTask<EvaluationInitializerPlan> {
                if (!builder.resource_failed()) {
                    if (!builder.share_layout_type(destination)) {
                        if (previous) co_return co_await previous.async(expression, destination);
                    } else {
                        const bool dynamic = destination && destination->kind == cross::Type::Kind::Array &&
                            !destination->lanes;
                        const auto& layout_type = dynamic ? destination->element : destination;
                        const auto id = builder.intern_type(layout_type);
                        const auto extent = co_await builder.storage_layout_async(id, location);
                        if (extent.first && builder.share_layout_type(destination))
                            co_return initializer::build_for_evaluation(expression, destination,
                                builder.program_, builder.module_, builder.target_);
                        if (!builder.resource_failed() && previous)
                            co_return co_await previous.async(expression, destination);
                    }
                }
                co_return EvaluationInitializerPlan{.items = {}, .valid = false,
                    .error_location = expression.location,
                    .error_message = "target layout is unavailable for this initializer"};
            };
            program.evaluation_initializer_types = [&builder](const Expr& expression,
                const TypePtr& destination, std::span<const Expr* const> deferred)
                -> ContinuationTask<EvaluationInitializerTypePlan> {
                // Type selection copies the registry and uses current source
                // shapes; it neither requires nor mutates physical layout.
                co_return initializer::types_for_evaluation(expression, destination,
                    builder.program_, builder.module_, builder.target_, deferred);
            };
        }
        ~LayoutServiceScope() {
            program.evaluation_member_layout = std::move(member_layout);
            program.evaluation_initializer_plan = std::move(initializer_plan);
            program.evaluation_initializer_types = std::move(initializer_types);
        }
        LayoutServiceScope(const LayoutServiceScope&) = delete;
        LayoutServiceScope& operator=(const LayoutServiceScope&) = delete;
    };

    TypeId intern_type(const TypePtr& source) {
        return module_.intern_type(source);
    }

    static bool power_of_two(unsigned value) {
        return value != 0 && (value & (value - 1)) == 0;
    }

    static std::optional<std::uint64_t> align_up(std::uint64_t value,
                                                  unsigned alignment) {
        if (!power_of_two(alignment)) return std::nullopt;
        const auto mask = static_cast<std::uint64_t>(alignment - 1);
        if (value > std::numeric_limits<std::uint64_t>::max() - mask) {
            return std::nullopt;
        }
        return (value + mask) & ~mask;
    }

    ContinuationTask<void> finish_patch_sink_designator_async(Expr& expression,
                                      std::string_view source_namespace) {
        std::vector<Expr*> indices;
        auto* selected = &expression;
        while (!resource_failed()) {
            if (selected->kind == Expr::Kind::Parenthesized && selected->left) {
                selected = selected->left.get();
                continue;
            }
            if (selected->kind != Expr::Kind::Binary || !selected->left) break;
            if (selected->text == "index" && selected->right &&
                !selected->right->evaluated_integer) indices.push_back(selected);
            selected = selected->left.get();
        }
        // The innermost selection is proved first. Do not start an outer proof
        // after a new resource failure in an inner index/layout dependency.
        for (auto index = indices.rbegin(); index != indices.rend(); ++index) {
            if (resource_failed()) co_return;
            auto& selection = **index;
            selection.right->evaluated_integer = co_await with_record_layout_async(
                selection.location, [&](const LayoutQuery& size_of, const LayoutQuery& align_of)
                    -> ContinuationTask<std::optional<Expr::IntegerConstant>> {
                    co_return co_await evaluate_target_integer_constant_async(
                        program_, *selection.right, diagnostics_, size_of, align_of,
                        source_namespace);
                });
        }
    }

    ContinuationTask<void> finish_patch_sink_expression_async(Expr& expression,
                                     std::string_view source_namespace) {
        if (resource_failed()) co_return;
        if (expression.kind == Expr::Kind::Call && expression.left &&
            expression.left->kind == Expr::Kind::Name &&
            expression.left->text == "$::patch" &&
            expression.arguments.size() == 2) {
            co_await finish_patch_sink_designator_async(*expression.arguments[1],
                                         source_namespace);
        }
        if (expression.left) {
            co_await finish_patch_sink_expression_async(*expression.left,
                                         source_namespace);
        }
        if (expression.right) {
            co_await finish_patch_sink_expression_async(*expression.right,
                                         source_namespace);
        }
        if (expression.third) {
            co_await finish_patch_sink_expression_async(*expression.third,
                                         source_namespace);
        }
        for (auto& argument : expression.arguments) {
            co_await finish_patch_sink_expression_async(*argument, source_namespace);
        }
        for (auto& argument : expression.rare->generic_arguments) {
            if (argument.value) {
                co_await finish_patch_sink_expression_async(*argument.value,
                                             source_namespace);
            }
        }
        for (auto& entry : expression.initializer_entries) {
            for (auto& designator : entry.designators) {
                for (const auto* bound : designator.bounds())
                    if (*bound) co_await finish_patch_sink_expression_async(**bound, source_namespace);
            }
            if (entry.value) {
                co_await finish_patch_sink_expression_async(*entry.value,
                                             source_namespace);
            }
        }
    }

    ContinuationTask<void> finish_patch_sink_statement_async(Statement& statement,
                                    std::string_view source_namespace) {
        if (resource_failed()) co_return;
        for (auto& child : statement.statements) {
            co_await finish_patch_sink_statement_async(*child, source_namespace);
        }
        if (statement.declaration) {
            if (statement.declaration->dynamic_array_bound) {
                co_await finish_patch_sink_expression_async(
                    *statement.declaration->dynamic_array_bound,
                    source_namespace);
            }
            if (statement.declaration->initializer) {
                co_await finish_patch_sink_expression_async(
                    *statement.declaration->initializer, source_namespace);
            }
        }
        if (statement.expression) {
            co_await finish_patch_sink_expression_async(*statement.expression,
                                         source_namespace);
        }
        if (statement.condition) {
            co_await finish_patch_sink_expression_async(*statement.condition,
                                         source_namespace);
        }
        for (auto& increment : statement.increments)
            co_await finish_patch_sink_expression_async(*increment, source_namespace);
        if (statement.first) {
            co_await finish_patch_sink_statement_async(*statement.first, source_namespace);
        }
        if (statement.second) {
            co_await finish_patch_sink_statement_async(*statement.second, source_namespace);
        }
    }

    ContinuationTask<void> finish_patch_sink_indices_async() {
        for (std::size_t index = 0; index < program_.functions.size(); ++index) {
            if (resource_failed()) co_return;
            const auto* function = program_.functions[index].get();
            const auto name_space = function->source_namespace;
            if (function->body) {
                co_await finish_patch_sink_statement_async(*function->body, name_space);
            }
        }
    }

    void retain_constant_probe(const Attribute& attribute) {
        if (!constant_context_proofs_ || !constant_context_proofs_->reusable ||
            !attribute.expression_argument || attribute.expression_argument->evaluated_integer) return;
        auto* expression = attribute.expression_argument.get();
        while (expression->kind == Expr::Kind::Parenthesized && expression->left)
            expression = expression->left.get();
        if (expression->kind == Expr::Kind::Integer)
            constant_context_proofs_->literals.push_back(attribute.expression_argument);
        else
            constant_context_proofs_->reusable = false;
    }

    ContinuationTask<unsigned> parse_alignment_async(const std::vector<Attribute>& attributes,
                             std::string_view subject, std::string_view source_namespace) {
        unsigned result = 1;
        for (const auto& attribute : attributes) {
            if (resource_failed()) co_return result;
            if (attribute.name != "aligned") continue;
            retain_constant_probe(attribute);
            const auto queries = record_layout_queries(attribute.location);
            LayoutServiceScope services(*this, attribute.location);
            const auto value = co_await evaluate_alignment_attribute_async(
                program_, attribute, diagnostics_, queries.first, queries.second, subject, source_namespace);
            if (value) result = std::max(result, *value);
        }
        co_return result;
    }

    // The section of an initializer-table entry: the table's own for the
    // default priority 65535, else its prioritized section for the
    // priority, written as five digits.
    ContinuationTask<std::optional<std::string>> table_section_async(
        const Attribute& attribute, const InitTableOptions& table,
        std::string_view source_namespace) {
        std::uint64_t priority = 65535;
        if (!attribute.arguments.empty()) {
            const auto failure = attribute.name + " priority must be an integer from 0 to 65535";
            if (!attribute.expression_argument) {
                diagnostics_.error(attribute.location, failure);
                co_return std::nullopt;
            }
            auto value = attribute.expression_argument->evaluated_integer;
            if (!value) {
                retain_constant_probe(attribute);
                const auto queries = record_layout_queries(attribute.location);
                LayoutServiceScope services(*this, attribute.location);
                value = co_await evaluate_target_integer_constant_async(program_,
                    *attribute.expression_argument, diagnostics_, queries.first, queries.second,
                    source_namespace);
                if (!value) co_return std::nullopt;
            }
            const auto type = value->type;
            const bool sized = type == BuiltinType::Iptr || type == BuiltinType::Uptr;
            const auto bits = sized ? module_.address_bits : type_bits(builtin_type(type));
            const bool negative = bits != 0 && bit(value->value, bits - 1) &&
                (type == BuiltinType::I8 || type == BuiltinType::I16 || type == BuiltinType::I32 ||
                 type == BuiltinType::I64 || type == BuiltinType::I128 || type == BuiltinType::Iptr);
            if (negative || value->value.high != 0 || value->value.low > 65535) {
                diagnostics_.error(attribute.location, failure);
                co_return std::nullopt;
            }
            priority = value->value.low;
        }
        if (priority == 65535) co_return table.section;
        if (table.priority_section.empty()) {
            diagnostics_.error(attribute.location, "the " + attribute.name + " table '" +
                table.name + "' has no priorities");
            co_return std::nullopt;
        }
        const auto digits = std::to_string(table.invert_priority ? 65535 - priority : priority);
        co_return table.priority_section + std::string(5 - digits.size(), '0') + digits;
    }

    // The common address of an entity's address(N) declarations, if any.
    ContinuationTask<std::optional<std::uint64_t>> fixed_address_async(
        const std::vector<const Attribute*>& attributes, std::string_view source_namespace) {
        std::optional<std::uint64_t> result;
        for (const auto* attribute : attributes) {
            if (resource_failed()) co_return result;
            if (attribute->arguments.size() != 1 || !attribute->expression_argument) {
                diagnostics_.error(attribute->location, "address requires one integer argument");
                continue;
            }
            auto value = attribute->expression_argument->evaluated_integer;
            if (!value) {
                retain_constant_probe(*attribute);
                const auto queries = record_layout_queries(attribute->location);
                LayoutServiceScope services(*this, attribute->location);
                value = co_await evaluate_target_integer_constant_async(program_,
                    *attribute->expression_argument, diagnostics_, queries.first, queries.second,
                    source_namespace);
                if (!value) continue;
            }
            const auto type = value->type;
            const bool sized = type == BuiltinType::Iptr || type == BuiltinType::Uptr;
            const auto bits = sized ? module_.address_bits : type_bits(builtin_type(type));
            const bool negative = bits != 0 && bit(value->value, bits - 1) &&
                (type == BuiltinType::I8 || type == BuiltinType::I16 || type == BuiltinType::I32 ||
                 type == BuiltinType::I64 || type == BuiltinType::I128 || type == BuiltinType::Iptr);
            if (value->value == UInt128{} || negative ||
                !fits_unsigned(value->value, module_.address_bits)) {
                diagnostics_.error(attribute->location,
                    "address requires a positive integer constant that fits the target address width");
            } else if (result && *result != value->value.low) {
                diagnostics_.error(attribute->location, "conflicting address attributes");
            } else {
                result = value->value.low;
            }
        }
        co_return result;
    }

    void parse_symbol_attributes(
        const std::vector<const Attribute*>& attributes,
        auto& entity, SourceLocation location) {
        const auto linkage = entity.linkage;
        auto& weak = entity.weak;
        auto& visibility = entity.visibility;
        auto& has_visibility = entity.explicit_visibility;
        const auto visibility_kind = [](std::string_view spelling) {
            if (spelling == "hidden") return SymbolVisibility::Hidden;
            if (spelling == "protected") return SymbolVisibility::Protected;
            if (spelling == "internal") return SymbolVisibility::Internal;
            return SymbolVisibility::Default;
        };
        if (linkage == Linkage::Global && (entity.definition || entity.alias_target))
            visibility = visibility_kind(resolved_text(options_, "f.visibility", "default"));
        for (const auto* attribute : attributes) {
            if (attribute->name == "weak") {
                weak = true;
                if (!attribute->arguments.empty()) {
                    diagnostics_.error(attribute->location,
                                       "weak does not take arguments");
                }
                continue;
            }
            if (attribute->name != "visibility") continue;
            if (attribute->arguments.size() != 1) {
                diagnostics_.error(
                    attribute->location,
                    "visibility requires one visibility-kind string");
                continue;
            }
            const auto spelling =
                decode_string_literal(attribute->arguments.front());
            if (!spelling) {
                diagnostics_.error(
                    attribute->location,
                    "visibility requires one visibility-kind string");
                continue;
            }
            const auto parsed = visibility_kind(*spelling);
            if (*spelling != "default" && *spelling != "hidden" &&
                *spelling != "protected" && *spelling != "internal") {
                diagnostics_.error(
                    attribute->location,
                    "visibility must be default, hidden, protected, or internal");
                continue;
            }
            if (has_visibility && visibility != parsed) {
                diagnostics_.error(attribute->location,
                                   "conflicting visibility attributes");
            } else {
                visibility = parsed;
                has_visibility = true;
            }
        }
        if (weak && !entity.definition && !entity.alias_target && !entity.weakref_target) {
            diagnostics_.error(location,
                               "weak requires an external definition");
        }
        if (weak && linkage != Linkage::Global) {
            diagnostics_.error(location,
                               "weak requires global linkage");
        }
        if (entity.alias_target && linkage != Linkage::Global) {
            diagnostics_.error(location, "alias requires global linkage");
        }
        if (has_visibility && linkage != Linkage::Global) {
            diagnostics_.error(location,
                               "visibility requires global linkage");
        }
    }

    void parse_symbol_indirection_attributes(
        const std::vector<const Attribute*>& attributes,
        std::optional<std::string>& alias_target,
        std::optional<std::string>& weakref_target) {
        for (const auto* attribute : attributes) {
            auto* destination = attribute->name == "alias"
                ? &alias_target
                : attribute->name == "weakref" ? &weakref_target : nullptr;
            if (!destination) continue;
            if (attribute->arguments.size() != 1) {
                diagnostics_.error(
                    attribute->location,
                    attribute->name + " requires one link-name string");
                continue;
            }
            const auto spelling =
                decode_string_literal(attribute->arguments.front());
            if (!spelling || spelling->empty()) {
                diagnostics_.error(
                    attribute->location,
                    attribute->name + " requires one nonempty link-name string");
                continue;
            }
            if (*destination && **destination != *spelling) {
                diagnostics_.error(attribute->location,
                                   "conflicting " + attribute->name +
                                       " attributes");
            } else {
                *destination = *spelling;
            }
        }
    }

    bool parse_packed(const std::vector<Attribute>& attributes,
                      std::string_view subject, bool definition = false) {
        bool result = false;
        for (const auto& attribute : attributes) {
            if (attribute.name == "packed") {
                result = true;
                if (!attribute.arguments.empty()) {
                    diagnostics_.error(
                        attribute.location,
                        "packed on " + std::string(subject) +
                            " does not take arguments");
                }
            } else if (attribute.name != "aligned" &&
                       !(definition && (attribute.name == "may_alias" || attribute.name == "exhaustive" ||
                                       attribute.name == "byte_order"))) {
                diagnostics_.error(
                    attribute.location,
                    "attribute '" + attribute.name + "' is not valid on " +
                        std::string(subject));
            }
        }
        return result;
    }

    void collect_record_shells() {
        for (const auto& declaration : program_.records) {
            if ((declaration.nominal_identity && declaration.nominal_identity->generic_owner) ||
                !declaration.generic_parameters.empty()) continue;
            auto found = module_.record_ids.find(declaration.nominal_key());
            RecordId id;
            if (found == module_.record_ids.end()) {
                id = {static_cast<std::uint32_t>(module_.records.size())};
                module_.record_ids.emplace(declaration.nominal_key(), id);
                Record record;
                record.id = id;
                record.source_key = declaration.nominal_key();
                record.location = declaration.location;
                record.source_name = declaration.name;
                record.is_union = declaration.is_union;
                module_.records.push_back(std::move(record));
            } else {
                id = found->second;
                if (module_.record(id).is_union != declaration.is_union) {
                    diagnostics_.error(
                        declaration.location,
                        "record '" + declaration.name +
                            "' was redeclared with the other record kind");
                }
            }
            auto& record = module_.record(id);
            record.declarations.push_back(&declaration);
            if (declaration.complete) {
                if (record.definition) {
                    diagnostics_.error(
                        declaration.location,
                        "duplicate definition of record '" +
                            declaration.name + "'");
                } else {
                    record.definition = &declaration;
                    record.byte_order = declaration.byte_order;
                }
            } else if (!declaration.attributes.empty()) {
                for (const auto& attribute : declaration.attributes) {
                    diagnostics_.error(
                        attribute.location,
                        "attribute '" + attribute.name +
                            "' requires a complete record definition");
                }
            }
            if (declaration.is_union)
                if (const auto* attribute = declaration.attribute("exhaustive"))
                    diagnostics_.error(attribute->location,
                                       "attribute 'exhaustive' is not valid on a union");
        }
    }

    // A flexible array takes no storage, but its elements need a layout.
    ContinuationTask<std::pair<std::uint64_t, unsigned>> storage_layout_async(TypeId id,
                                                       SourceLocation location, bool flexible = false) {
        if (resource_failed()) co_return {0, 1};
        const auto type = module_.type(id);
        // Complete the nominal and extent dependencies first; the module's
        // layout functions then give the storage itself.
        if (type.kind == Type::Kind::Record) {
            if (!type.record || !(co_await layout_record_async(*type.record, location))) {
                co_return {0, 1};
            }
        } else if (type.kind == Type::Kind::Array || type.kind == Type::Kind::Vector) {
            const bool array = type.kind == Type::Kind::Array;
            if (!type.element || (type.lanes == 0 && !flexible) || (!array && type.scalable)) {
                diagnostics_.error(location, array
                    ? "record member cannot have variable-length or incomplete array type"
                    : "record member cannot have scalable or incomplete vector type");
                co_return {0, 1};
            }
            const auto element = co_await storage_layout_async(*type.element, location);
            const auto fallback = array ? element.second : 1U;
            if (resource_failed()) co_return {0, fallback};
            if (element.first == 0 ||
                type.lanes > std::numeric_limits<std::uint64_t>::max() / element.first) {
                diagnostics_.error(location, array
                    ? "record member array size overflows target storage"
                    : "record member vector size overflows target storage");
                co_return {0, fallback};
            }
        } else if (type.kind != Type::Kind::Pointer &&
                   (type.kind != Type::Kind::Builtin || type.builtin == BuiltinType::Void)) {
            diagnostics_.error(location,
                               "record member has an incomplete or non-object type");
            co_return {0, 1};
        }
        co_return {layout_size(module_, id, target_).value_or(0),
                   static_cast<unsigned>(layout_alignment(module_, id, target_).value_or(1))};
    }

    ContinuationTask<std::optional<unsigned>> required_alignment_async(TypePtr source, SourceLocation location) {
        if (resource_failed()) co_return std::nullopt;
        if (!source) co_return {};
        const auto prepare_type = program_.evaluation_prepare_type;
        if (prepare_type &&
            !(co_await prepare_type.async(source, EvaluationLayoutKind::Alignment))) co_return {};
        if (!(co_await resolve_alignment_async(source, {}))) co_return {};
        // Array counts and pointee layouts do not determine alignment.
        if (source->kind == cross::Type::Kind::Array) {
            const auto element = co_await required_alignment_async(source->element, location);
            if (!element) co_return {};
            co_return std::max(*element, source->alignment);
        }
        const auto id = intern_type(source);
        if (source->kind != cross::Type::Kind::Record) {
            if (source->kind == cross::Type::Kind::Vector && !(co_await resolve_member_bounds_async(source, {}))) co_return {};
            const auto value = layout_alignment(module_, intern_type(source), target_);
            co_return value ? std::optional<unsigned>{static_cast<unsigned>(*value)} : std::nullopt;
        }
        const auto record_id = *module_.type(id).record;
        adopt_seed_record(record_id);
        if (module_.record(record_id).alignment_complete)
            co_return std::max(module_.record(record_id).alignment, source->alignment);
        const auto key = source->nominal_key();
        if (!alignment_active_.insert(key).second) {
            diagnostics_.error(location, "record alignment depends on itself");
            co_return {};
        }
        struct Pop {
            std::unordered_set<NominalTypeKey, NominalTypeKeyHash>& active;
            NominalTypeKey key;
            ~Pop() { active.erase(key); }
        } pop{alignment_active_, key};
        const auto definition = program_.record_definition(key);
        if (!definition) {
            diagnostics_.error(location, "incomplete record type cannot provide alignment");
            co_return {};
        }
        if (const auto error = record_source_error(*definition, program_, program_.record_index,
                record_source_proofs_)) {
            diagnostics_.error(error->location, error->message);
            co_return {};
        }
        const auto errors = diagnostics_.errors();
        const bool packed = parse_packed(definition->attributes, "a record definition", true);
        const auto name_space = source_namespace(definition->name);
        unsigned alignment = (co_await parse_alignment_async(definition->attributes, "a record definition", name_space));
        bool after_bits = false;
        for (const auto& member : definition->members) {
            if (resource_failed()) co_return std::nullopt;
            const bool member_packed = parse_packed(member.attributes, "a record member");
            const auto requested = (co_await parse_alignment_async(member.attributes, "a record member", name_space));
            const auto natural = (co_await required_alignment_async(member.type, member.location));
            if (!natural) co_return {};
            // These are the placement-alignment rules of full layout.
            if (member.bit_width) {
                const bool named = !member.name.empty();
                bool empty = false;
                if (!named && (microsoft_bit_fields_ ||
                               (target_.data_layout.unnamed_bit_field_alignment && (packed || member_packed)))) {
                    const auto width = co_await bit_field_width_async(*member.bit_width, name_space);
                    if (!width) co_return {};
                    empty = width->value == UInt128{};
                }
                const auto field = bit_field_alignment(named, packed || member_packed, empty,
                                                       definition->is_union, after_bits, *natural, requested);
                if (field.counts) alignment = std::max(alignment, field.bytes);
                after_bits = !empty;
                continue;
            }
            after_bits = false;
            const auto kept = packed || member_packed
                ? std::max(1U, hir::requested_alignment(module_, intern_type(member.type))) : *natural;
            alignment = std::max(alignment, std::max(requested, kept));
        }
        if (resource_failed() || diagnostics_.errors() != errors) co_return {};
        auto& record = module_.record(record_id);
        record.definition = definition.get();
        record.retained_definition = definition;
        record.alignment = alignment;
        record.alignment_complete = true;
        co_return std::max(alignment, source->alignment);
    }

    // Typedef alignment requests use the same required-constant evaluator as
    // every other `aligned` placement.
    ContinuationTask<bool> resolve_alignment_async(TypePtr type, std::string_view name_space) {
        if (resource_failed()) co_return false;
        if (type->rare->alignment_requests.empty()) co_return true;
        co_return co_await with_record_layout_async(type->rare->alignment_requests.front()->location,
            [&](const LayoutQuery& size_of, const LayoutQuery& align_of) -> ContinuationTask<bool> {
                co_return co_await resolve_alignment_requests_async(program_, type, diagnostics_,
                    size_of, align_of, name_space);
            });
    }

    ContinuationTask<bool> set_bit_field_width_async(RecordMember& member,
                             const Expr::IntegerConstant& width,
                             SourceLocation location) {
        const auto storage_bits = (co_await storage_layout_async(member.type, location)).first * 8U;
        if (resource_failed()) co_return false;
        if (const auto* error = bit_field_width_error(width, module_.address_bits,
                                                     storage_bits, !member.name.empty())) {
            diagnostics_.error(location, error);
            co_return false;
        }
        member.bit_width = static_cast<unsigned>(width.value.low);
        co_return true;
    }

    std::pair<LayoutQuery, LayoutQuery> record_layout_queries(SourceLocation location) {
        LayoutQuery size_of = [this, location](const TypePtr& source)
            -> ContinuationTask<std::optional<std::uint64_t>> {
            const auto result = co_await storage_layout_async(intern_type(source), location);
            if (!result.first) co_return std::nullopt;
            co_return result.first;
        };
        LayoutQuery align_of = [this, location](const TypePtr& source)
            -> ContinuationTask<std::optional<std::uint64_t>> {
            const auto result = co_await required_alignment_async(source, location);
            if (!result) co_return std::nullopt;
            co_return *result;
        };
        return {std::move(size_of), std::move(align_of)};
    }

    template<class Evaluate>
    auto with_record_layout_async(SourceLocation location, Evaluate evaluate)
        -> std::invoke_result_t<Evaluate, const LayoutQuery&, const LayoutQuery&> {
        if (constant_context_proofs_) constant_context_proofs_->reusable = false;
        const auto queries = record_layout_queries(location);
        LayoutServiceScope services(*this, location);
        co_return co_await evaluate(queries.first, queries.second);
    }

    // The alignment at which a bit-field starts anew, and whether it counts
    // for its record. System V leaves unnamed fields out, unless the target
    // counts them, and does not pack those of zero width (EMPTY). Microsoft's
    // rules count every field of a structure and none of a union, and ignore
    // an empty one that does not follow another bit-field's bits.
    struct BitFieldAlignment {
        unsigned bytes{1};
        bool counts{};
    };

    [[nodiscard]] BitFieldAlignment bit_field_alignment(bool named, bool packed, bool empty, bool in_union,
                                                        bool after_bits, unsigned natural,
                                                        unsigned requested) const {
        const auto bytes = std::max(
            {1U, requested, packed && (!empty || microsoft_bit_fields_) ? 1U : natural});
        if (microsoft_bit_fields_) return {bytes, !in_union && (!empty || after_bits)};
        return {bytes, named || target_.data_layout.unnamed_bit_field_alignment};
    }

    ContinuationTask<std::optional<Expr::IntegerConstant>> bit_field_width_async(
        const Expr& expression, std::string_view source_namespace) {
        co_return co_await with_record_layout_async(expression.location,
            [&](const LayoutQuery& size_of, const LayoutQuery& align_of) -> ContinuationTask<std::optional<Expr::IntegerConstant>> {
                co_return co_await evaluate_target_integer_constant_async(program_, expression, diagnostics_,
                    size_of, align_of, source_namespace);
            });
    }

    ContinuationTask<bool> resolve_bit_field_width_async(RecordMember& member,
                                 std::string_view source_namespace) {
        if (resource_failed()) co_return false;
        if (!member.pending_bit_width) co_return member.bit_width.has_value();
        const auto* expression = member.pending_bit_width;
        member.pending_bit_width = nullptr;
        const auto evaluated = co_await bit_field_width_async(*expression, source_namespace);
        if (!evaluated) co_return false;
        co_return co_await set_bit_field_width_async(member, *evaluated, member.location);
    }

    ContinuationTask<bool> resolve_member_bounds_async(TypePtr type, std::string_view name_space, bool layout_only = false) {
        if (resource_failed()) co_return false;
        if (!type) co_return true;
        if (layout_only && (type->kind == cross::Type::Kind::Pointer || type->kind == cross::Type::Kind::Function)) co_return true;
        bool valid = (co_await resolve_member_bounds_async(type->element, name_space, layout_only));
        valid = (co_await resolve_member_bounds_async(type->pointee, name_space, layout_only)) && valid;
        if (type->function) {
            valid = (co_await resolve_member_bounds_async(type->function->result, name_space)) && valid;
            for (const auto& parameter : type->function->parameters) {
                valid = (co_await resolve_member_bounds_async(parameter.type, name_space)) && valid;
                valid = (co_await resolve_member_bounds_async(parameter.declared_array_type, name_space)) && valid;
            }
        }
        if (type->array_bound && type->lanes == 0) {
            const auto expression = type->array_bound;
            const auto bound = co_await with_record_layout_async(expression->location,
                [&](const LayoutQuery& size_of, const LayoutQuery& align_of) -> ContinuationTask<std::optional<std::uint32_t>> {
                    co_return co_await evaluate_fixed_array_bound_async(program_, *expression, diagnostics_,
                        size_of, align_of, name_space);
                });
            if (!bound) co_return false;
            type->lanes = *bound;
            program_.change_constant_address_layout();
        }
        if (type->rare->vector_bound && type->lanes == 0) {
            const auto expression = type->rare->vector_bound;
            valid = (co_await with_record_layout_async(expression->location,
                [&](const LayoutQuery& size_of, const LayoutQuery& align_of) -> ContinuationTask<bool> {
                    co_return co_await resolve_vector_bound_async(program_, type, diagnostics_, size_of, align_of, name_space);
                })) && valid;
        }
        valid = (co_await resolve_alignment_async(type, name_space)) && valid;
        co_return valid;
    }

    // The first use of a seed record keeps its facts while its definition owner
    // is unchanged, and makes it a shell again otherwise. Within one scope
    // identity and one record table a nominal key's definition is fixed once its
    // record is prepared (record views are never replaced), so the owners of a
    // kept record's members are not resolved again.
    void adopt_seed_record(RecordId id) {
        if (id.value >= seeded_records_) return;
        if (id.value >= layout_state_.size()) layout_state_.resize(module_.records.size());
        auto& record = module_.record(id);
        if (layout_state_[id.value] != 0 || (!record.complete && !record.alignment_complete)) return;
        if (program_.record_definition(record.source_key).get() == record.definition) {
            if (record.complete) layout_state_[id.value] = 2;
            return;
        }
        Record shell;
        shell.id = id;
        shell.source_key = std::move(record.source_key);
        shell.source_name = std::move(record.source_name);
        shell.is_union = record.is_union;
        shell.byte_order = record.byte_order;
        record = std::move(shell);
    }

    ContinuationTask<bool> layout_record_async(RecordId id, SourceLocation use_location) {
        if (resource_failed()) co_return false;
        if (id.value >= layout_state_.size()) {
            layout_state_.resize(module_.records.size());
        }
        adopt_seed_record(id);
        if (layout_state_[id.value] == 2) co_return true;
        if (layout_state_[id.value] == 3) co_return false;
        if (layout_state_[id.value] == 1) {
            diagnostics_.error(
                use_location,
                "record contains itself by value through a member cycle");
            co_return false;
        }
        const auto key = module_.record(id).source_key;
        auto type = record_type(key.name, module_.record(id).is_union);
        type->nominal_identity = key.identity;
        type->nominal_arguments = key.arguments;
        const auto prepare_type = program_.evaluation_prepare_type;
        if (prepare_type &&
            !(co_await prepare_type.async(type, EvaluationLayoutKind::Complete))) co_return false;
        // Preparation can publish generic definitions and relocate the source
        // vector. Refresh this pointer from its typed nominal key, not spelling.
        auto definition = program_.record_definition(key);
        module_.record(id).definition = definition.get();
        module_.record(id).retained_definition = std::move(definition);
        // A required layout expression may intern an implicit pointer tag and
        // grow the record table. Work on a detached record, then publish by ID;
        // neither the record nor its member references may dangle across queries.
        auto record = module_.record(id);
        if (record.definition && record.definition->byte_order)
            record.byte_order = record.definition->byte_order;
        if (!record.definition) {
            diagnostics_.error(
                use_location,
                "incomplete record type '" + record.source_name +
                    "' cannot be used as an object or member");
            co_return false;
        }
        if (const auto error = record_source_error(*record.definition, program_, program_.record_index,
                record_source_proofs_)) {
            diagnostics_.error(error->location, error->message);
            layout_state_[id.value] = 3;
            co_return false;
        }
        layout_state_[id.value] = 1;
        const auto errors = diagnostics_.errors();
        co_await prepare_record_async(record);
        if (resource_failed()) { layout_state_[id.value] = 3; co_return false; }
        std::uint64_t extent{};
        unsigned record_alignment = 1;
        bool valid = diagnostics_.errors() == errors;
        // The bit after the last member, or the open unit of Microsoft's rules.
        std::uint64_t next_bit{};
        struct BitFieldUnit {
            std::uint64_t offset{};
            unsigned bits{}, used{};
        };
        std::optional<BitFieldUnit> unit;
        // System V fields by member and first bit. Their storage is known
        // with the size of the record.
        std::vector<std::pair<std::size_t, std::uint64_t>> placed_bits;
        std::optional<BitFieldOrder> preceding_field_order;
        const auto field_order = [&](const RecordMember& member) {
            const auto order = module_.type(member.type).byte_order
                ? module_.type(member.type).byte_order : record.byte_order;
            return order && *order != target_.data_layout.byte_order
                ? (*order == ByteOrder::Big ? BitFieldOrder::MostSignificantFirst
                                            : BitFieldOrder::LeastSignificantFirst)
                : target_.data_layout.bit_field_order;
        };
        // Records that WIDTH bits from the one numbered FIRST up in memory
        // order hold MEMBER, in the BYTES bytes at OFFSET.
        const auto set_storage = [&](RecordMember& member, std::uint64_t offset, unsigned bytes,
                                     std::uint64_t first) {
            const auto within = static_cast<unsigned>(first - offset * 8U);
            member.offset = offset;
            member.unit_bytes = bytes;
            member.first_bit = first;
            member.bit_offset = field_order(member) == BitFieldOrder::LeastSignificantFirst
                ? within : bytes * 8U - within - *member.bit_width;
        };
        const auto current_namespace = source_namespace(record.source_name);
        const bool flexible_array = record.definition->has_flexible_array();
        for (auto& member : record.members) {
            if (resource_failed()) { layout_state_[id.value] = 3; co_return false; }
            const bool flexible = flexible_array && &member == &record.members.back();
            if (member.pending_source_type) {
                if (!(co_await resolve_member_bounds_async(member.pending_source_type, current_namespace, required_layout_query_))) {
                    valid = false;
                    member.pending_source_type.reset();
                    continue;
                }
                member.type = intern_type(member_storage_type(program_, member.pending_source_type, record.byte_order));
                member.pending_source_type.reset();
                validate_atomic_type(member.type, member.location, flexible);
            }
            if (member.pending_bit_width &&
                !(co_await resolve_bit_field_width_async(member, current_namespace))) {
                valid = false;
            }
            const auto [size, natural_alignment] =
                (co_await storage_layout_async(member.type, member.location, flexible));
            if (resource_failed()) { layout_state_[id.value] = 3; co_return false; }
            if (flexible ? diagnostics_.errors() != errors : size == 0) valid = false;
            const auto overflow = [&] {
                diagnostics_.error(member.location, "record layout overflows target storage");
                valid = false;
            };
            const auto requested_alignment = member.alignment;
            const bool packed = record.packed || member.packed;
            if (member.bit_width) {
                const auto width = *member.bit_width;
                constexpr auto last_byte = std::numeric_limits<std::uint64_t>::max() / 16U;
                const auto unit_bits = size <= 16U ? static_cast<unsigned>(size * 8U) : 0U;
                if (unit_bits == 0 || width > unit_bits) {
                    valid = false;
                    continue;
                }
                const auto field = bit_field_alignment(!member.name.empty(), packed, width == 0, record.is_union,
                                                       unit.has_value(), natural_alignment, requested_alignment);
                member.alignment = field.bytes;
                if (field.counts) record_alignment = std::max(record_alignment, field.bytes);
                if (width == 0) {
                    if (!record.is_union && (!microsoft_bit_fields_ || unit)) {
                        const auto aligned = align_up(extent, field.bytes);
                        if (!aligned || *aligned > last_byte) { overflow(); continue; }
                        extent = *aligned;
                        next_bit = extent * 8U;
                    } else if (unit) {
                        extent = std::max(extent, size);
                    }
                    member.offset = record.is_union ? 0 : extent;
                    unit.reset();
                    continue;
                }
                auto start = record.is_union ? 0 : next_bit;
                if (microsoft_bit_fields_) {
                    // Fields of types of one size share whole units of it.
                    if (record.is_union || !unit || unit->bits != unit_bits || width > unit_bits - unit->used) {
                        const auto offset = record.is_union ? std::optional<std::uint64_t>{0}
                                                            : align_up(extent, field.bytes);
                        if (!offset || *offset > last_byte) { overflow(); continue; }
                        unit = BitFieldUnit{*offset, unit_bits, 0};
                        extent = std::max(extent, *offset + size);
                    }
                    start = unit->offset * 8U + unit->used;
                    unit->used += width;
                    next_bit = extent * 8U;
                } else if (record.is_union) {
                    extent = std::max<std::uint64_t>(extent, (width + 7U) / 8U);
                } else {
                    // The next bits that do not leave an aligned unit of the
                    // field's type; a packed field has no unit to keep to.
                    if (member.aligned) {
                        const auto aligned = align_up((start + 7U) / 8U, requested_alignment);
                        if (!aligned || *aligned > last_byte) { overflow(); continue; }
                        start = *aligned * 8U;
                    }
                    if (!packed && start % unit_bits + width > unit_bits) start += unit_bits - start % unit_bits;
                    next_bit = start + width;
                    extent = (next_bit + 7U) / 8U;
                    if (extent > last_byte) { overflow(); continue; }
                }
                const auto order = field_order(member);
                if (start % 8 != 0 && preceding_field_order && *preceding_field_order != order) {
                    diagnostics_.error(member.location, "bit-fields with different byte orders share a byte");
                    valid = false;
                    continue;
                }
                preceding_field_order = order;
                if (microsoft_bit_fields_) set_storage(member, unit->offset, unit_bits / 8U, start);
                else placed_bits.emplace_back(static_cast<std::size_t>(&member - record.members.data()), start);
                continue;
            }
            const auto placement_alignment =
                std::max(member.alignment,
                         packed ? std::max(1U, hir::requested_alignment(module_, member.type))
                                : natural_alignment);
            member.alignment = placement_alignment;
            record_alignment = std::max(record_alignment,
                                        placement_alignment);
            unit.reset();
            if (record.is_union) {
                member.offset = 0;
                extent = std::max(extent, size);
                continue;
            }
            const auto offset = align_up(extent, placement_alignment);
            if (!offset || *offset >
                               std::numeric_limits<std::uint64_t>::max() -
                                   size) {
                overflow();
                continue;
            }
            member.offset = *offset;
            extent = *offset + size;
            if (extent > std::numeric_limits<std::uint64_t>::max() / 8U) overflow();
            else next_bit = extent * 8U;
        }
        record_alignment = std::max(record_alignment,
                                    record.explicit_alignment);
        const auto rounded = align_up(extent, record_alignment);
        if (!rounded) {
            diagnostics_.error(record.location,
                               "record size overflows target storage");
            valid = false;
        }
        record.alignment = record_alignment;
        record.size = rounded.value_or(0);
        // A field is accessed in the unit of its type that contains it. A
        // packed one may have none, and its record may end before one would:
        // only the bytes that hold it are accessed.
        for (const auto [index, first] : placed_bits) {
            auto& member = record.members[index];
            auto bytes = static_cast<unsigned>(layout_size(module_, member.type, target_).value_or(1));
            auto offset = first / 8U / bytes * bytes;
            if (record.packed || member.packed || offset + bytes > record.size) {
                offset = first / 8U;
                bytes = static_cast<unsigned>((first % 8U + *member.bit_width + 7U) / 8U);
                member.alignment = static_cast<unsigned>(std::min<std::uint64_t>(
                    record_alignment, offset ? std::uint64_t{1} << std::countr_zero(offset) : record_alignment));
            }
            set_storage(member, offset, bytes, first);
        }
        if (flexible_array) {
            record.flexible = std::move(record.members.back());
            record.members.pop_back();
        }
        module_.record(id) = std::move(record);
        if (valid) module_.promote_members(id);
        layout_state_[id.value] = valid ? 2 : 3;
        co_return valid;
    }

    ContinuationTask<void> prepare_record_async(Record& record) {
        if (resource_failed()) co_return;
        const auto* definition = record.definition;
        const auto attributes = definition->attributes;
        // Member buffers and expression allocations survive RecordDecl vector
        // growth. Copy the descriptor handles before any nested required query.
        std::vector<const RecordMemberDecl*> members;
        for (const auto& member : definition->members) members.push_back(&member);
        record.location = definition->location;
        record.complete = true;
        record.packed = parse_packed(attributes,
                                     "a record definition", true);
        record.explicit_alignment =
            co_await parse_alignment_async(attributes,
                            "a record definition",
                            source_namespace(record.source_name));
        for (const auto* descriptor : members) {
            if (resource_failed()) co_return;
            const auto& source = *descriptor;
            RecordMember member;
            member.location = source.location;
            member.name = source.name;
            member.fresh = source.fresh;
            member.embedded = source.embedded;
            member.type = intern_type(member_storage_type(program_, source.type, record.byte_order));
            member.pending_source_type = source.type;
            if (source.bit_width) {
                const auto* width = source.bit_width.get();
                while (width &&
                       width->kind == Expr::Kind::Parenthesized &&
                       width->left) {
                    width = width->left.get();
                }
                if (!width) {
                    diagnostics_.error(
                        source.location,
                        "bit-field width must be a nonnegative integer constant expression");
                } else if (width->evaluated_integer) {
                    (void)co_await set_bit_field_width_async(
                        member, *width->evaluated_integer,
                        source.location);
                } else {
                    member.pending_bit_width = width;
                }
            }
            member.packed = parse_packed(source.attributes,
                                         "a record member");
            member.aligned = std::ranges::any_of(source.attributes,
                [](const Attribute& attribute) { return attribute.name == "aligned"; });
            member.alignment = co_await parse_alignment_async(source.attributes,
                                               "a record member",
                                               source_namespace(record.source_name));
            record.members.push_back(std::move(member));
        }
        co_return;
    }

    ContinuationTask<void> finish_records_async() {
        for (std::size_t index = 0; index < module_.records.size(); ++index) {
            if (resource_failed()) co_return;
            const auto& key = module_.records[index].source_key;
            if (key.identity && std::find(program_.translation_only_record_scopes.begin(),
                    program_.translation_only_record_scopes.end(), key.identity->function_scope) !=
                    program_.translation_only_record_scopes.end()) continue;
            if (module_.records[index].definition) {
                (void)co_await layout_record_async(
                    RecordId{static_cast<std::uint32_t>(index)},
                    module_.records[index].location);
            }
        }
    }

    void validate_atomic_type(TypeId id, SourceLocation location,
                              bool pending_outer_bound = false) {
        const auto& type = module_.type(id);
        if (type.kind == Type::Kind::Function) {
            if (!type.function || !type.function->abi.valid()) {
                diagnostics_.error(
                    location, "function-pointer type has no registered ABI");
                return;
            }
            const auto* abi = find_abi(target_, type.function->abi);
            if (abi && abi->no_caller)
                diagnostics_.error(location, "a function pointer cannot use an entry ABI");
            if (!abi || abi->address_bits != module_.address_bits ||
                (!abi->function_selectable && abi->id != module_.default_abi)) {
                diagnostics_.error(location,
                                   "function-pointer ABI is incompatible "
                                   "with the compilation data model");
            }
            if (type.is_const || type.is_volatile || type.is_atomic) {
                diagnostics_.error(
                    location, "function type cannot have object qualifiers");
            }
            if (type.function->stack_cleanup &&
                *type.function->stack_cleanup != "caller" &&
                *type.function->stack_cleanup != "callee") {
                diagnostics_.error(location,
                                   "stack_cleanup requires 'caller' or 'callee'");
            }
            for (const auto& resource : type.function->clobbers) {
                const auto instruction_resource = std::any_of(
                    target_.instructions.begin(), target_.instructions.end(),
                    [&](const InstructionEntry& instruction) {
                        const auto contains = [&](const auto& resources) {
                            return std::find(resources.begin(), resources.end(),
                                             resource) != resources.end();
                        };
                        return contains(instruction.implicit_reads) ||
                               contains(instruction.implicit_writes);
                    });
                if (resource != "memory" && resource != "flags" &&
                    !find_register(target_, resource) &&
                    !instruction_resource) {
                    diagnostics_.error(location,
                                       "unknown target resource in callable clobber: '" +
                                           resource + "'");
                }
            }
            for (const auto& parameter : type.function->parameters) {
                validate_atomic_type(parameter.type, parameter.location);
            }
            validate_atomic_type(type.function->result_type, location);
            return;
        }
        if (type.kind == Type::Kind::Array) {
            if (!type.element || (type.lanes == 0 && !pending_outer_bound && !required_layout_query_)) {
                diagnostics_.error(location,
                                   "array type requires a positive fixed bound");
            } else {
                const auto& element = module_.type(*type.element);
                if (element.kind == Type::Kind::Builtin &&
                    element.builtin == BuiltinType::Void) {
                    diagnostics_.error(location,
                                       "array element type cannot be void");
                }
                if (element.kind == Type::Kind::Vector &&
                    element.scalable) {
                    diagnostics_.error(
                        location,
                        "array element type cannot be a scalable vector");
                }
            }
        }
        if (type.is_atomic &&
            (type.kind == Type::Kind::Vector || type.kind == Type::Kind::Array ||
             type.kind == Type::Kind::Record ||
             (type.kind == Type::Kind::Builtin &&
              (type.builtin == BuiltinType::Void ||
               type.builtin == BuiltinType::Label)))) {
            diagnostics_.error(
                location,
                "atomic qualifier requires an integer, floating, or pointer object type");
        }
        if ((type.kind == Type::Kind::Vector ||
             type.kind == Type::Kind::Array) && type.element) {
            if (module_.type(*type.element).is_atomic) {
                diagnostics_.error(
                    location,
                    type.kind == Type::Kind::Vector
                        ? "a vector element type cannot be atomic-qualified"
                        : "an array element type cannot be atomic-qualified");
            }
            validate_atomic_type(*type.element, location);
        } else if (type.kind == Type::Kind::Pointer && type.pointee) {
            // A pointer can name an incomplete array. Its elements must
            // still be valid, just as for an external array declaration.
            validate_atomic_type(*type.pointee, location, true);
        }
    }

    static bool automatic(const std::optional<std::string>& location) {
        return !location || *location == "auto";
    }

    bool complete_object_type(TypeId id, SourceLocation location) {
        const auto& type = module_.type(id);
        if (type.kind == Type::Kind::Record) {
            if (!type.record || !module_.record(*type.record).complete) {
                diagnostics_.error(
                    location,
                    "object has incomplete type '" + type_name(module_, id) +
                        "'");
                return false;
            }
            if (module_.record(*type.record).size == 0) {
                diagnostics_.error(
                    location,
                    "object type '" + type_name(module_, id) +
                        "' has no valid storage layout");
                return false;
            }
            return true;
        }
        if (type.kind == Type::Kind::Array && type.element) {
            return complete_object_type(*type.element, location);
        }
        return true;
    }

    bool compatible(const Function& canonical, const FunctionDecl& declaration) {
        if (module_.without_alignment(canonical.result_type) !=
                module_.without_alignment(intern_type(declaration.return_type)) ||
            canonical.parameters.size() != declaration.parameters.size() ||
            canonical.variadic != declaration.variadic) return false;
        // A target that places naked endpoints compares the locations and
        // clobbers of a naked function's declarations once they are placed.
        const bool placed = target_.places_naked_endpoints && !canonical.declarations.empty() &&
            (canonical.declarations.front()->attribute("naked") || declaration.attribute("naked"));
        const auto same_location = [](const std::optional<std::string>& left,
                                      const std::optional<std::string>& right) {
            const auto is_auto = [](const std::optional<std::string>& value) {
                return !value || *value == "auto";
            };
            return (is_auto(left) && is_auto(right)) || left == right;
        };
        if (!placed && !same_location(canonical.result_location, declaration.result_location))
            return false;
        if (!canonical.declarations.empty()) {
            const auto& previous = *canonical.declarations.front();
            const auto previous_naked = previous.attribute("naked") != nullptr;
            const auto declaration_naked = declaration.attribute("naked") != nullptr;
            // An alias and its canonical name select the same registered entry.
            const auto previous_abi = decode_attribute_string(previous.attribute("abi"));
            const auto declaration_abi = decode_attribute_string(declaration.attribute("abi"));
            const auto previous_entry = module_.abi_names.find(previous_abi);
            const auto declaration_entry = module_.abi_names.find(declaration_abi);
            const bool same_abi = previous_abi == declaration_abi ||
                (previous_entry != module_.abi_names.end() &&
                 declaration_entry != module_.abi_names.end() &&
                 previous_entry->second == declaration_entry->second);
            if ((!placed && previous_naked != declaration_naked) || !same_abi ||
                decode_attribute_string(previous.attribute("stack_cleanup")) !=
                    decode_attribute_string(declaration.attribute("stack_cleanup")) ||
                (!placed && !canonical.noreturn() && !declaration.attribute("noreturn") &&
                 decoded_clobbers(previous) != decoded_clobbers(declaration))) return false;
        }
        for (std::size_t index = 0; index < canonical.parameters.size(); ++index) {
            const auto& left = canonical.parameters[index];
            const auto& right = declaration.parameters[index];
            const auto* previous = canonical.declarations.front();
            const auto& previous_parameter = previous->parameters[index];
            if (left.mode != right.mode ||
                !same_type(callable_parameter_type(previous_parameter.type, left.mode),
                           callable_parameter_type(right.type, right.mode)) ||
                (!placed && !same_location(left.physical_location, right.location_name))) return false;
        }
        return true;
    }

    Function make_function(const FunctionDecl& declaration, bool validate_layout = true) {
        Function function;
        function.id = {static_cast<std::uint32_t>(module_.functions.size())};
        function.location = declaration.location;
        function.source_name = declaration.name;
        function.source_unit = declaration.source_unit;
        function.linkage = declaration.linkage;
        if (const auto* effects = declaration.attribute("effects"))
            function.effects = declared_effects(effects->arguments);
        function.result_type = intern_type(declaration.return_type);
        if (validate_layout) validate_atomic_type(function.result_type, declaration.location);
        if (module_.type(function.result_type).is_atomic) {
            diagnostics_.error(declaration.location,
                               "a function result cannot be atomic-qualified");
        }
        function.result_location = declaration.result_location;
        function.variadic = declaration.variadic;
        for (const auto& parameter : declaration.parameters) {
            const auto type = intern_type(parameter.type);
            if (validate_layout) validate_atomic_type(type, parameter.location);
            function.parameters.push_back({parameter.location, parameter.name,
                                           type, parameter.mode,
                                           parameter.location_name, parameter.binding});
        }
        return function;
    }

    void collect_functions(bool skip_templates = false) {
        for (const auto& source : program_.functions) {
            if (resource_failed()) return;
            if (skip_templates && !source->generic_parameters.empty()) continue;
            const auto key = entity_key(source->linkage, source->source_unit, source->name);
            const auto found = function_keys_.find(key);
            FunctionId id;
            if (found == function_keys_.end()) {
                id = {static_cast<std::uint32_t>(module_.functions.size())};
                function_keys_.emplace(key, id);
                // A constant-address context retains helper names/signatures
                // for source lookup, not runtime layout or transport. Its
                // translation-only extents may still require an invocation;
                // the source validator checks their constraints before erasure.
                const bool translation_only = source->attribute("eval_only") || source->has_meta_signature();
                module_.functions.push_back(make_function(*source, !skip_templates || !translation_only));
            } else {
                id = found->second;
                auto& canonical = module_.function(id);
                if (!compatible(canonical, *source)) {
                    diagnostics_.error(source->location,
                                       "incompatible redeclaration of function '" +
                                           source->name + "'");
                    diagnostics_.note(canonical.declarations.front()->name_location, "the other declaration is here");
                }
            }
            auto& canonical = module_.function(id);
            canonical.declarations.push_back(source.get());
            module_.function_ids.emplace(source.get(), id);
            if (source->definition()) {
                if (canonical.definition) {
                    diagnostics_.error(source->location,
                                       "duplicate definition of function '" + source->name + "'");
                    diagnostics_.note(canonical.definition->name_location, "the other declaration is here");
                } else {
                    canonical.definition = source.get();
                }
            }
        }
        order_by_definition(module_.functions, program_.functions,
                            function_keys_, module_.function_ids);
        std::vector<std::uint32_t> ordinals(program_.source_units.size() + 1);
        for (auto& function : module_.functions) {
            if (function.definition) function.unit_ordinal = ordinals[function.unit_index]++;
        }
    }

    template <typename Entity>
    static auto symbol_definition(const Entity& entity) {
        if (entity.definition) return entity.definition;
        for (const auto* declaration : entity.declarations)
            for (const auto& attribute : declaration->attributes)
                if (attribute.name == "alias")
                    return declaration;
        return entity.definition;
    }

    // IDs follow emission order: source units in command-line order and,
    // within a unit, definitions in definition order. An entity without a
    // definition keeps the place of its first declaration.
    template <typename Entity, typename Source, typename Id>
    void order_by_definition(std::vector<Entity>& entities,
                             const std::vector<std::unique_ptr<Source>>& sources,
                             std::unordered_map<std::string, Id>& keys,
                             std::unordered_map<const Source*, Id>& ids) const {
        std::unordered_map<std::string_view, std::size_t> units;
        for (const auto& unit : program_.source_units) units.emplace(unit, units.size());
        std::unordered_map<const Source*, std::size_t> positions;
        for (std::size_t index = 0; index < sources.size(); ++index)
            positions.emplace(sources[index].get(), index);
        std::vector<std::pair<std::size_t, std::size_t>> places;
        places.reserve(entities.size());
        for (const auto& entity : entities) {
            const auto* source = symbol_definition(entity);
            if (!source) source = entity.declarations.front();
            const auto unit = units.find(source->source_unit);
            places.emplace_back(unit == units.end() ? units.size() : unit->second,
                                positions.at(source));
        }
        std::vector<std::uint32_t> order(entities.size());
        std::iota(order.begin(), order.end(), 0U);
        std::stable_sort(order.begin(), order.end(), [&](std::uint32_t left, std::uint32_t right) {
            return places[left] < places[right];
        });
        std::vector<std::uint32_t> renumbered(entities.size());
        std::vector<Entity> sorted;
        sorted.reserve(entities.size());
        for (const auto old : order) {
            renumbered[old] = static_cast<std::uint32_t>(sorted.size());
            sorted.push_back(std::move(entities[old]));
            sorted.back().id = {renumbered[old]};
            sorted.back().unit_index = static_cast<std::uint32_t>(places[old].first);
        }
        entities = std::move(sorted);
        for (auto& entry : keys) entry.second = {renumbered[entry.second.value]};
        for (auto& entry : ids) entry.second = {renumbered[entry.second.value]};
    }

    const FreshRanks& fresh_ranks() {
        if (fresh_ranks_) return *fresh_ranks_;
        std::set<std::pair<std::string, std::uint64_t>> expansions;
        const auto add = [&](const FreshIdentifier* fresh) {
            if (fresh) expansions.emplace(fresh->source_unit, fresh->expansion.value);
        };
        const auto add_labels = [&](auto&& self, const Statement& statement) -> void {
            if (statement.global_label) add(statement.label_fresh.get());
            for (const auto& child : statement.statements) self(self, *child);
            if (statement.first) self(self, *statement.first);
            if (statement.second) self(self, *statement.second);
        };
        for (const auto& function : program_.functions) {
            add(function->fresh.get());
            if (function->body) add_labels(add_labels, *function->body);
        }
        for (const auto& object : program_.objects) add(object->fresh.get());
        for (const auto& label : program_.global_labels) {
            add(label.owner_fresh.get());
            add(label.label_fresh.get());
        }
        auto& ranks = fresh_ranks_.emplace();
        const std::string* unit{};
        std::uint64_t rank{};
        for (const auto& expansion : expansions) {
            if (!unit || *unit != expansion.first) {
                unit = &expansion.first;
                rank = 0;
            }
            ranks.emplace(expansion, ++rank);
        }
        return ranks;
    }

    ContinuationTask<void> finish_functions_async() {
        for (auto& function : module_.functions) {
            if (resource_failed()) co_return;
            for (const auto* declaration : function.declarations) {
                if (declaration->definition()) continue;
                for (const auto& attribute : declaration->attributes) {
                    if (attribute.name == "aligned") {
                        diagnostics_.error(attribute.location,
                                           "aligned requires a function definition");
                    }
                }
            }
            const auto* representative = symbol_definition(function);
            if (!representative) {
                // A naked declaration states the contract that a plain one bounds.
                representative = function.declarations.back();
                for (const auto* declaration : function.declarations)
                    if (declaration->attribute("naked")) representative = declaration;
            }
            std::vector<const Attribute*> address_attributes;
            for (const auto* declaration : function.declarations)
                if (const auto* attribute = declaration->attribute("address")) {
                    address_attributes.push_back(attribute);
                    if (declaration->definition())
                        diagnostics_.error(attribute->location,
                            "address requires a function declaration without a body");
                }
            function.fixed_address = co_await fixed_address_async(
                address_attributes, representative->source_namespace);
            if (function.fixed_address && function.definition &&
                !function.definition->attribute("address"))
                diagnostics_.error(function.definition->location,
                    "function '" + representative->name + "' has a fixed address and cannot also be defined");
            function.location = representative->location;
            function.source_unit = representative->source_unit;
            function.linkage = representative->linkage;
            function.mergeable = function.linkage == Linkage::Global &&
                                 function.definition &&
                                 function.definition->generic_instance;
            function.link_symbol = resolved_link_name(*representative, options_, fresh_ranks());
            if (representative->fresh)
                function.linker_source_name = model_entity_name(representative->name, representative->fresh.get(),
                                                               fresh_ranks());
            if (function.link_symbol.empty()) {
                diagnostics_.error(
                    representative->location,
                    "selected mangling model produced an empty function "
                    "link name");
            }
            function.result_type = intern_type(representative->return_type);
            function.result_location = representative->result_location;
            function.parameters.clear();
            for (const auto& parameter : representative->parameters) {
                function.parameters.push_back({parameter.location, parameter.name,
                                               intern_type(parameter.type), parameter.mode,
                                               parameter.location_name, parameter.binding});
            }

            const auto abi_text = decode_attribute_string(representative->attribute("abi"));
            const auto selected = abi_text.empty() ? options_.abi : abi_text;
            const auto* interrupt = representative->attribute("interrupt");
            function.abi_explicit = interrupt || !abi_text.empty();
            const bool twice = function.returns_twice();
            if (twice) {
                for (const auto& parameter : function.parameters)
                    if (parameter.mode != ParameterMode::In)
                        diagnostics_.error(parameter.location, "returns_twice requires only 'in' parameters");
            }
            // A naked entry and a second return both need a fixed interface.
            function.abi_contract =
                !function.variadic && !function.abi_explicit && function.definition &&
                        function.linkage != Linkage::Global &&
                        !representative->attribute("naked") && !twice
                    ? AbiContract::Dynamic
                    : AbiContract::Registered;
            const auto* selected_abi =
                find_abi(target_, selected, options_.target);
            for (const auto* declaration : function.declarations) {
                const auto* other = declaration->attribute("interrupt");
                if (bool(other) != bool(interrupt) ||
                    (other && decode_attribute_string(other) != decode_attribute_string(interrupt)))
                    diagnostics_.error(declaration->location, "conflicting interrupt attributes");
            }
            if (interrupt) {
                const auto name = decode_attribute_string(interrupt);
                const AbiEntry* entry{};
                std::string known;
                const auto enabled = [&](const auto& feature) { return resolved_target_feature(options_, feature); };
                for (const auto& abi : model_registry().abis()) {
                    if (abi.interrupt.empty() || abi.architecture != target_.architecture ||
                        abi.address_bits != target_.address_bits(options_.target) ||
                        !std::ranges::all_of(abi.required_features, enabled) ||
                        std::ranges::any_of(abi.forbidden_features, enabled)) continue;
                    for (const auto& spelling : abi.interrupt) {
                        if (!known.empty()) known += ", ";
                        known += spelling;
                        if (spelling != name) continue;
                        if (entry) diagnostics_.error(interrupt->location, "ambiguous interrupt ABI '" + name + "'");
                        entry = &abi;
                    }
                }
                if (!entry) {
                    diagnostics_.error(interrupt->location, "no registered interrupt ABI '" + name +
                        "' for selected target" + (known.empty() ? "" : " (known names are " + known + ")"));
                } else {
                    function.abi = entry->id;
                    if (!is_void(module_, function.result_type) || function.variadic ||
                        function.result_location || twice || representative->attribute("naked") ||
                        representative->attribute("raw_inline") || representative->attribute("clobber") ||
                        (representative->attribute("abi") && !representative->attribute("abi")->implied))
                        diagnostics_.error(interrupt->location,
                            "interrupt requires a managed nonvariadic void function with its own ABI");
                    for (std::size_t i = 0; i < function.parameters.size(); ++i) {
                        const auto& p = function.parameters[i];
                        const auto& type = module_.type(p.type);
                        const bool frame = i == 0 && entry->frame_parameter && type.kind == Type::Kind::Pointer;
                        const bool error = i == 1 && entry->error_code &&
                            type.kind == Type::Kind::Builtin && type.builtin == BuiltinType::U64;
                        if ((!frame && !error) || p.mode != ParameterMode::In || p.physical_location)
                            diagnostics_.error(p.location, "interrupt ABI '" + name +
                                "' has no rule for parameter " + std::to_string(i + 1));
                    }
                }
            } else if (selected_abi) {
                const auto* abi = selected_abi;
                function.abi = abi->id;
                if (abi->no_caller && (!function.noreturn() || !is_void(module_, function.result_type) ||
                    function.result_location || twice || representative->attribute("naked") ||
                    representative->attribute("raw_inline") ||
                    std::ranges::any_of(function.parameters, [](const auto& p) {
                        return p.mode != ParameterMode::In || !automatic(p.physical_location);
                    })))
                    diagnostics_.error(representative->location,
                        "entry ABI requires a managed noreturn void function with automatic input parameters");
                const auto* abi_attribute = representative->attribute("abi");
                if (!abi_text.empty() && !abi->function_selectable &&
                    !(abi_attribute && abi_attribute->implied)) {
                    diagnostics_.error(
                        representative->location,
                        "ABI model '" + abi->canonical_name +
                            "' is not function-selectable");
                }
            } else {
                diagnostics_.error(
                    representative->location,
                    "unknown ABI model '" + selected + "' for target '" +
                        options_.target + "'");
            }

            std::size_t variadic_attributes{};
            const Attribute* variadic_attribute{};
            for (const auto* declaration : function.declarations) {
                for (const auto& attribute : declaration->attributes) {
                    if (attribute.name != "variadic") continue;
                    ++variadic_attributes;
                    if (!variadic_attribute) variadic_attribute = &attribute;
                    if (!declaration->definition()) {
                        diagnostics_.error(
                            attribute.location,
                            "variadic state bindings are allowed only on a definition");
                    }
                }
            }
            if (function.variadic) {
                for (const auto& parameter : function.parameters) {
                    if (parameter.mode != ParameterMode::In) {
                        diagnostics_.error(
                            parameter.location,
                            "every fixed parameter of a variadic function must use 'in'");
                    }
                    if (!target_.supports_manual_variadic_parameters &&
                        !automatic(parameter.physical_location)) {
                        diagnostics_.error(parameter.location, std::string(target_.architecture) +
                            " variadic interfaces require automatic fixed-parameter locations");
                    }
                }
                if (!selected_abi || !selected_abi->variadic_supported) {
                    diagnostics_.error(
                        representative->location,
                        "ABI model '" + selected +
                            "' does not define variadic lowering");
                }
                if (variadic_attributes > 1) {
                    diagnostics_.error(
                        representative->location,
                        "a variadic definition accepts at most one variadic attribute");
                }
                if (variadic_attributes != 0 && selected_abi &&
                    variadic_attribute) {
                    const auto* attribute = variadic_attribute;
                    for (const auto& declaration : attribute->variadic_bindings) {
                        const auto state = std::find_if(
                            selected_abi->variadic_states.begin(),
                            selected_abi->variadic_states.end(),
                            [&](const AbiVariadicState& candidate) {
                                const auto enabled = [&](const std::string& feature) {
                                    return resolved_target_feature(options_, feature);
                                };
                                return candidate.canonical_name == declaration.state &&
                                       std::ranges::all_of(candidate.required_features, enabled) &&
                                       std::ranges::none_of(candidate.forbidden_features, enabled);
                            });
                        if (state == selected_abi->variadic_states.end()) {
                            diagnostics_.error(
                                declaration.location,
                                "unknown variadic ABI state '" + declaration.state + "'");
                            continue;
                        }
                        const auto type = variadic_state_type(state->type);
                        if (!type || !same_type(type, declaration.type)) {
                            diagnostics_.error(
                                declaration.location,
                                "variadic state '" + declaration.state +
                                    "' requires binding type '" + state->type + "'");
                            continue;
                        }
                        VariadicBinding binding;
                        binding.location = declaration.location;
                        binding.name = declaration.name;
                        binding.type = intern_type(declaration.type);
                        binding.state = state->id;
                        binding.binding = declaration.binding;
                        for (const auto& field : state->fields) {
                            const auto& source =
                                selected_abi->variadic_states[field.state.value];
                            binding.fields.push_back(
                                {field.state,
                                 intern_type(variadic_state_type(source.type)),
                                 field.offset});
                        }
                        binding.record_bytes = state->record_bytes;
                        binding.record_alignment = state->record_alignment;
                        function.variadic_bindings.push_back(std::move(binding));
                    }
                }
            } else if (variadic_attributes != 0) {
                diagnostics_.error(
                    representative->location,
                    "variadic attribute requires a variadic function definition");
            }
            if (const auto section = decode_attribute_string(
                    representative->attribute("section")); !section.empty()) {
                function.section = section;
            }
            if (function.definition) {
                function.minimum_alignment = co_await parse_alignment_async(
                    function.definition->attributes, "function definition",
                    function.definition->source_namespace);
            }
            std::vector<const Attribute*> symbol_attributes;
            std::vector<const Attribute*> indirection_attributes;
            for (const auto* declaration : function.declarations) {
                for (const auto& attribute : declaration->attributes) {
                    if (attribute.name == "weak" ||
                        attribute.name == "visibility") {
                        symbol_attributes.push_back(&attribute);
                    }
                    if (attribute.name == "alias" ||
                        attribute.name == "weakref") {
                        indirection_attributes.push_back(&attribute);
                    }
                }
            }
            parse_symbol_indirection_attributes(
                indirection_attributes, function.alias_target,
                function.weakref_target);
            parse_symbol_attributes(symbol_attributes, function, representative->location);
            bool hot{};
            bool cold{};
            for (const auto& attribute : representative->attributes) {
                const auto marker = [&](std::string_view name) {
                    if (attribute.name != name) return false;
                    if (!attribute.arguments.empty()) {
                        diagnostics_.error(
                            attribute.location,
                            std::string(name) + " does not take arguments");
                    }
                    return true;
                };
                hot = marker("hot") || hot;
                cold = marker("cold") || cold;
                function.used = marker("used") || function.used;
                function.retain = marker("retain") || function.retain;
                function.no_stack_protector =
                    marker("no_stack_protector") ||
                    function.no_stack_protector;
                if (attribute.name == "no_sanitize") {
                    if (attribute.arguments.size() != 1) {
                        diagnostics_.error(
                            attribute.location,
                            "no_sanitize requires one instrumentation-name string");
                    } else if (const auto name = decode_string_literal(
                                   attribute.arguments.front());
                               !name || name->empty()) {
                        diagnostics_.error(
                            attribute.location,
                            "no_sanitize requires one nonempty instrumentation-name string");
                    } else {
                        function.no_sanitize.push_back(*name);
                    }
                }
            }
            if (hot && cold) {
                diagnostics_.error(representative->location,
                                   "a function cannot be both hot and cold");
            } else if (hot) {
                function.temperature = FunctionTemperature::Hot;
            } else if (cold) {
                function.temperature = FunctionTemperature::Cold;
            }
            if ((function.used || function.retain) && !function.definition &&
                !function.alias_target) {
                diagnostics_.error(
                    representative->location,
                    std::string(function.retain ? "retain" : "used") +
                        " requires a function definition");
            }
            if (const auto* attribute = function.definition
                    ? function.definition->attribute("fp_exceptions") : nullptr;
                attribute && attribute->arguments.size() == 1) {
                function.exception_behavior =
                    floating::exception_behavior(attribute->arguments.front());
            }
            function.naked = representative->attribute("naked") != nullptr;
            // Validate each list, but only the definition grants its body scratch registers.
            for (const auto* decl : function.declarations) for (const auto& attribute : decl->attributes) {
                if (attribute.name == "naked" && !attribute.arguments.empty()) {
                    diagnostics_.error(attribute.location, "naked does not take arguments");
                }
                if (attribute.name != "clobber") continue;
                for (const auto& argument : attribute.arguments) {
                    const auto value = decode_string_literal(argument);
                    if (!value) {
                        diagnostics_.error(attribute.location,
                                           "clobber arguments must be string literals");
                    } else {
                        if (decl == representative) function.clobbers.push_back(*value);
                        if (*value != "memory" && *value != "flags") {
                            const auto* entry = find_register(target_, *value);
                            const auto instruction_resource = std::any_of(
                                target_.instructions.begin(),
                                target_.instructions.end(),
                                [&](const InstructionEntry& instruction) {
                                    const auto contains = [&](const auto& resources) {
                                        return std::find(resources.begin(),
                                                         resources.end(), *value) !=
                                               resources.end();
                                    };
                                    return contains(instruction.implicit_reads) ||
                                           contains(instruction.implicit_writes);
                                });
                            if (!entry && !instruction_resource) {
                                diagnostics_.error(
                                    attribute.location,
                                    "unknown target resource in clobber: '" +
                                        *value + "'");
                            } else if (entry && entry->compiler_owned) {
                                diagnostics_.error(
                                    attribute.location,
                                    "clobber cannot name compiler-owned "
                                    "register '" + *value + "'");
                            }
                        }
                    }
                }
            }
            // Without an ABI base, nothing else states an external
            // interface's clobbers.
            if (!function.definition && !function.alias_target &&
                fully_custom(module_, function)) {
                for (const auto* declaration : function.declarations) {
                    if (!declaration->attribute("clobber")) {
                        diagnostics_.error(
                            declaration->location,
                            "a fully custom unresolved declaration requires "
                            "a clobber attribute; clobber() declares no extra "
                            "clobbers");
                    }
                }
            }
            if (!function.definition) {
                function.ownership = BodyOwnership::None;
            } else {
                function.ownership = BodyOwnership::ManagedAst;
                if (function.naked) validate_naked_interface(function);
            }
            if (function.definition && function.definition->body) {
                collect_labels(function, *function.definition->body);
            }
        }
    }

    void collect_labels(Function& function, const Statement& statement) {
        if (statement.kind == Statement::Kind::Label) {
            const auto label_location = statement.label_location.valid()
                ? statement.label_location : statement.location;
            NameLookupContext context;
            context.label_binding = statement.label_binding;
            NameUse name(statement.label_name, label_location);
            name.context = &context;
            const bool public_collision = std::any_of(function.labels.begin(), function.labels.end(),
                [&](LabelId id) {
                    const auto& existing = module_.labels.at(id.value);
                    return (statement.global_label || existing.is_global) &&
                           existing.source_name == statement.label_name;
                });
            if (public_collision || module_.label(function.id, name)) {
                diagnostics_.error(statement.location,
                                   "duplicate label '" + statement.label_name + "'");
            } else {
                const LabelId id{static_cast<std::uint32_t>(module_.labels.size())};
                const auto qualified =
                    function.source_name + "::" + statement.label_name;
                std::string symbol, source_spelling;
                if (statement.global_label) {
                    const auto* owner = function.definition
                        ? function.definition : function.declarations.back();
                    symbol = resolved_label_link_name(
                        qualified, statement.attributes, statement.location,
                        owner->fresh.get(), statement.label_fresh.get(), &source_spelling);
                    if (function.linkage != Linkage::Global ||
                        function.abi_contract != AbiContract::Registered) {
                        diagnostics_.error(
                            statement.location,
                            "a global label definition requires a global stable-ABI function");
                    }
                    if (function.definition &&
                        function.definition->attribute("always_inline")) {
                        diagnostics_.error(
                            statement.location,
                            "a function containing a global label cannot be always_inline");
                    }
                } else if (std::ranges::any_of(statement.attributes, [](const Attribute& attribute) {
                    return attribute.name != "likely" && attribute.name != "unlikely";
                })) {
                    diagnostics_.error(statement.location,
                                       "only likely and unlikely are valid on a local label");
                }
                module_.labels.push_back(
                    {id, function.id, statement.location,
                     statement.label_name, qualified, std::move(symbol), {},
                     &statement, statement.global_label,
                     NameKey{statement.label_name, label_location}, statement.label_binding});
                module_.labels.back().linker_source_name = std::move(source_spelling);
                function.labels.push_back(id);
            }
        }
        for (const auto& child : statement.statements) collect_labels(function, *child);
        if (statement.first) collect_labels(function, *statement.first);
        if (statement.second) collect_labels(function, *statement.second);
    }

    std::string resolved_label_link_name(
        std::string_view qualified_name,
        const std::vector<Attribute>& attributes,
        SourceLocation location,
        const FreshIdentifier* owner_fresh = nullptr,
        const FreshIdentifier* label_fresh = nullptr,
        std::string* source_spelling = nullptr) {
        const Attribute* link_name{};
        for (const auto& attribute : attributes) {
            if (attribute.name == "likely" || attribute.name == "unlikely") continue;
            if (attribute.name != "link_name") {
                diagnostics_.error(
                    attribute.location,
                    "attribute '" + attribute.name +
                        "' is not valid on a global label");
                continue;
            }
            if (link_name) {
                diagnostics_.error(attribute.location,
                                   "global label has more than one link_name attribute");
                continue;
            }
            link_name = &attribute;
        }
        std::string model_name(qualified_name);
        if (owner_fresh || label_fresh) {
            const auto split = qualified_name.rfind("::");
            if (split != std::string_view::npos) {
                model_name = model_entity_name(qualified_name.substr(0, split), owner_fresh, fresh_ranks());
                model_name += "::";
                model_name += label_fresh
                    ? fresh_link_stem(*label_fresh, fresh_ranks())
                    : std::string(qualified_name.substr(split + 2));
            }
        }
        if (source_spelling && model_name != qualified_name) *source_spelling = model_name;
        std::string result;
        if (link_name) {
            result = decode_attribute_string(link_name);
            if (link_name->arguments.size() != 1 || result.empty()) {
                diagnostics_.error(
                    link_name->location,
                    "global-label link_name requires one nonempty string literal");
            }
        } else {
            result = encode_model_link_name(model_name, true, options_.mangling);
        }
        if (result.empty()) {
            diagnostics_.error(
                location,
                "selected mangling model produced an empty global-label link name");
        }
        return result;
    }

    Function* find_global_label_function(std::string_view name,
                                         SourceLocation location) {
        Function* result{};
        for (auto& function : module_.functions) {
            if (function.source_name != name) continue;
            if (result) {
                diagnostics_.error(
                    location,
                    "global label owner '" + std::string(name) +
                        "' is ambiguous");
                return nullptr;
            }
            result = &function;
        }
        if (!result) {
            diagnostics_.error(
                location,
                "global label refers to unknown function '" +
                    std::string(name) + "'");
        }
        return result;
    }

    void finish_global_labels() {
        for (const auto& declaration : program_.global_labels) {
            const auto split = declaration.qualified_name.rfind("::");
            if (split == std::string::npos) {
                diagnostics_.error(
                    declaration.location,
                    "a global label declaration requires a qualified label name");
                continue;
            }
            const auto function_name =
                std::string_view(declaration.qualified_name).substr(0, split);
            auto* function =
                find_global_label_function(function_name, declaration.location);
            if (!function) continue;
            if (function->linkage != Linkage::Global ||
                function->abi_contract != AbiContract::Registered) {
                diagnostics_.error(
                    declaration.location,
                    "a global label declaration requires a global stable-ABI function");
            }
            const auto symbol = resolved_label_link_name(
                declaration.qualified_name, declaration.attributes,
                declaration.location, declaration.owner_fresh.get(),
                declaration.label_fresh.get());
            auto found = std::find_if(
                module_.labels.begin(), module_.labels.end(),
                [&](const Label& label) {
                    return label.owner == function->id &&
                           label.qualified_name == declaration.qualified_name;
                });
            if (found != module_.labels.end()) {
                if (!found->is_global) {
                    diagnostics_.error(
                        declaration.location,
                        "global label declaration disagrees with a local label definition");
                } else if (found->link_symbol != symbol) {
                    diagnostics_.error(
                        declaration.location,
                        "global label declarations use different link names for '" +
                            declaration.qualified_name + "'");
                }
                found->declarations.push_back(&declaration);
                continue;
            }
            if (function->definition) {
                diagnostics_.error(
                    declaration.location,
                    "global label declaration has no matching definition in function '" +
                        function->source_name + "'");
                continue;
            }
            const LabelId id{
                static_cast<std::uint32_t>(module_.labels.size())};
            module_.labels.push_back(
                {id, function->id, declaration.location,
                 declaration.qualified_name.substr(split + 2),
                 declaration.qualified_name, symbol, {&declaration}, nullptr,
                 true, NameKey{declaration.qualified_name.substr(split + 2)}, {}});
        }
    }

    void validate_naked_interface(const Function& function) {
        // A target that places naked endpoints accepts automatic ones and a
        // variadic interface.
        if (target_.places_naked_endpoints) return;
        if (function.variadic) {
            diagnostics_.error(function.location,
                               "naked function cannot have a variadic interface");
        }
        for (const auto& parameter : function.parameters) {
            if (automatic(parameter.physical_location)) {
                diagnostics_.error(parameter.location,
                                   "naked requires a complete manual ABI; parameter '" +
                                       parameter.name + "' has an automatic endpoint");
            }
        }
        const auto& result = module_.type(function.result_type);
        const bool is_void = result.kind == Type::Kind::Builtin &&
                             result.builtin == BuiltinType::Void;
        if (!is_void && automatic(function.result_location)) {
            diagnostics_.error(function.location,
                               "naked function with a non-void result requires an explicit result location");
        }
    }

    bool completes_array(TypeId complete, TypeId incomplete) {
        const auto& left = module_.type(complete);
        const auto& right = module_.type(incomplete);
        return left.kind == Type::Kind::Array && right.kind == Type::Kind::Array &&
            left.lanes != 0 && right.lanes == 0 && left.element && right.element &&
            left.is_const == right.is_const && left.is_volatile == right.is_volatile &&
            module_.without_may_alias(*left.element) == module_.without_may_alias(*right.element);
    }

    Object make_object(const ObjectDecl& declaration, bool allow_inferred_bounds) {
        Object object;
        object.id = {static_cast<std::uint32_t>(module_.objects.size())};
        object.location = declaration.location;
        object.source_name = declaration.name;
        object.source_unit = declaration.source_unit;
        object.linkage = declaration.linkage;
        object.type = intern_type(declaration.type);
        // A symbolic-address query may precede byte/brace initializer
        // materialization elsewhere in the input. Keep that array's identity
        // and element type without inventing an extent. Layout queries still
        // return unavailable, and final HIR requires the completed bound.
        // An incomplete array declaration has no extent until a definition.
        const bool omitted_bound = declaration.type && declaration.type->kind == cross::Type::Kind::Array &&
            declaration.type->lanes == 0 && !declaration.type->array_bound;
        const bool pending_bound = omitted_bound &&
            (allow_inferred_bounds || !declaration.initializer) &&
            (declaration.initializer || declaration.linkage == Linkage::Group);
        validate_atomic_type(object.type, declaration.location, pending_bound);
        return object;
    }

    void collect_objects(bool allow_inferred_bounds = false) {
        for (const auto& source : program_.objects) {
            if (resource_failed()) return;
            const ObjectDecl* entity = source.get();
            if (source->linkage == Linkage::Group && !source->initializer) {
                for (const auto* candidate : program_.objects_named(source->name)) {
                    if (candidate->fresh != source->fresh) continue;
                    if (candidate->linkage == Linkage::Static) {
                        if (candidate->source_unit == source->source_unit) {
                            entity = candidate;
                            break;
                        }
                    } else if (candidate->initializer || candidate->linkage == Linkage::Global)
                        entity = candidate;
                }
            }
            const auto key = entity_key(entity->linkage, entity->source_unit, entity->name);
            const auto found = object_keys_.find(key);
            ObjectId id;
            if (found == object_keys_.end()) {
                id = {static_cast<std::uint32_t>(module_.objects.size())};
                object_keys_.emplace(key, id);
                module_.objects.push_back(make_object(*source, allow_inferred_bounds));
            } else {
                id = found->second;
                auto& canonical_type = module_.objects[id.value].type;
                const auto type = intern_type(source->type);
                // A may_alias typedef denotes the same type, and a complete
                // array completes an incomplete array declaration.
                if (completes_array(type, canonical_type)) canonical_type = type;
                else if (!completes_array(canonical_type, type) &&
                         module_.without_may_alias(canonical_type) != module_.without_may_alias(type)) {
                    diagnostics_.error(source->location,
                                       "incompatible redeclaration of object '" + source->name + "'");
                    diagnostics_.note(module_.objects[id.value].declarations.front()->name_location,
                                      "the other declaration is here");
                }
            }
            auto& canonical = module_.objects[id.value];
            canonical.declarations.push_back(source.get());
            module_.object_ids.emplace(source.get(), id);
            const bool indirection =
                object_attribute(*source, "alias") != nullptr ||
                object_attribute(*source, "weakref") != nullptr;
            if (source->initializer ||
                (source->linkage != Linkage::Group && !indirection)) {
                if (canonical.definition) {
                    diagnostics_.error(source->location,
                                       "duplicate definition of object '" + source->name + "'");
                    const auto* bare = !canonical.definition->initializer ? canonical.definition
                        : !source->initializer ? source.get() : nullptr;
                    if (bare)
                        diagnostics_.note(bare->location, std::string("'") +
                            (bare->linkage == Linkage::Static ? "static" : "global") +
                            "' defines the object even without an initializer; without the keyword, "
                            "this would only declare it");
                    if (bare != canonical.definition)
                        diagnostics_.note(canonical.definition->location, "earlier definition is here");
                } else {
                    canonical.definition = source.get();
                    canonical.provides_storage = object_attribute(*source, "storage") != nullptr;
                }
            }
        }
        order_by_definition(module_.objects, program_.objects,
                            object_keys_, module_.object_ids);
    }

    ContinuationTask<void> finish_objects_async() {
        for (auto& object : module_.objects) {
            if (resource_failed()) co_return;
            const auto* representative = symbol_definition(object);
            if (!representative) representative = object.declarations.back();
            if (object.definition)
                (void)complete_object_type(object.type, representative->location);
            object.location = representative->location;
            object.source_unit = representative->source_unit;
            object.linkage = representative->linkage;
            object.link_symbol = resolved_link_name(*representative, options_, fresh_ranks());
            if (representative->fresh)
                object.linker_source_name = model_entity_name(representative->name, representative->fresh.get(),
                                                             fresh_ranks());
            if (object.link_symbol.empty()) {
                diagnostics_.error(
                    representative->location,
                    "selected mangling model produced an empty object link "
                    "name");
            }
            if (const auto section = decode_attribute_string(
                    object_attribute(*representative, "section"));
                !section.empty()) {
                object.section = section;
            }
            for (const auto& attribute : representative->attributes) {
                if (attribute.name != "constructor" && attribute.name != "destructor") continue;
                // The semantic pass diagnoses a table the profile lacks.
                const auto& table = attribute.name == "constructor"
                    ? options_.constructor_table : options_.destructor_table;
                if (!table) continue;
                // An entry, or an array of entries, the table's calls take.
                const auto entry = intern_type(pointer_type(function_type(
                    builtin_type(BuiltinType::Void), {}, false, table->abi)));
                auto type = object.type;
                if (const auto& stored = module_.type(type);
                    stored.kind == Type::Kind::Array && stored.element)
                    type = *stored.element;
                if (module_.unqualified(type) != entry) {
                    diagnostics_.error(attribute.location, "an object with attribute '" +
                        attribute.name + "' must have the entry type of table '" + table->name +
                        "', a pointer to a function without parameters or result under ABI '" +
                        (table->abi.empty() ? options_.abi : table->abi) +
                        "', or be an array of such pointers");
                    continue;
                }
                if (const auto section = co_await table_section_async(
                        attribute, *table, source_namespace(object.source_name))) {
                    object.section = *section;
                    object.table_entry = true;
                }
            }
            object.minimum_alignment = co_await parse_alignment_async(
                representative->attributes, "an object definition",
                source_namespace(object.source_name));
            // The runtime walks a table's entries without gaps.
            if (object.table_entry &&
                object.minimum_alignment >
                    layout_alignment(module_, object.type, target_).value_or(1)) {
                const auto* aligned = object_attribute(*representative, "aligned");
                diagnostics_.error(aligned ? aligned->location : object.location,
                    "an initializer table entry cannot be aligned beyond its type, "
                    "since the table's entries follow one another without padding");
            }
            std::vector<const Attribute*> symbol_attributes;
            std::vector<const Attribute*> indirection_attributes;
            for (const auto* declaration : object.declarations) {
                for (const auto& attribute : declaration->attributes) {
                    if (attribute.name == "weak" ||
                        attribute.name == "visibility") {
                        symbol_attributes.push_back(&attribute);
                    }
                    if (attribute.name == "alias" ||
                        attribute.name == "weakref") {
                        indirection_attributes.push_back(&attribute);
                    }
                }
            }
            parse_symbol_indirection_attributes(
                indirection_attributes, object.alias_target,
                object.weakref_target);
            parse_symbol_attributes(symbol_attributes, object, representative->location);
            object.is_thread_local =
                object_attribute(*representative, "thread_local") != nullptr;
            std::vector<const Attribute*> address_attributes;
            for (const auto* declaration : object.declarations)
                if (const auto* attribute = object_attribute(*declaration, "address")) {
                    address_attributes.push_back(attribute);
                    if (declaration == object.definition)
                        diagnostics_.error(attribute->location,
                            "address requires an object declaration that is not a definition");
                }
            object.fixed_address = co_await fixed_address_async(
                address_attributes, source_namespace(object.source_name));
            if (object.fixed_address) {
                if (object.definition && !object_attribute(*object.definition, "address"))
                    diagnostics_.error(object.definition->location,
                        "object '" + object.source_name + "' has a fixed address and cannot also be defined");
                if (object.alias_target || object.weakref_target || object.is_thread_local)
                    diagnostics_.error(address_attributes.front()->location,
                        "address cannot be combined with alias, weakref, or thread_local");
            }
            object.tls_model = decode_attribute_string(
                object_attribute(*representative, "tls_model"));
            if (object.is_thread_local) check_tls(object, *representative);
            object.literal = representative->literal;
        }
    }

    void check_tls(Object& object, const ObjectDecl& declaration) {
        const auto* selection = object_attribute(declaration, "tls_model");
        const auto location = selection ? selection->location : object_attribute(declaration, "thread_local")->location;
        const auto* profile = model_registry().find_profile(options_.profile);
        if (profile && profile->tls_models) {
            const auto& models = *profile->tls_models;
            const auto allows = [&](std::string_view name) {
                return std::ranges::find(models, name) != models.end();
            };
            if (models.empty()) {
                diagnostics_.error(location, "profile '" + options_.profile + "' does not support thread_local");
                return;
            }
            if (selection && !object.tls_model.empty() && !allows(object.tls_model)) {
                diagnostics_.error(location, "profile '" + options_.profile +
                    "' does not support TLS model '" + object.tls_model + "'");
                return;
            }
            // A dynamic access is never selected implicitly.
            if (!selection && !(allows("local-exec") && allows("initial-exec"))) {
                if (allows("local-exec")) object.tls_model = "local-exec";
                else if (allows("initial-exec")) object.tls_model = "initial-exec";
                else diagnostics_.error(location, "profile '" + options_.profile + "' requires an explicit tls_model");
            }
        }
        if (!target_.descriptor_tls && (object.tls_model == "local-dynamic" || object.tls_model == "global-dynamic"))
            diagnostics_.error(location, "TLS model '" + object.tls_model +
                "' requires a hidden resolver call on this target, which supports only local-exec and initial-exec");
    }

    static bool alias_compatible(const Function& alias,
                                 const Function& target) {
        if (alias.result_type != target.result_type ||
            alias.parameters.size() != target.parameters.size() ||
            alias.result_location != target.result_location ||
            alias.abi != target.abi || alias.variadic != target.variadic ||
            alias.clobbers != target.clobbers) {
            return false;
        }
        for (std::size_t index = 0; index < alias.parameters.size(); ++index) {
            const auto& left = alias.parameters[index];
            const auto& right = target.parameters[index];
            if (left.type != right.type || left.mode != right.mode ||
                left.physical_location != right.physical_location) {
                return false;
            }
        }
        return true;
    }

    void finish_symbol_indirections() {
        for (auto& function : module_.functions) {
            if (function.alias_target && function.weakref_target) {
                diagnostics_.error(
                    function.location,
                    "alias and weakref cannot be combined on one function");
            }
            if (function.alias_target) {
                if (function.definition) {
                    diagnostics_.error(function.location,
                                       "alias function cannot have a body");
                }
                const auto target = std::find_if(
                    module_.functions.begin(), module_.functions.end(),
                    [&](const Function& candidate) {
                        return candidate.id != function.id &&
                               candidate.link_symbol == *function.alias_target;
                    });
                if (target == module_.functions.end() || !target->definition) {
                    diagnostics_.error(
                        function.location,
                        "function alias target '" + *function.alias_target +
                            "' is not a definition in this compilation group");
                } else if (!alias_compatible(function, *target)) {
                    diagnostics_.error(
                        function.location,
                        "function alias target '" + *function.alias_target +
                            "' has an incompatible type or ABI");
                } else {
                    target->used = target->used || function.used;
                    target->retain = target->retain || function.retain;
                    // Callers that this module does not see may use the alias.
                    stabilize_function_address(module_, target->id);
                }
            }
            if (function.weakref_target) {
                if (function.definition) {
                    diagnostics_.error(function.location,
                                       "weakref function cannot have a body");
                }
                if (function.weak) {
                    diagnostics_.error(
                        function.location,
                        "weakref already supplies weak binding and cannot be combined with weak");
                }
                if (function.visibility != SymbolVisibility::Default) {
                    diagnostics_.error(
                        function.location,
                        "weakref cannot have non-default visibility");
                }
                const auto existing_function = std::any_of(
                    module_.functions.begin(), module_.functions.end(),
                    [&](const Function& candidate) {
                        return candidate.id != function.id &&
                               !candidate.weakref_target &&
                               candidate.link_symbol ==
                                   *function.weakref_target;
                    });
                const auto existing_object = std::any_of(
                    module_.objects.begin(), module_.objects.end(),
                    [&](const Object& candidate) {
                        return !candidate.weakref_target &&
                               candidate.link_symbol ==
                                   *function.weakref_target;
                    });
                if (existing_function || existing_object) {
                    diagnostics_.error(
                        function.location,
                        "weakref target '" + *function.weakref_target +
                            "' is already declared in this compilation group");
                }
                function.link_symbol = *function.weakref_target;
            }
        }
        for (const auto& function : module_.functions) {
            if (function.retain && function.section)
                module_.retained_code_sections.insert(*function.section);
        }

        for (auto& object : module_.objects) {
            if (object.alias_target && object.weakref_target) {
                diagnostics_.error(
                    object.location,
                    "alias and weakref cannot be combined on one object");
            }
            if (object.alias_target) {
                if (object.definition) {
                    diagnostics_.error(object.location,
                                       "alias object cannot have an initializer");
                }
                const auto target = std::find_if(
                    module_.objects.begin(), module_.objects.end(),
                    [&](const Object& candidate) {
                        return candidate.id != object.id &&
                               candidate.link_symbol == *object.alias_target;
                    });
                if (target == module_.objects.end() || !target->definition) {
                    diagnostics_.error(
                        object.location,
                        "object alias target '" + *object.alias_target +
                            "' is not a definition in this compilation group");
                } else if (object.type != target->type ||
                           object.minimum_alignment !=
                               target->minimum_alignment ||
                           object.is_thread_local != target->is_thread_local ||
                           object.tls_model != target->tls_model) {
                    diagnostics_.error(
                        object.location,
                        "object alias target '" + *object.alias_target +
                            "' has an incompatible type, alignment, or storage contract");
                }
            }
            if (object.weakref_target) {
                if (object.definition) {
                    diagnostics_.error(object.location,
                                       "weakref object cannot have an initializer");
                }
                if (object.weak) {
                    diagnostics_.error(
                        object.location,
                        "weakref already supplies weak binding and cannot be combined with weak");
                }
                if (object.visibility != SymbolVisibility::Default) {
                    diagnostics_.error(
                        object.location,
                        "weakref cannot have non-default visibility");
                }
                const auto existing_function = std::any_of(
                    module_.functions.begin(), module_.functions.end(),
                    [&](const Function& candidate) {
                        return !candidate.weakref_target &&
                               candidate.link_symbol ==
                                   *object.weakref_target;
                    });
                const auto existing_object = std::any_of(
                    module_.objects.begin(), module_.objects.end(),
                    [&](const Object& candidate) {
                        return candidate.id != object.id &&
                               !candidate.weakref_target &&
                               candidate.link_symbol ==
                                   *object.weakref_target;
                    });
                if (existing_function || existing_object) {
                    diagnostics_.error(
                        object.location,
                        "weakref target '" + *object.weakref_target +
                            "' is already declared in this compilation group");
                }
                object.link_symbol = *object.weakref_target;
            }
        }
    }

    // Repeated local names in link symbols and in the source names that the
    // object records.
    void number_local_names() {
        const auto* mangling = model_registry().find_mangling(options_.mangling);
        const bool number_links = mangling && mangling->local;
        std::unordered_set<std::string> sources;
        const auto source_spelling = [](const auto& entity) -> const std::string& {
            return entity.linker_source_name.empty() ? entity.source_name : entity.linker_source_name;
        };
        for (const auto& function : module_.functions)
            if (!has_repeatable_name(function)) sources.insert(source_spelling(function));
        for (const auto& object : module_.objects)
            if (!has_repeatable_name(object)) sources.insert(source_spelling(object));
        for (const auto& label : module_.labels) {
            if (!label.is_global) continue;
            sources.insert(label.linker_source_name.empty() ? label.qualified_name : label.linker_source_name);
        }
        // The source key gets the same disambiguation an unmangled
        // local link name would get in this compilation group.
        const auto number_source = [&](auto& entity) {
            const auto spelling = source_spelling(entity);
            if (const auto ordinal = first_free_name(sources, spelling))
                entity.linker_source_name = spelling + '.' + std::to_string(ordinal);
        };
        for (auto& function : module_.functions) {
            const bool local = has_repeatable_name(function);
            if (!options_.profile_sample_use.empty()) {
                // The file component depends on linkage after whole-program internalization.
                std::string_view name = function.link_symbol;
                if (local && !number_links && function.linkage == Linkage::Static)
                    name = sample::local_symbol(name);
                function.line_identity = sample::escape_token(name);
            }
            if (local) number_source(function);
        }
        for (auto& object : module_.objects)
            if (has_repeatable_name(object)) number_source(object);
        number_repeated_local_names(std::array{&module_}, options_);
    }

    void diagnose_symbol_collisions() {
        std::unordered_map<std::string, SourceLocation> symbols;
        const auto add = [&](std::string_view symbol, SourceLocation location,
                             std::string_view source_name) {
            const auto [found, inserted] = symbols.emplace(std::string(symbol), location);
            if (!inserted) {
                diagnostics_.error(location, "link symbol '" + std::string(symbol) +
                                                 "' is shared by distinct entities including '" +
                                                 std::string(source_name) + "'");
                diagnostics_.note(found->second, "the other declaration is here");
            }
        };
        for (const auto& function : module_.functions) {
            if (!function.weakref_target) {
                add(function.link_symbol, function.location,
                    function.source_name);
            }
        }
        for (const auto& object : module_.objects) {
            if (!object.weakref_target) {
                add(object.link_symbol, object.location, object.source_name);
            }
        }
        for (const auto& label : module_.labels) {
            if (label.is_global) {
                add(label.link_symbol, label.location, label.qualified_name);
            }
        }
    }

    bool resource_failed() const {
        return program_.evaluation_resource_errors != resource_epoch_;
    }

    Program& program_;
    // A fresh builder ignores older independent failures; an affected traversal
    // stops after a new evaluator failure without parsing diagnostic wording.
    const std::uint64_t resource_epoch_{program_.evaluation_resource_errors};
    const CompilerOptions& options_;
    const TargetInfo& target_;
    Diagnostics& diagnostics_;
    Module module_;
    // Spares nested layout the closure its enclosing layout just validated.
    // An extended view shares the proofs of the views before it.
    RecordSourceProofs own_record_source_proofs_;
    RecordSourceProofs* record_source_proofs_;
    // Records below this ID come from the seed of an extended view.
    std::size_t seeded_records_{};
    std::vector<unsigned char> layout_state_;
    bool required_layout_query_{};
    std::unordered_set<NominalTypeKey, NominalTypeKeyHash> alignment_active_;
    const bool microsoft_bit_fields_;
    std::unordered_map<std::string, FunctionId> function_keys_;
    std::unordered_map<std::string, ObjectId> object_keys_;
    std::optional<FreshRanks> fresh_ranks_;
    ConstantContextProofs* constant_context_proofs_{};
};

// The fields every interning helper below compares, so equal types share a
// bucket; names and qualifiers stay in each helper's own test.
std::size_t type_hash(const Type& type) {
    std::size_t hash = static_cast<std::size_t>(type.kind);
    const auto mix = [&](std::size_t value) { hash = hash * 31 + value; };
    if (type.kind == Type::Kind::Builtin) mix(static_cast<std::size_t>(type.builtin));
    mix(type.pointee ? type.pointee->value + 1 : 0);
    mix(type.element ? type.element->value + 1 : 0);
    mix(type.record ? type.record->value + 1 : 0);
    mix(type.lanes);
    if (type.function) {
        mix(type.function->result_type.value);
        for (const auto& parameter : type.function->parameters) mix(parameter.type.value);
    }
    return hash;
}

void index_types(const Module& module) {
    if (module.indexed_types > module.types.size()) {
        module.type_index.clear();
        module.indexed_types = 0;
    }
    for (; module.indexed_types < module.types.size(); ++module.indexed_types)
        module.type_index[type_hash(module.types[module.indexed_types])].push_back(
            static_cast<std::uint32_t>(module.indexed_types));
}

// The lowest ID whose type satisfies `same`, which must imply equal hashes.
template<class Same>
std::optional<TypeId> find_type(const Module& module, const Type& candidate, Same same) {
    index_types(module);
    if (const auto found = module.type_index.find(type_hash(candidate)); found != module.type_index.end())
        for (const auto index : found->second)
            if (same(module.types[index])) return TypeId{index};
    return std::nullopt;
}


bool identical(const Type& type, const Type& candidate) {
    return type.kind == candidate.kind && type.builtin == candidate.builtin &&
        type.pointee == candidate.pointee &&
        type.record == candidate.record &&
        type.function == candidate.function &&
        type.element == candidate.element &&
        type.lanes == candidate.lanes &&
        type.scalable == candidate.scalable &&
        type.nominal_key() == candidate.nominal_key() &&
        type.is_const == candidate.is_const &&
        type.is_volatile == candidate.is_volatile &&
        type.is_restrict == candidate.is_restrict &&
        type.is_atomic == candidate.is_atomic &&
        type.may_alias == candidate.may_alias &&
        type.address_space == candidate.address_space &&
        type.byte_order == candidate.byte_order &&
        type.alignment == candidate.alignment;
}

} // namespace

Module::ExistingTypes::ExistingTypes(Module& module) : module_(module) {
    index_types(module_);
    module_.existing_types_only_ = true;
}

void Module::require_type_insertion() const {
    if (existing_types_only_) throw NewType{};
}

TypeId Module::append_type(Type&& type) {
    require_type_insertion();
    const TypeId id{static_cast<std::uint32_t>(types.size())};
    types.push_back(std::move(type));
    return id;
}

const Function* Module::function(const FunctionDecl& declaration) const {
    const auto found = function_ids.find(&declaration);
    return found == function_ids.end() ? nullptr : &functions[found->second.value];
}

std::optional<TypeId> Module::builtin(BuiltinType kind) const {
    const auto matches = [kind](const Type& candidate) {
        return candidate.kind == Type::Kind::Builtin && candidate.builtin == kind &&
            !candidate.is_const && !candidate.is_volatile &&
            !candidate.is_atomic && !candidate.is_restrict && !candidate.may_alias &&
            !candidate.alignment && !candidate.byte_order;
    };
    // Code generation can read types on several threads. Plain builtins
    // precede source types, so this search also avoids updating the lazy
    // interning index after a serial pass appends new types.
    if (alias_cache_mutex && !existing_types_only_) {
        const auto found = std::ranges::find_if(types, matches);
        if (found != types.end())
            return TypeId{static_cast<std::uint32_t>(found - types.begin())};
        return std::nullopt;
    }
    Type type;
    type.builtin = kind;
    return find_type(*this, type, matches);
}

TypeId Module::intern_type(const TypePtr& source) {
    Type candidate;
    if (source) {
        candidate.kind =
            source->kind == cross::Type::Kind::Pointer    ? Type::Kind::Pointer
            : source->kind == cross::Type::Kind::Vector   ? Type::Kind::Vector
            : source->kind == cross::Type::Kind::Array    ? Type::Kind::Array
            : source->kind == cross::Type::Kind::Record   ? Type::Kind::Record
            : source->kind == cross::Type::Kind::Function ? Type::Kind::Function
                                                          : Type::Kind::Builtin;
        candidate.builtin = source->builtin;
        candidate.nominal_name = source->nominal_name;
        candidate.nominal_identity = source->nominal_identity;
        candidate.nominal_arguments = source->nominal_arguments;
        candidate.is_const = source->is_const;
        candidate.is_volatile = source->is_volatile;
        candidate.is_atomic = source->is_atomic;
        candidate.is_restrict = source->is_restrict;
        candidate.may_alias = source->may_alias;
        candidate.address_space = source->address_space;
        candidate.byte_order = source->byte_order;
        candidate.alignment = source->alignment;
        if (source->kind == cross::Type::Kind::Pointer) {
            candidate.pointee = intern_type(source->pointee);
        } else if (source->kind == cross::Type::Kind::Function &&
                   source->function) {
            FunctionSignature signature;
            signature.result_type = intern_type(callable_result_type(source->function->result));
            signature.variadic = source->function->variadic;
            signature.result_location = source->function->result_location;
            signature.clobbers = source->function->clobbers;
            std::sort(signature.clobbers.begin(), signature.clobbers.end());
            signature.stack_cleanup = source->function->stack_cleanup;
            const auto found = abi_names.find(source->function->abi);
            signature.abi = source->function->abi.empty() ? default_abi
                            : found == abi_names.end()    ? AbiId{}
                                                          : found->second;
            for (const auto& parameter : source->function->parameters) {
                signature.parameters.push_back(
                    {parameter.location, parameter.name,
                     intern_type(callable_parameter_type(parameter.type,
                                                         parameter.mode)), parameter.mode,
                     parameter.location_name, parameter.binding});
            }
            candidate.function = std::move(signature);
        } else if (source->kind == cross::Type::Kind::Vector ||
                   source->kind == cross::Type::Kind::Array) {
            candidate.element = intern_type(source->element);
            candidate.lanes = source->lanes;
            candidate.scalable = source->scalable;
        } else if (source->kind == cross::Type::Kind::Record) {
            auto found = record_ids.find(source->nominal_key());
            if (found == record_ids.end()) {
                require_type_insertion();
                const RecordId id{static_cast<std::uint32_t>(records.size())};
                record_ids.emplace(source->nominal_key(), id);
                Record record;
                record.id = id;
                record.source_key = source->nominal_key();
                record.source_name = source->nominal_name;
                record.is_union = source->is_union;
                records.push_back(std::move(record));
                candidate.record = id;
            } else {
                candidate.record = found->second;
            }
            const auto& nominal = record(*candidate.record);
            if (nominal.byte_order) {
                // An explicit definition overrides inherited order.
                candidate.byte_order.reset();
            } else if (source->byte_order) {
                auto& views = ordered_record_ids[static_cast<unsigned>(*source->byte_order)];
                auto view = views.find(source->nominal_key());
                if (view == views.end()) {
                    require_type_insertion();
                    const RecordId id{static_cast<std::uint32_t>(records.size())};
                    view = views.emplace(source->nominal_key(), id).first;
                    Record ordered;
                    ordered.id = id;
                    ordered.source_key = nominal.source_key;
                    ordered.source_name = nominal.source_name;
                    ordered.is_union = nominal.is_union;
                    ordered.byte_order = source->byte_order;
                    records.push_back(std::move(ordered));
                }
                candidate.record = view->second;
            }
            // A record defined [[may_alias]] qualifies each use like a may_alias typedef.
            if (const auto* definition = record(*candidate.record).definition)
                candidate.may_alias = candidate.may_alias || definition->attribute("may_alias");
        }
    }
    if (const auto found = find_type(*this, candidate,
            [&](const Type& type) { return identical(type, candidate); }))
        return *found;
    return append_type(std::move(candidate));
}

TypeId Module::function_type(FunctionSignature signature) {
    for (auto& parameter : signature.parameters) {
        if (parameter.mode == ParameterMode::In)
            parameter.type = without_top_level_const(parameter.type);
        parameter.type = without_alignment(parameter.type);
    }
    signature.result_type = without_alignment(signature.result_type);
    Type type;
    type.kind = Type::Kind::Function;
    type.function = std::move(signature);
    if (const auto found = find_type(*this, type, [&](const Type& candidate) {
            return candidate.kind == Type::Kind::Function && candidate.function == type.function;
        }))
        return *found;
    return append_type(std::move(type));
}

std::optional<TypeId> Module::common_pointer_type(TypeId left, TypeId right, const AddressSpaceJoin& spaces) {
    struct Traits {
        using Type = TypeId;
        Module& module;
        PointerJoinNode<Type> describe(Type id) const {
            const auto& type = module.type(id);
            PointerJoinNode<Type> node;
            switch (type.kind) {
            case hir::Type::Kind::Pointer: node.kind = PointerJoinKind::Pointer; node.child = type.pointee; break;
            case hir::Type::Kind::Array: node.kind = PointerJoinKind::Array; node.child = type.element; break;
            case hir::Type::Kind::Vector: node.kind = PointerJoinKind::Vector; node.child = type.element; break;
            case hir::Type::Kind::Function: node.kind = PointerJoinKind::Function; break;
            case hir::Type::Kind::Builtin:
                if (type.builtin == BuiltinType::Void) node.kind = PointerJoinKind::Void;
                break;
            default: break;
            }
            node.is_const = type.is_const;
            node.is_volatile = type.is_volatile;
            node.is_atomic = type.is_atomic;
            node.is_restrict = type.is_restrict;
            node.alignment = type.alignment;
            node.address_space = type.address_space;
            node.extent = type.lanes;
            node.scalable = type.scalable;
            return node;
        }
        PointerJoinEquality equal_leaf(Type left, Type right) const {
            auto a = module.type(left), b = module.type(right);
            a.is_const = b.is_const = a.is_volatile = b.is_volatile = false;
            a.is_restrict = b.is_restrict = a.may_alias = b.may_alias = false;
            a.alignment = b.alignment = 0;
            return identical(a, b) ? PointerJoinEquality::Same : PointerJoinEquality::Different;
        }
        Type rebuild(Type base, const PointerJoinNode<Type>& node) {
            auto result = module.type(base);
            result.is_const = node.is_const;
            result.is_volatile = node.is_volatile;
            result.is_atomic = node.is_atomic;
            result.is_restrict = node.is_restrict;
            result.alignment = node.alignment;
            result.address_space = node.address_space;
            if (node.kind == PointerJoinKind::Pointer) result.pointee = node.child;
            else if (node.kind == PointerJoinKind::Array || node.kind == PointerJoinKind::Vector)
                result.element = node.child;
            if (const auto found = find_type(module, result,
                    [&](const hir::Type& existing) { return identical(existing, result); }))
                return *found;
            return module.append_type(std::move(result));
        }
    } traits{*this};
    return join_pointer_types(traits, left, right,
        spaces ? spaces : AddressSpaceJoin{join_model_address_spaces}).type;
}

TypeId Module::pointer_to(TypeId pointee) {
    return pointer_to(pointee, 0);
}

TypeId Module::pointer_to(TypeId pointee, std::uint32_t address_space) {
    Type type;
    type.kind = Type::Kind::Pointer;
    type.pointee = pointee;
    type.address_space = address_space;
    if (const auto found = find_type(*this, type, [&](const Type& candidate) {
            return candidate.kind == Type::Kind::Pointer &&
                candidate.pointee == pointee && !candidate.is_const &&
                !candidate.is_volatile && !candidate.is_atomic &&
                !candidate.is_restrict && !candidate.may_alias &&
                candidate.address_space == address_space &&
                !candidate.alignment && candidate.nominal_key().empty();
        }))
        return *found;
    return append_type(std::move(type));
}

TypeId Module::without_top_level_const(TypeId id) {
    const auto& source = type(id);
    if (!source.is_const) return id;
    Type candidate = source;
    candidate.is_const = false;
    if (const auto found = find_type(*this, candidate,
            [&](const Type& existing) { return identical(existing, candidate); }))
        return *found;
    return append_type(std::move(candidate));
}

TypeId Module::without_alignment(TypeId id) {
    const auto& source = type(id);
    if (!source.alignment) return id;
    Type candidate = source;
    candidate.alignment = 0;
    if (const auto found = find_type(*this, candidate,
            [&](const Type& existing) { return identical(existing, candidate); }))
        return *found;
    return append_type(std::move(candidate));
}

TypeId Module::without_may_alias(TypeId id) {
    Type candidate = type(id);
    if (candidate.pointee) candidate.pointee = without_may_alias(*candidate.pointee);
    if (candidate.element) candidate.element = without_may_alias(*candidate.element);
    if (!candidate.may_alias && candidate.pointee == type(id).pointee &&
        candidate.element == type(id).element) return id;
    candidate.may_alias = false;
    if (const auto found = find_type(*this, candidate,
            [&](const Type& existing) { return identical(existing, candidate); }))
        return *found;
    return append_type(std::move(candidate));
}

TypeId Module::with_byte_order(TypeId id, std::optional<ByteOrder> order) {
    if (type(id).byte_order == order) return id;
    Type candidate = type(id);
    candidate.byte_order = order;
    if (const auto found = find_type(*this, candidate,
            [&](const Type& existing) { return identical(existing, candidate); }))
        return *found;
    return append_type(std::move(candidate));
}

TypeId Module::unqualified(TypeId id) {
    const auto& source = type(id);
    if (!source.is_const && !source.is_volatile && !source.is_atomic &&
        !source.is_restrict && !source.may_alias) {
        return id;
    }
    Type candidate = source;
    candidate.is_const = false;
    candidate.is_volatile = false;
    candidate.is_atomic = false;
    candidate.is_restrict = false;
    candidate.may_alias = false;
    if (const auto found = find_type(*this, candidate,
            [&](const Type& existing) { return identical(existing, candidate); }))
        return *found;
    return append_type(std::move(candidate));
}

TypeId Module::add_qualifiers(TypeId id, bool is_const,
                              bool is_volatile, bool may_alias) {
    const auto& source = type(id);
    if ((!is_const || source.is_const) &&
        (!is_volatile || source.is_volatile) &&
        (!may_alias || source.may_alias)) {
        return id;
    }
    Type candidate = source;
    candidate.is_const = candidate.is_const || is_const;
    candidate.is_volatile = candidate.is_volatile || is_volatile;
    candidate.may_alias = candidate.may_alias || may_alias;
    if (const auto found = find_type(*this, candidate,
            [&](const Type& existing) { return identical(existing, candidate); }))
        return *found;
    return append_type(std::move(candidate));
}

TypeId Module::vector_of(TypeId element, std::uint32_t lanes,
                         bool scalable) {
    Type type;
    type.kind = Type::Kind::Vector;
    type.element = element;
    type.lanes = lanes;
    type.scalable = scalable;
    if (const auto found = find_type(*this, type, [&](const Type& candidate) {
            return candidate.kind == Type::Kind::Vector &&
                candidate.element == element && candidate.lanes == lanes &&
                candidate.scalable == scalable && !candidate.is_const &&
                !candidate.is_volatile && !candidate.is_atomic &&
                !candidate.is_restrict && !candidate.may_alias && !candidate.alignment;
        }))
        return *found;
    return append_type(std::move(type));
}

TypeId Module::array_of(TypeId element, std::uint32_t elements) {
    Type type;
    type.kind = Type::Kind::Array;
    type.element = element;
    type.lanes = elements;
    if (const auto found = find_type(*this, type, [&](const Type& candidate) {
            return candidate.kind == Type::Kind::Array &&
                candidate.element == element && candidate.lanes == elements &&
                !candidate.is_const && !candidate.is_volatile &&
                !candidate.is_atomic && !candidate.is_restrict && !candidate.may_alias &&
                !candidate.alignment;
        }))
        return *found;
    return append_type(std::move(type));
}

const Record* Module::record(const NominalTypeKey& key) const {
    const auto found = record_ids.find(key);
    return found == record_ids.end() ? nullptr
                                    : &records.at(found->second.value);
}

const RecordMember* Module::member(RecordId id,
                                   const MemberName& name) const {
    const auto& source = record(id);
    const auto found = std::find_if(
        source.members.begin(), source.members.end(),
        [&](const RecordMember& candidate) { return candidate.member_name() == name; });
    if (found != source.members.end()) return &*found;
    if (source.flexible && source.flexible->member_name() == name) return &*source.flexible;
    const auto* promoted = promoted_member(id, name);
    return promoted && !promoted->ambiguous ? &promoted->member : nullptr;
}

std::optional<std::uint64_t> embedded_member_offset(const Module& module, RecordId outer, RecordId inner) {
    std::vector<std::pair<RecordId, std::uint64_t>> level{{outer, 0}};
    for (std::size_t depth = 0; !level.empty() && depth < module.records.size(); ++depth) {
        std::vector<std::pair<RecordId, std::uint64_t>> next;
        std::optional<std::uint64_t> found;
        bool ambiguous{};
        for (const auto& [id, base] : level)
            for (const auto& member : module.record(id).members) {
                const auto& type = module.type(member.type);
                if (!member.embedded || type.kind != Type::Kind::Record || !type.record) continue;
                if (*type.record == inner) {
                    ambiguous = ambiguous || found.has_value();
                    found = base + member.offset;
                }
                next.emplace_back(*type.record, base + member.offset);
            }
        if (found) return ambiguous ? std::nullopt : found;
        level = std::move(next);
    }
    return std::nullopt;
}

namespace {

// The record that a member of type `id` holds: its own, or that of its
// elements through arrays.
std::optional<RecordId> held_record(const Module& module, TypeId id) {
    for (;;) {
        const auto& type = module.type(id);
        if (type.kind == Type::Kind::Record) return type.record;
        if (type.kind != Type::Kind::Array || !type.element) return std::nullopt;
        id = *type.element;
    }
}

} // namespace

const RecordSharing& Module::record_sharing(RecordId id, const TargetInfo& target) const {
    std::unique_lock<std::recursive_mutex> lock;
    if (alias_cache_mutex) lock = std::unique_lock(*alias_cache_mutex);
    const auto count = records.size();
    if (holder_count != count || record_sharings.size() != count) {
        for (auto& done : record_sharings) {
            if (done) earlier_sharings.push_back(std::move(done));
        }
        record_sharings.assign(count, nullptr);
        record_holders.assign(count, {});
        for (const auto& holder : records) {
            for (const auto& member : holder.members) {
                const auto held = held_record(*this, member.type);
                if (!held) continue;
                auto& holders = record_holders[held->value];
                if (holders.empty() || holders.back() != holder.id.value) {
                    holders.push_back(holder.id.value);
                }
            }
        }
        holder_count = count;
    }
    auto& result = record_sharings[id.value];
    if (result) return *result;
    std::vector<bool> shared(count);
    // Adds a record and those its objects hold.
    const auto add_held = [&](std::uint32_t from) {
        std::vector<std::uint32_t> pending{from};
        while (!pending.empty()) {
            const auto at = pending.back();
            pending.pop_back();
            if (shared[at]) continue;
            shared[at] = true;
            for (const auto& member : records[at].members) {
                if (const auto held = held_record(*this, member.type)) pending.push_back(held->value);
            }
        }
    };
    add_held(id.value);
    // The records that hold `id` at any depth.
    std::vector<bool> holding(count);
    std::vector<std::uint32_t> holders;
    for (std::vector<std::uint32_t> pending{id.value}; !pending.empty();) {
        const auto at = pending.back();
        pending.pop_back();
        for (const auto holder : record_holders[at]) {
            if (holding[holder]) continue;
            holding[holder] = true;
            holders.push_back(holder);
            pending.push_back(holder);
        }
    }
    for (const auto holder : holders) {
        shared[holder] = true;
        if (!records[holder].is_union) continue;
        // A union's members share storage: what its members other than one
        // through which it holds `id` hold shares storage with `id`.
        const auto& members = records[holder].members;
        std::vector<bool> leads(members.size());
        std::size_t leading = 0;
        for (std::size_t index = 0; index < members.size(); ++index) {
            const auto held = held_record(*this, members[index].type);
            leads[index] = held && (*held == id || holding[held->value]);
            leading += leads[index] ? 1U : 0U;
        }
        for (std::size_t index = 0; index < members.size(); ++index) {
            const auto held = held_record(*this, members[index].type);
            if (held && (!leads[index] || leading > 1)) add_held(held->value);
        }
    }
    auto sharing = std::make_shared<RecordSharing>();
    sharing->record = id;
    for (std::uint32_t at = 0; at < count; ++at) {
        if (shared[at]) sharing->records.push_back(at);
    }
    sharing->placement = &record_placement(id, target);
    std::sort(holders.begin(), holders.end());
    for (const auto holder : holders) {
        if (records[holder].is_union) sharing->unions.push_back(&record_placement(RecordId{holder}, target));
    }
    result = std::move(sharing);
    return *result;
}

namespace {

using WideOffset = __int128_t;

// The runs that a placement keeps of one record, and the pairs of runs that
// a query through one union compares, before they merge or meet anywhere.
constexpr std::size_t maximum_runs = 64;
constexpr std::size_t maximum_run_pairs = 256;

WideOffset last_offset(const OffsetRun& run) {
    return static_cast<WideOffset>(run.start) +
           static_cast<WideOffset>(run.count - 1) * static_cast<WideOffset>(run.stride);
}

// Whether an offset of `run` lies strictly between `low` and `high`.
bool hits(const OffsetRun& run, WideOffset low, WideOffset high) {
    if (run.count == 0) return false;
    const WideOffset first = run.start;
    if (run.count == 1 || run.stride == 0) return low < first && first < high;
    const WideOffset stride = run.stride;
    const WideOffset step = first > low ? 0 : (low - first) / stride + 1;
    return step < static_cast<WideOffset>(run.count) && first + step * stride < high;
}

// The offsets of `run` within each of `count` objects `stride` bytes apart
// from `base`: exact runs, or one that holds them all.
void add_repeated(std::vector<OffsetRun>& runs, const OffsetRun& run, std::int64_t base,
                  std::uint64_t stride, std::uint64_t count) {
    const auto start = base + run.start;
    if (count == 0 || run.count == 0) return;
    if (count == 1) {
        runs.push_back({start, run.stride, run.count});
    } else if (run.count == 1) {
        runs.push_back({start, stride, count});
    } else if (run.stride * run.count == stride) {
        runs.push_back({start, run.stride, run.count * count});
    } else if (count <= run.count && count <= maximum_runs) {
        for (std::uint64_t at = 0; at < count; ++at)
            runs.push_back({start + static_cast<std::int64_t>(at * stride), run.stride, run.count});
    } else if (run.count <= maximum_runs) {
        for (std::uint64_t at = 0; at < run.count; ++at)
            runs.push_back({start + static_cast<std::int64_t>(at * run.stride), stride, count});
    } else {
        const auto step = std::gcd(run.stride, stride);
        const auto span = (run.count - 1) * run.stride + (count - 1) * stride;
        runs.push_back({start, step, span / step + 1});
    }
}

// One run that holds every offset of `runs`.
OffsetRun cover(const std::vector<OffsetRun>& runs) {
    auto low = last_offset(runs.front());
    auto high = low;
    for (const auto& run : runs) {
        low = std::min<WideOffset>(low, run.start);
        high = std::max(high, last_offset(run));
    }
    std::uint64_t step = 0;
    for (const auto& run : runs) {
        step = std::gcd(step, static_cast<std::uint64_t>(run.start - low));
        if (run.count > 1) step = std::gcd(step, run.stride);
    }
    if (step == 0) return {static_cast<std::int64_t>(low), 0, 1};
    return {static_cast<std::int64_t>(low), step,
            static_cast<std::uint64_t>((high - low) / static_cast<WideOffset>(step)) + 1};
}

// Whether some `b - a`, for `a` an offset of `from` and `b` one of `to`,
// lies strictly between `low` and `high`: exact over the offsets of the
// shorter run when it has few, else over a run that holds them all.
bool difference_hits(const OffsetRun& from, const OffsetRun& to, WideOffset low,
                     WideOffset high) {
    if (std::min(from.count, to.count) <= maximum_runs) {
        if (from.count <= to.count) {
            for (std::uint64_t at = 0; at < from.count; ++at) {
                const auto offset = static_cast<WideOffset>(from.start) +
                                    static_cast<WideOffset>(at) * from.stride;
                if (hits(to, low + offset, high + offset)) return true;
            }
        } else {
            for (std::uint64_t at = 0; at < to.count; ++at) {
                const auto offset = static_cast<WideOffset>(to.start) +
                                    static_cast<WideOffset>(at) * to.stride;
                if (hits(from, offset - high, offset - low)) return true;
            }
        }
        return false;
    }
    const auto first = static_cast<WideOffset>(to.start) - last_offset(from);
    const auto step = std::gcd(from.stride, to.stride);
    const auto span = last_offset(to) - from.start - first;
    return hits({static_cast<std::int64_t>(first), step,
                 static_cast<std::uint64_t>(span / static_cast<WideOffset>(step)) + 1},
                low, high);
}

// An array of these may hold objects of any type, as an arena does.
bool any_hits(const std::vector<OffsetRun>& runs, WideOffset low, WideOffset high) {
    return std::any_of(runs.begin(), runs.end(),
                       [&](const OffsetRun& run) { return hits(run, low, high); });
}

} // namespace

const RecordPlacement& Module::record_placement(RecordId id, const TargetInfo& target) const {
    std::unique_lock<std::recursive_mutex> lock;
    if (alias_cache_mutex) lock = std::unique_lock(*alias_cache_mutex);
    if (record_placements.size() < records.size()) record_placements.resize(records.size());
    if (const auto& done = record_placements[id.value]) return *done;
    const auto& record = records[id.value];
    std::map<std::uint32_t, std::vector<OffsetRun>> held;
    held[id.value].push_back({0, 0, 1});
    bool loose = false;
    for (const auto& member : record.members) {
        // Nested arrays hold their innermost elements one after another.
        auto element = member.type;
        std::uint64_t count = 1;
        for (;;) {
            const auto& type = this->type(element);
            loose = loose || type.may_alias;
            if ((type.kind != Type::Kind::Array && type.kind != Type::Kind::Vector) || !type.element) break;
            count *= type.lanes;
            element = *type.element;
        }
        const auto& type = this->type(element);
        if (type.kind != Type::Kind::Record || !type.record) continue;
        const auto& inner = record_placement(*type.record, target);
        loose = loose || inner.loose;
        const auto stride = layout_size(*this, element, target).value_or(inner.size);
        for (const auto& [other, runs] : inner.held) {
            for (const auto& run : runs) {
                add_repeated(held[other], run, static_cast<std::int64_t>(member.offset), stride, count);
            }
        }
    }
    auto placement = std::make_shared<RecordPlacement>();
    placement->record = id;
    placement->size = record.size;
    placement->loose = loose;
    for (auto& [other, runs] : held) {
        // The members of a union often repeat one layout.
        std::sort(runs.begin(), runs.end(), [](const OffsetRun& left, const OffsetRun& right) {
            return left.start != right.start ? left.start < right.start
                 : left.stride != right.stride ? left.stride < right.stride
                 : left.count < right.count;
        });
        runs.erase(std::unique(runs.begin(), runs.end()), runs.end());
        if (runs.size() > maximum_runs) runs.assign(1, cover(runs));
        placement->held.emplace_back(other, std::move(runs));
    }
    record_placements[id.value] = placement;
    return *placement;
}

std::optional<DefinedRecords> Module::defined_records(TypeId id, const TargetInfo& target) const {
    std::unique_lock<std::recursive_mutex> lock;
    if (alias_cache_mutex) lock = std::unique_lock(*alias_cache_mutex);
    if (const auto found = defined_types.find(id.value); found != defined_types.end()) {
        return found->second;
    }
    std::optional<DefinedRecords> result = DefinedRecords{};
    std::uint64_t count = 1;
    for (auto element = id;;) {
        const auto& type = this->type(element);
        if (type.may_alias) {
            result.reset();
        } else if ((type.kind == Type::Kind::Array || type.kind == Type::Kind::Vector) && type.element) {
            count *= type.lanes;
            element = *type.element;
            continue;
        } else if (type.kind == Type::Kind::Record && type.record) {
            const auto& placement = record_placement(*type.record, target);
            if (placement.loose) {
                result.reset();
            } else {
                result = DefinedRecords{&placement, count,
                                        layout_size(*this, element, target).value_or(placement.size)};
            }
        }
        break;
    }
    defined_types.emplace(id.value, result);
    return result;
}

const std::vector<OffsetRun>* RecordPlacement::offsets(RecordId other) const {
    const auto found = std::lower_bound(
        held.begin(), held.end(), other.value,
        [](const auto& entry, std::uint32_t value) { return entry.first < value; });
    return found != held.end() && found->first == other.value ? &found->second : nullptr;
}

bool records_may_meet(const RecordSharing& left, std::uint64_t left_offset, std::uint64_t left_size,
                      const RecordSharing& right, std::uint64_t right_offset,
                      std::uint64_t right_size) {
    if (!left.placement || !right.placement ||
        static_cast<WideOffset>(left_offset) + left_size > left.placement->size ||
        static_cast<WideOffset>(right_offset) + right_size > right.placement->size) {
        return true;
    }
    // With the right object `d` bytes after the left one, the bytes meet
    // for `d` strictly between `low` and `high`.
    const auto low = static_cast<WideOffset>(left_offset) - right_offset - right_size;
    const auto high = static_cast<WideOffset>(left_offset) + left_size - right_offset;
    if (const auto* runs = left.placement->offsets(right.record); runs && any_hits(*runs, low, high))
        return true;
    if (const auto* runs = right.placement->offsets(left.record); runs && any_hits(*runs, -high, -low))
        return true;
    // Within one union, each where that union holds it.
    auto at = right.unions.begin();
    for (const auto* holder : left.unions) {
        while (at != right.unions.end() && (*at)->record.value < holder->record.value) ++at;
        if (at == right.unions.end()) break;
        if (*at != holder) continue;
        const auto* lefts = holder->offsets(left.record);
        const auto* rights = holder->offsets(right.record);
        if (!lefts || !rights) continue;
        if (lefts->size() * rights->size() > maximum_run_pairs) return true;
        for (const auto& from : *lefts) {
            for (const auto& to : *rights) {
                if (difference_hits(from, to, low, high)) return true;
            }
        }
    }
    return false;
}

bool record_meets_defined(const RecordSharing& record, std::optional<std::uint64_t> record_offset,
                          std::uint64_t record_size, const DefinedRecords& defined,
                          std::optional<std::int64_t> offset, std::uint64_t size) {
    const auto* runs = defined.element ? defined.element->offsets(record.record) : nullptr;
    if (!runs || defined.count == 0) return false;
    if (!record_offset || !offset || !record.placement ||
        static_cast<WideOffset>(*record_offset) + record_size > record.placement->size) {
        return true;
    }
    // With the record's object `d` bytes into the defined one, the bytes
    // meet for `d` strictly between `low` and `high`.
    const auto low = static_cast<WideOffset>(*offset) - *record_offset - record_size;
    const auto high = static_cast<WideOffset>(*offset) + size - *record_offset;
    std::vector<OffsetRun> placed;
    for (const auto& run : *runs) add_repeated(placed, run, 0, defined.stride, defined.count);
    return any_hits(placed, low, high);
}

const PromotedMember* Module::promoted_member(RecordId id, const MemberName& name) const {
    const auto& promoted = record(id).promoted;
    const auto found = std::find_if(promoted.begin(), promoted.end(),
        [&](const PromotedMember& candidate) { return candidate.member.member_name() == name; });
    return found == promoted.end() ? nullptr : &*found;
}

void Module::promote_members(RecordId id) {
    // Direct members hide promoted names; each promoted name keeps its
    // shallowest candidate, and a second one at that depth is ambiguous.
    constexpr auto direct = std::numeric_limits<std::size_t>::max();
    std::vector<PromotedMember> promoted;
    std::unordered_map<MemberName, std::size_t, MemberNameHash> names;
    const auto members = records.at(id.value).members;
    for (const auto& member : members) names.emplace(member.member_name(), direct);
    if (const auto& array = records.at(id.value).flexible) names.emplace(array->member_name(), direct);
    const auto add = [&](PromotedMember candidate) {
        const auto [found, inserted] = names.emplace(candidate.member.member_name(), promoted.size());
        if (inserted) {
            promoted.push_back(std::move(candidate));
        } else if (found->second != direct) {
            auto& prior = promoted[found->second];
            if (candidate.path.size() < prior.path.size()) prior = std::move(candidate);
            else if (candidate.path.size() == prior.path.size()) prior.ambiguous = true;
        }
    };
    for (std::uint32_t index = 0; index < members.size(); ++index) {
        const auto& member = members[index];
        const auto embedded = type(member.type);
        if (!member.embedded || embedded.kind != Type::Kind::Record || !embedded.record) continue;
        const auto& inner = record(*embedded.record);
        const auto promote = [&](const RecordMember& found, const std::vector<std::uint32_t>& path,
                                 bool ambiguous) {
            PromotedMember candidate{found, {index}, ambiguous};
            candidate.member.offset = member.offset + found.offset;
            candidate.member.type = add_qualifiers(found.type, embedded.is_const, embedded.is_volatile,
                                                   embedded.may_alias);
            candidate.path.insert(candidate.path.end(), path.begin(), path.end());
            add(std::move(candidate));
        };
        for (std::uint32_t at = 0; at < inner.members.size(); ++at)
            if (!inner.members[at].name.empty()) promote(inner.members[at], {at}, false);
        for (const auto& deeper : inner.promoted) promote(deeper.member, deeper.path, deeper.ambiguous);
    }
    records.at(id.value).promoted = std::move(promoted);
}

namespace {

template<class Entity>
void extend(Module::NameIndex& index, const std::vector<Entity>& entities) {
    if (index.count > entities.size()) index = {};
    for (; index.count < entities.size(); ++index.count)
        index.ids[entities[index.count].source_name].push_back(static_cast<std::uint32_t>(index.count));
}

template<class Entity>
std::span<const std::uint32_t> named(Module::NameIndex& index, const std::vector<Entity>& entities,
                                     std::string_view name) {
    if (index.count != entities.size()) extend(index, entities);
    const auto found = index.ids.find(name);
    return found == index.ids.end() ? std::span<const std::uint32_t>{} : found->second;
}

} // namespace

std::span<const std::uint32_t> Module::functions_named(std::string_view name) const {
    return named(function_names, functions, name);
}

std::span<const std::uint32_t> Module::objects_named(std::string_view name) const {
    return named(object_names, objects, name);
}

void Module::index_names() const {
    extend(function_names, functions);
    extend(object_names, objects);
}

const Object* Module::object(const ObjectDecl& declaration) const {
    const auto found = object_ids.find(&declaration);
    return found == object_ids.end() ? nullptr : &objects[found->second.value];
}

const Label* Module::label(FunctionId function, NameUse name) const {
    if (name.context && name.context->label_address) return label(*name.context->label_address);
    const auto split = name.spelling.rfind("::");
    const auto component = split == std::string_view::npos
        ? name.spelling : name.spelling.substr(split + 2);
    const auto location = name.context && name.context->last_component_location.valid()
        ? name.context->last_component_location : name.location;
    const NameKey key(component, location);
    const auto binding = resolved_label_binding(name);
    const auto binding_matches = [&](const Label& candidate) {
        if (binding.scope && binding.scope != candidate.binding.scope) return false;
        return binding.kind != LabelBinding::Kind::Reference ||
               binding.declaration == candidate.binding.declaration;
    };
    const Label* qualified_fallback = nullptr;
    for (const auto id : functions.at(function.value).labels) {
        const auto& candidate = labels.at(id.value);
        if (candidate.source_name != name.spelling && candidate.qualified_name != name.spelling) continue;
        if (!binding_matches(candidate)) continue;
        if (candidate.is_global || candidate.lookup_key == key) return &candidate;
        // Explicit qualification can name an ordinary label through its
        // visible function, but cannot select an unrelated private expansion.
        if (split != std::string_view::npos && !candidate.lookup_key.context.value &&
            candidate.lookup_key.fresh == key.fresh) qualified_fallback = &candidate;
    }
    if (qualified_fallback) return qualified_fallback;
    for (const auto& candidate : labels) {
        if (candidate.owner == function && candidate.is_global && binding_matches(candidate) &&
            (candidate.source_name == name.spelling ||
             candidate.qualified_name == name.spelling)) {
            return &candidate;
        }
    }
    return nullptr;
}

const Label* Module::label(FunctionId function, const Statement& definition) const {
    for (const auto id : functions.at(function.value).labels)
        if (labels.at(id.value).definition == &definition) return &labels.at(id.value);
    return nullptr;
}

const Label* Module::label(const LabelAddressConstant& address) const {
    if (!address.owner) return nullptr;
    const auto* owner = function(*address.owner);
    if (!owner) return nullptr;
    if (address.definition) return label(owner->id, *address.definition);
    const auto* selected = global_label(address.global_name);
    return selected && selected->owner == owner->id ? selected : nullptr;
}

const Label* Module::global_label(std::string_view qualified_name) const {
    for (const auto& candidate : labels) {
        if (candidate.is_global &&
            candidate.qualified_name == qualified_name) {
            return &candidate;
        }
    }
    return nullptr;
}

std::string label_stem(const Function& function) {
    return std::to_string(function.unit_index) + '_' + std::to_string(function.unit_ordinal);
}

std::string local_label_symbol(const Module& module, const Label& label, std::string_view prefix) {
    const auto& owner = module.function(label.owner);
    const auto ordinal = std::find(owner.labels.begin(), owner.labels.end(), label.id) -
                         owner.labels.begin();
    return std::string(prefix) + "cross.label." + label_stem(owner) + '.' + std::to_string(ordinal);
}

bool emitted_before(const Module& module, FunctionId left, FunctionId right) {
    const auto place = [&](FunctionId id) {
        return std::pair(module.function(id).clone_of.value_or(id).value, id.value);
    };
    return place(left) < place(right);
}

Module build(Program& program, const CompilerOptions& options,
             const TargetInfo& target, Diagnostics& diagnostics) {
    return build_async(program, options, target, diagnostics).run();
}

ContinuationTask<Module> build_async(Program& program, const CompilerOptions& options,
             const TargetInfo& target, Diagnostics& diagnostics) {
    Builder builder(program, options, target, diagnostics);
    co_return co_await builder.run_async();
}

Module build_constant_context(Program& program, const CompilerOptions& options,
                              const TargetInfo& target, Diagnostics& diagnostics) {
    return build_constant_context_async(program, options, target, diagnostics).run();
}

ContinuationTask<Module> build_constant_context_async(Program& program, const CompilerOptions& options,
                              const TargetInfo& target, Diagnostics& diagnostics,
                              ConstantContextProofs* proofs) {
    Builder builder(program, options, target, diagnostics);
    co_return co_await builder.constant_context_async(proofs);
}

Module build_record_layout_context(Program& program, const CompilerOptions& options,
                                   const TargetInfo& target, Diagnostics& diagnostics) {
    return build_record_layout_context_async(program, options, target, diagnostics).run();
}

ContinuationTask<Module> build_record_layout_context_async(Program& program, const CompilerOptions& options,
                                   const TargetInfo& target, Diagnostics& diagnostics) {
    Builder builder(program, options, target, diagnostics);
    co_return co_await builder.record_layout_context_async();
}

bool layout_view_covers(const Module& module, const Program& program, const TypePtr& type) {
    return layout_view_matches_records(module, program, type, LayoutViewCoverage::Complete);
}

bool extended_layout_view_covers(const Module& module, const Program& program, const TypePtr& type) {
    return layout_view_matches_records(module, program, type, LayoutViewCoverage::Closed);
}

Module build_required_layout_context(Program& program, const CompilerOptions& options,
                                     const TargetInfo& target, Diagnostics& diagnostics,
                                     const TypePtr& type, EvaluationLayoutKind kind) {
    return build_required_layout_context_async(program, options, target, diagnostics, type, kind).run();
}

ContinuationTask<Module> build_required_layout_context_async(Program& program, const CompilerOptions& options,
                                     const TargetInfo& target, Diagnostics& diagnostics,
                                     TypePtr type, EvaluationLayoutKind kind) {
    Builder builder(program, options, target, diagnostics);
    co_return co_await builder.required_layout_context_async(std::move(type), kind);
}

ContinuationTask<Module> build_required_layout_context_async(Program& program, const CompilerOptions& options,
                                     const TargetInfo& target, Diagnostics& diagnostics,
                                     TypePtr type, EvaluationLayoutKind kind,
                                     Module seed, RecordSourceProofs& proofs) {
    Builder builder(program, options, target, diagnostics, std::move(seed), &proofs);
    co_return co_await builder.required_layout_context_async(std::move(type), kind);
}

bool validate_source_target_types(Program& program,
                                    const CompilerOptions& options,
                                    const TargetInfo& target,
                                    Diagnostics& diagnostics) {
    Builder(program, options, target, diagnostics).validate_target_types();
    return diagnostics.errors() == 0;
}

void stabilize_function_address(Module& module, FunctionId id) {
    auto& function = module.function(id);
    function.address_taken = true;
    function.abi_contract = AbiContract::Registered;
}

void check_naked_declarations(const Module& module, const Subtarget& subtarget,
                              const AbiEndpoints& endpoints, Diagnostics& diagnostics) {
    const auto& target = subtarget.target();
    if (!target.places_naked_endpoints || !endpoints) return;
    const auto automatic = [](const std::optional<std::string>& location) {
        return !location || *location == "auto";
    };
    const auto same = [&](std::string_view left, std::string_view right) {
        const auto* entry = find_register(target, left);
        return entry ? entry == find_register(target, right) : left == right;
    };
    const auto where = [](const std::optional<std::string>& location) {
        return location ? "'" + *location + "'" : std::string("no single register");
    };
    // A register that holds a type only in a wider mode, or a record, carries
    // it as its ABI places it when automatic, and its raw bits when named.
    const auto widened = [&](TypeId id, std::string_view location) {
        const auto& type = module.type(id);
        const auto* view = find_register(target, location);
        if (type.kind != Type::Kind::Builtin || !view) return type.kind == Type::Kind::Record;
        const bool sized = type.builtin == BuiltinType::Iptr || type.builtin == BuiltinType::Uptr ||
                           type.builtin == BuiltinType::Fptr || type.builtin == BuiltinType::Label;
        const auto bits = sized ? module.address_bits : type_bits(builtin_type(type.builtin));
        return std::ranges::none_of(view->instruction_scalar_modes,
                                    [&](const auto& mode) { return mode.bits == bits; });
    };
    const auto form = [&](const std::optional<std::string>& location) {
        return automatic(location) ? "as its ABI places it" : "as raw bits";
    };
    for (const auto& function : module.functions) {
        if (!function.naked) {
            // A plain definition keeps its ABI's whole contract.
            for (const auto* declaration : function.declarations)
                if (declaration->attribute("naked"))
                    diagnostics.error(declaration->location, "incompatible redeclaration of function '" +
                                                                 declaration->name + "'");
            continue;
        }
        const auto count = function.parameters.size();
        const auto placed = endpoints(function);
        const auto resolve = [&](const std::optional<std::string>& location, std::size_t index) {
            return automatic(location) ? placed[index] : location;
        };
        std::vector<std::optional<std::string>> actual(count + 1);
        for (std::size_t index = 0; index < count; ++index)
            actual[index] = resolve(function.parameters[index].physical_location, index);
        const auto& result = module.type(function.result_type);
        const bool has_result = result.kind != Type::Kind::Builtin || result.builtin != BuiltinType::Void;
        if (has_result) actual[count] = resolve(function.result_location, count);
        std::vector<std::string_view> registers;
        for (const auto& location : actual)
            if (location) registers.push_back(*location);
        auto own_clobbers = function.clobbers;
        std::ranges::sort(own_clobbers);
        const auto* abi = find_abi(target, function.abi);
        for (const auto* declaration : function.declarations) {
            const auto fail = [&](const std::string& reason) {
                diagnostics.error(declaration->location, "incompatible redeclaration of function '" +
                                                             declaration->name + "': " + reason);
            };
            // How the declaration and the definition hold an endpoint, when
            // they differ in its register, or when the receiving side assumes
            // the extension of its ABI and the sending side gives raw bits.
            const auto differs = [&](const std::optional<std::string>& declared, const std::optional<std::string>& own,
                                     TypeId type, std::size_t index) -> std::string {
                const auto location = resolve(declared, index);
                if (location.has_value() != actual[index].has_value() || (location && !same(*location, *actual[index])))
                    return where(location) + ", the naked interface in " + where(actual[index]);
                const bool returned = index == count;
                if (location && automatic(returned ? declared : own) && !automatic(returned ? own : declared) &&
                    widened(type, *location))
                    return where(location) + " " + form(declared) + ", the naked interface " + form(own);
                return {};
            };
            std::string mismatch;
            for (std::size_t index = 0; index < count && mismatch.empty(); ++index) {
                const auto& declared = declaration->parameters[index];
                const auto& own = function.parameters[index];
                if (auto how = differs(declared.location_name, own.physical_location, own.type, index); !how.empty())
                    mismatch = "it passes '" + declared.name + "' in " + how;
            }
            if (mismatch.empty() && has_result)
                if (auto how = differs(declaration->result_location, function.result_location, function.result_type, count);
                    !how.empty())
                    mismatch = "it returns the result in " + how;
            if (!mismatch.empty()) {
                fail(mismatch);
                continue;
            }
            if (function.noreturn()) continue;
            std::vector<std::string> declared_clobbers;
            for (const auto& attribute : declaration->attributes)
                if (attribute.name == "clobber")
                    for (const auto& argument : attribute.arguments)
                        if (auto name = decode_string_literal(argument)) declared_clobbers.push_back(std::move(*name));
            std::ranges::sort(declared_clobbers);
            if (declaration->attribute("naked")) {
                if (declared_clobbers != own_clobbers) fail("the naked clobber lists differ");
                continue;
            }
            // A call through a plain declaration may change its endpoints, its
            // clobbers, and unless its locations replace an ABI, the ABI's
            // call-clobbered registers.
            const auto manual = [&](const std::optional<std::string>& location) { return !automatic(location); };
            const bool custom = !declaration->attribute("abi") && !function.variadic &&
                (!has_result || manual(declaration->result_location)) &&
                std::ranges::all_of(declaration->parameters, [&](const auto& p) { return manual(p.location_name); }) &&
                (manual(declaration->result_location) ||
                 std::ranges::any_of(declaration->parameters, [&](const auto& p) { return manual(p.location_name); }));
            const auto listed = [&](std::string_view name, const auto& names) {
                return std::ranges::any_of(names, [&](std::string_view other) { return same(name, other); });
            };
            for (const auto& name : function.clobbers) {
                if (name == "memory" || listed(name, declared_clobbers) || listed(name, registers) ||
                    (!custom && abi && listed(name, abi->call_clobbers) && !listed(name, abi->call_preserved_views)))
                    continue;
                fail("the naked definition may change '" + name + "', which the declaration keeps");
                break;
            }
        }
    }
}

bool stabilize_label_address(Module& module, LabelId id,
                             SourceLocation location, Diagnostics& diagnostics) {
    auto& label = module.labels.at(id.value);
    label.address_taken = true;
    auto& function = module.function(label.owner);
    if (function.definition && function.definition->attribute("always_inline")) {
        diagnostics.error(location,
            "taking a label address conflicts with always_inline on its owner");
        return false;
    }
    // Freezing private transport does not erase explicit endpoints or clobbers.
    // Unlike a callable function pointer, no registered-interface adapter is
    // needed to represent an interior code address.
    stabilize_function_address(module, label.owner);
    return true;
}

namespace {

bool manual_endpoints(const std::optional<std::string>& result_location,
                      const std::vector<Parameter>& parameters) {
    const auto manual = [](const std::optional<std::string>& location) {
        return location && *location != "auto";
    };
    return manual(result_location) ||
           std::any_of(parameters.begin(), parameters.end(),
                       [&](const Parameter& parameter) {
                           return manual(parameter.physical_location);
                       });
}

} // namespace

bool manual_interface(const Function& function) {
    return manual_endpoints(function.result_location, function.parameters);
}

bool manual_interface(const FunctionSignature& signature) {
    return manual_endpoints(signature.result_location, signature.parameters);
}

bool fully_custom(const Module& module, const Function& function) {
    const auto& result = module.type(function.result_type);
    const bool is_void = result.kind == Type::Kind::Builtin &&
                         result.builtin == BuiltinType::Void;
    const auto manual = [](const std::optional<std::string>& location) {
        return location && *location != "auto";
    };
    return !function.abi_explicit && !function.variadic && manual_interface(function) &&
           (is_void || manual(function.result_location)) &&
           std::all_of(function.parameters.begin(), function.parameters.end(),
                       [&](const Parameter& parameter) {
                           return manual(parameter.physical_location);
                       });
}

std::optional<FunctionSignature>
call_signature(const Module& module, std::optional<FunctionId> direct,
               std::optional<TypeId> indirect) {
    if (direct.has_value() == indirect.has_value()) return std::nullopt;
    if (direct) {
        if (direct->value >= module.functions.size()) return std::nullopt;
        const auto& function = module.function(*direct);
        FunctionSignature signature;
        signature.result_type = function.result_type;
        signature.parameters = function.parameters;
        signature.abi = function.abi;
        signature.variadic = function.variadic;
        signature.result_location = function.result_location;
        signature.clobbers = function.clobbers;
        std::sort(signature.clobbers.begin(), signature.clobbers.end());
        if (!function.declarations.empty()) {
            const auto* declaration = function.definition
                                          ? function.definition
                                          : function.declarations.back();
            const auto cleanup = decode_attribute_string(
                declaration->attribute("stack_cleanup"));
            if (!cleanup.empty()) signature.stack_cleanup = cleanup;
        }
        return signature;
    }
    if (indirect->value >= module.types.size()) return std::nullopt;
    const auto& type = module.type(*indirect);
    if (type.kind != Type::Kind::Function || !type.function) return std::nullopt;
    return *type.function;
}

static bool same_callable_type(const Module& module, TypeId left, TypeId right,
                               bool top, bool ignore_const) {
    if (left == right) return true;
    auto a = module.type(left), b = module.type(right);
    if (a.kind != b.kind) return false;
    a.may_alias = b.may_alias = false;
    if (top) a.alignment = b.alignment = 0;
    if (ignore_const) a.is_const = b.is_const = false;
    if (a.kind == Type::Kind::Function) {
        if (!a.function || !b.function ||
            !same_interface(module, *a.function, *b.function))
            return false;
        a.function.reset();
        b.function.reset();
    }
    if (a.pointee.has_value() != b.pointee.has_value()) return false;
    if (a.pointee) {
        if (!same_callable_type(module, *a.pointee, *b.pointee, false, false))
            return false;
        a.pointee = b.pointee;
    }
    if (a.element.has_value() != b.element.has_value()) return false;
    if (a.element) {
        if (!same_callable_type(module, *a.element, *b.element, false, false))
            return false;
        a.element = b.element;
    }
    return identical(a, b);
}

bool same_callable_type(const Module& module, TypeId left, TypeId right) {
    return same_callable_type(module, left, right, true, false);
}

bool same_interface(const Module& module, const FunctionSignature& left,
                    const FunctionSignature& right) {
    if (left.parameters.size() != right.parameters.size()) return false;
    auto normalized = right;
    if (same_callable_type(module, left.result_type, right.result_type, true, false))
        normalized.result_type = left.result_type;
    for (std::size_t index = 0; index < left.parameters.size(); ++index) {
        const auto& parameter = left.parameters[index];
        auto& other = normalized.parameters[index];
        if (parameter.mode != other.mode) continue;
        if (same_callable_type(module, parameter.type, other.type, true,
                               parameter.mode == ParameterMode::In))
            other.type = parameter.type;
    }
    return left == normalized;
}

bool callable_as(const Module& module, FunctionId function, TypeId type) {
    const auto actual = call_signature(module, function, {});
    const auto& called = module.type(type).function;
    return actual && called && same_interface(module, *called, *actual);
}

bool compatible_label_transfer(const Module& module, FunctionId source, const Label& target,
                               std::string* reason) {
    if (reason) *reason = "cross-function goto requires a global label in a naked function with a compatible interface";
    if (!target.is_global || !module.function(source).naked || !module.function(target.owner).naked)
        return false;
    auto caller = *call_signature(module, source, {});
    const auto callee = *call_signature(module, target.owner, {});
    const bool permitted = std::ranges::includes(caller.clobbers, callee.clobbers);
    if (!permitted && reason) {
        for (const auto& name : callee.clobbers)
            if (std::ranges::find(caller.clobbers, name) == caller.clobbers.end())
                *reason += ", target clobber '" + name + "' is outside the source contract";
    }
    caller.clobbers = callee.clobbers;
    const bool matches = same_interface(module, caller, callee);
    if (!matches && reason) {
        if (caller.parameters.size() != callee.parameters.size())
            *reason += ", parameter count differs (" + std::to_string(caller.parameters.size()) +
                       " versus " + std::to_string(callee.parameters.size()) + ")";
        else if (caller.abi != callee.abi) *reason += ", ABIs differ";
        else if (caller.stack_cleanup != callee.stack_cleanup) *reason += ", stack cleanup differs";
        else if (caller.variadic != callee.variadic) *reason += ", variadic contracts differ";
        else *reason += ", parameter or result types or locations differ";
    }
    return permitted && matches;
}

std::string type_name(const Module& module, TypeId id) {
    const auto& type = module.type(id);
    std::string prefix;
    if (type.is_const) prefix += "const ";
    if (type.is_volatile) prefix += "volatile ";
    if (type.is_restrict) prefix += "restrict ";
    if (type.is_atomic) prefix += "[[atomic]] ";
    if (type.may_alias) prefix += "[[may_alias]] ";
    if (type.alignment) prefix += "[[aligned(" + std::to_string(type.alignment) + ")]] ";
    if (type.kind == Type::Kind::Pointer) {
        return prefix + type_name(module, *type.pointee) +
               (type.address_space == 0
                    ? " *"
                    : " [[address_space(" +
                          std::to_string(type.address_space) + ")]] *");
    }
    if (type.kind == Type::Kind::Function && type.function) {
        std::string result =
            type_name(module, type.function->result_type) + " (";
        for (std::size_t index = 0; index < type.function->parameters.size();
             ++index) {
            if (index) result += ", ";
            const auto& parameter = type.function->parameters[index];
            result += std::string(parameter_mode_name(parameter.mode)) + " " +
                      type_name(module, parameter.type);
        }
        if (type.function->variadic)
            result += type.function->parameters.empty() ? "..." : ", ...";
        return prefix + result + ")";
    }
    if (type.kind == Type::Kind::Vector) {
        return prefix + (type.scalable ? "scalable_vector<" : "vector<") +
               type_name(module, *type.element) + "," +
               std::to_string(type.lanes) + ">";
    }
    if (type.kind == Type::Kind::Array) {
        return prefix + type_name(module, *type.element) + "[" +
               (type.lanes == 0 ? std::string("*")
                                : std::to_string(type.lanes)) +
               "]";
    }
    if (type.kind == Type::Kind::Record && type.record) {
        const auto& record = module.record(*type.record);
        auto source = cross::record_type(record.source_name, record.is_union);
        source->nominal_arguments = record.source_key.arguments;
        return prefix + cross::type_name(source);
    }
    if (!type.nominal_key().empty()) {
        return prefix + "enum " + type.nominal_name;
    }
    static constexpr std::string_view names[] = {
        "void", "bool", "i8", "u8", "i16", "u16", "i32", "u32",
        "i64", "u64", "i128", "u128", "iptr", "uptr", "f32",
        "f64", "f80", "f128", "fptr", "label",
    };
    return prefix + std::string(names[static_cast<unsigned>(type.builtin)]);
}

namespace {

// The largest natural alignment of a scalar or a vector: the compilation
// ABI's, else the target's.
unsigned alignment_limit(const Module& module, const TargetInfo& target, bool vector) {
    const auto& layout = target.data_layout;
    if (!vector) return module.natural_alignment_limit ? module.natural_alignment_limit : layout.natural_alignment_limit;
    const auto limit = module.vector_alignment_limit ? module.vector_alignment_limit : layout.vector_alignment_limit;
    return limit ? limit : std::numeric_limits<unsigned>::max();
}

std::optional<std::uint64_t> source_alignment(const Module& module, const TypePtr& type,
                                              const TargetInfo& target);

// Natural size of a prepared AST type; elements keep their requests.
std::optional<std::uint64_t> source_natural_size(const Module& module, const TypePtr& type,
                                                 const TargetInfo& target) {
    switch (type->kind) {
    case cross::Type::Kind::Builtin:
        return builtin_storage_size(type->builtin, module.address_bits,
                                    target.data_layout.f80_storage_bytes);
    case cross::Type::Kind::Pointer: return (pointer_bits(module, type->address_space) + 7U) / 8U;
    case cross::Type::Kind::Record: {
        const auto* record = module.record(type->nominal_key());
        return record && record->complete && record->size ? std::optional{record->size} : std::nullopt;
    }
    case cross::Type::Kind::Array:
    case cross::Type::Kind::Vector: {
        if (!type->lanes || type->scalable) return {};
        const auto element = layout_size(module, type->element, target);
        if (!element || !*element || type->lanes > UINT64_MAX / *element) return {};
        return *element * type->lanes;
    }
    default: return {};
    }
}

std::optional<std::uint64_t> source_alignment(const Module& module, const TypePtr& type,
                                              const TargetInfo& target) {
    if (!type) return {};
    std::optional<std::uint64_t> natural;
    if (type->kind == cross::Type::Kind::Record) {
        const auto* record = module.record(type->nominal_key());
        if (record && (record->complete || record->alignment_complete)) natural = record->alignment;
    } else if (type->kind == cross::Type::Kind::Array) {
        natural = source_alignment(module, type->element, target);
    } else if (const auto size = source_natural_size(module, type, target)) {
        natural = natural_storage_alignment(*size,
            type->kind == cross::Type::Kind::Builtin && type->builtin == BuiltinType::F80,
            alignment_limit(module, target, type->kind == cross::Type::Kind::Vector), target.data_layout.f80_alignment);
    }
    if (!natural) return {};
    // A typedef request is the type's alignment, even below the natural one.
    return type->alignment ? type->alignment : *natural;
}

} // namespace

std::optional<std::uint64_t> layout_size(const Module& module, const TypePtr& type,
                                      const TargetInfo& target) {
    if (!type) return {};
    const auto size = source_natural_size(module, type, target);
    if (!size || !type->alignment) return size;
    const auto alignment = source_alignment(module, type, target);
    if (!alignment) return {};
    const auto storage = requested_storage({*size, *alignment}, type->alignment);
    return storage ? std::optional{storage->size} : std::nullopt;
}

void number_repeated_local_names(std::span<Module* const> modules, const CompilerOptions& options) {
    const auto* mangling = model_registry().find_mangling(options.mangling);
    if (!mangling || !mangling->local) return;
    std::unordered_set<std::string> names;
    for (const auto* module : modules) {
        for (const auto& function : module->functions)
            if (!has_repeatable_name(function)) names.insert(function.link_symbol);
        for (const auto& object : module->objects)
            if (!has_repeatable_name(object)) names.insert(object.link_symbol);
        for (const auto& label : module->labels)
            if (label.is_global) names.insert(label.link_symbol);
    }
    for (auto* module : modules) {
        std::unordered_map<std::string, std::string> renamed;
        const auto number = [&](auto& entity) {
            if (!has_repeatable_name(entity)) return;
            auto name = entity.link_symbol;
            // Numbering the module alone may have added a suffix.
            if (entity.link_ordinal) name.resize(name.rfind('.'));
            entity.link_ordinal = first_free_name(names, name);
            if (entity.link_ordinal) name += '.' + std::to_string(entity.link_ordinal);
            if (name == entity.link_symbol) return;
            renamed.emplace(entity.link_symbol, name);
            entity.link_symbol = std::move(name);
        };
        for (auto& function : module->functions) number(function);
        for (auto& object : module->objects) number(object);
        // Within one module an alias names the definition that keeps the name.
        if (modules.size() == 1) continue;
        const auto follow = [&](auto& entity) {
            if (!entity.alias_target) return;
            if (const auto found = renamed.find(*entity.alias_target); found != renamed.end())
                entity.alias_target = found->second;
        };
        for (auto& function : module->functions) follow(function);
        for (auto& object : module->objects) follow(object);
    }
}

unsigned pointer_bits(const Module& module, std::uint32_t address_space) {
    if (const auto* space = model_address_space(address_space)) return space->pointer_bits;
    return module.address_bits;
}

unsigned type_bits(const Module& module, TypeId id) {
    const auto& type = module.type(id);
    if (type.kind == Type::Kind::Pointer) return pointer_bits(module, type.address_space);
    if (type.kind == Type::Kind::Record && type.record) {
        const auto bytes = module.record(*type.record).size;
        return bytes <= std::numeric_limits<unsigned>::max() / 8U
                   ? static_cast<unsigned>(bytes * 8U)
                   : 0U;
    }
    if (type.kind == Type::Kind::Array || type.kind == Type::Kind::Vector) {
        if (!type.element || type.lanes == 0 || type.scalable) return 0;
        const auto element = type_bits(module, *type.element);
        return element != 0 && type.lanes <= std::numeric_limits<unsigned>::max() / element
                   ? element * type.lanes
                   : 0U;
    }
    switch (type.builtin) {
    case BuiltinType::Bool:
    case BuiltinType::I8:
    case BuiltinType::U8: return 8;
    case BuiltinType::I16:
    case BuiltinType::U16: return 16;
    case BuiltinType::I32:
    case BuiltinType::U32:
    case BuiltinType::F32: return 32;
    case BuiltinType::I64:
    case BuiltinType::U64:
    case BuiltinType::F64: return 64;
    case BuiltinType::Iptr:
    case BuiltinType::Uptr:
    case BuiltinType::Fptr:
    case BuiltinType::Label: return module.address_bits;
    case BuiltinType::F80: return 80;
    case BuiltinType::I128:
    case BuiltinType::U128:
    case BuiltinType::F128: return 128;
    case BuiltinType::Void: return 0;
    }
    return 0;
}

bool is_void(const Module& module, TypeId id) {
    const auto& type = module.type(id);
    return type.kind == Type::Kind::Builtin && type.builtin == BuiltinType::Void;
}

bool is_floating(const Module& module, TypeId id) {
    const auto& type = module.type(id);
    return type.kind == Type::Kind::Builtin &&
           (type.builtin == BuiltinType::F32 || type.builtin == BuiltinType::F64 ||
            type.builtin == BuiltinType::F80 || type.builtin == BuiltinType::F128 ||
            type.builtin == BuiltinType::Fptr);
}

bool is_const_storage(const Module& module, TypeId id) {
    const auto& type = module.type(id);
    return type.is_const || (type.kind == Type::Kind::Array && type.element && is_const_storage(module, *type.element));
}

bool is_signed_integer(const Module& module, TypeId id) {
    const auto& type = module.type(id);
    if (type.kind != Type::Kind::Builtin) return false;
    switch (type.builtin) {
    case BuiltinType::I8:
    case BuiltinType::I16:
    case BuiltinType::I32:
    case BuiltinType::I64:
    case BuiltinType::I128:
    case BuiltinType::Iptr: return true;
    default: return false;
    }
}

std::optional<std::uint64_t> natural_size(const Module& module, TypeId id,
                                          const TargetInfo& target) {
    const auto& type = module.type(id);
    if (type.kind == Type::Kind::Pointer) {
        return (pointer_bits(module, type.address_space) + 7U) / 8U;
    }
    if (type.kind == Type::Kind::Record) {
        if (!type.record || !module.record(*type.record).complete ||
            module.record(*type.record).size == 0) {
            return std::nullopt;
        }
        return module.record(*type.record).size;
    }
    if (type.kind == Type::Kind::Array) {
        if (!type.element || type.lanes == 0) return std::nullopt;
        const auto element = layout_size(module, *type.element, target);
        if (!element || *element == 0 ||
            type.lanes > std::numeric_limits<std::uint64_t>::max() /
                             *element) {
            return std::nullopt;
        }
        return *element * type.lanes;
    }
    if (type.kind == Type::Kind::Vector) {
        if (type.scalable || !type.element || type.lanes == 0) {
            return std::nullopt;
        }
        const auto element = layout_size(module, *type.element, target);
        if (!element ||
            type.lanes > std::numeric_limits<std::uint64_t>::max() /
                             *element) {
            return std::nullopt;
        }
        return *element * type.lanes;
    }
    if (type.kind != Type::Kind::Builtin) return std::nullopt;
    return builtin_storage_size(type.builtin, module.address_bits,
                                target.data_layout.f80_storage_bytes);
}

std::optional<std::uint64_t> natural_alignment(
    const Module& module, TypeId id, const TargetInfo& target) {
    const auto& type = module.type(id);
    if (type.kind == Type::Kind::Record) {
        if (!type.record || (!module.record(*type.record).complete &&
                             !module.record(*type.record).alignment_complete)) {
            return std::nullopt;
        }
        return module.record(*type.record).alignment;
    }
    if (type.kind == Type::Kind::Array && type.element) {
        return layout_alignment(module, *type.element, target);
    }
    const auto size = natural_size(module, id, target);
    if (!size) return std::nullopt;
    return natural_storage_alignment(*size,
        type.kind == Type::Kind::Builtin && type.builtin == BuiltinType::F80,
        alignment_limit(module, target, type.kind == Type::Kind::Vector), target.data_layout.f80_alignment);
}

std::optional<std::uint64_t> layout_size(const Module& module, TypeId id,
                                         const TargetInfo& target) {
    const auto size = natural_size(module, id, target);
    const auto requested = module.type(id).alignment;
    if (!size || !requested) return size;
    const auto alignment = natural_alignment(module, id, target);
    if (!alignment) return std::nullopt;
    const auto storage = requested_storage({*size, *alignment}, requested);
    return storage ? std::optional{storage->size} : std::nullopt;
}

std::vector<RecordPart> record_parts(const Module& module, const Record& record, const TargetInfo& target) {
    std::vector<RecordPart> result;
    result.reserve(record.members.size());
    std::optional<std::pair<std::uint64_t, unsigned>> unit;
    std::uint64_t bytes_end = 0;
    for (const auto& member : record.members) {
        if (member.bit_width == 0U) continue;
        if (!member.bit_width) {
            unit.reset();
        } else if (member.unit_bytes != layout_size(module, member.type, target) ||
                   member.offset % member.unit_bytes != 0) {
            for (auto at = std::max(member.offset, bytes_end); at < member.offset + member.unit_bytes; ++at)
                result.push_back({*module.builtin(BuiltinType::U8), at, 1, true});
            bytes_end = std::max(bytes_end, member.offset + member.unit_bytes);
            continue;
        } else if (!record.is_union) {
            const auto shared = std::pair{member.offset, member.unit_bytes};
            if (unit == shared) continue;
            unit = shared;
        }
        result.push_back({member.type, member.offset, member.alignment, member.bit_width.has_value()});
    }
    return result;
}

std::optional<std::uint64_t> layout_alignment(
    const Module& module, TypeId id, const TargetInfo& target) {
    const auto alignment = natural_alignment(module, id, target);
    if (!alignment) return std::nullopt;
    // A typedef request is the type's alignment, even below the natural one.
    return module.type(id).alignment ? module.type(id).alignment : *alignment;
}

unsigned requested_alignment(const Module& module, TypeId id) {
    unsigned result = 0;
    for (;;) {
        const auto& type = module.type(id);
        result = std::max(result, type.alignment);
        if (type.kind != Type::Kind::Array || !type.element) return result;
        id = *type.element;
    }
}

const AtomicWidthEntry* lock_free_atomic_width(const Module& module, TypeId id,
                                              const TargetInfo& target, const Subtarget& subtarget) {
    const auto& type = module.type(id);
    if (type.kind != Type::Kind::Builtin && type.kind != Type::Kind::Pointer) return nullptr;
    if (type.kind == Type::Kind::Builtin &&
        (type.builtin == BuiltinType::Void || type.builtin == BuiltinType::Label)) return nullptr;
    const auto size = natural_size(module, id, target);
    if (!size) return nullptr;
    // Extended floating storage may include target padding; capability entries
    // describe the scalar representation width, as they do in MIR selection.
    const auto bits = type.kind == Type::Kind::Builtin && type.builtin == BuiltinType::F80
        ? 80U : *size * 8U;
    const auto found = std::ranges::find_if(target.lock_free_atomic_widths,
        [&](const AtomicWidthEntry& entry) {
            if (entry.bits != bits) return false;
            if (entry.integer_only &&
                (type.kind != Type::Kind::Builtin ||
                 type.builtin < BuiltinType::Bool || type.builtin > BuiltinType::Uptr)) return false;
            if (entry.required_alignment &&
                layout_alignment(module, id, target).value_or(0) < entry.required_alignment) return false;
            return std::ranges::all_of(entry.features, [&](std::string_view feature) {
                return subtarget.supports_registry_feature(feature);
            });
        });
    return found == target.lock_free_atomic_widths.end() ? nullptr : &*found;
}

bool lock_free_atomic_type(const Module& module, TypeId id,
                           const TargetInfo& target, const Subtarget& subtarget) {
    return lock_free_atomic_width(module, id, target, subtarget) != nullptr;
}

} // namespace cross::hir
