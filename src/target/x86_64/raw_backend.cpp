// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/x86_64/raw_backend.hpp"

#include "backend/native/debug_info.hpp"
#include "backend/native/function_code.hpp"
#include "common/floating_semantics.hpp"
#include "middle/data_ir.hpp"
#include "middle/patch_sink.hpp"
#include "target/assembly_format.hpp"
#include "target/tail_transport.hpp"
#include "target/instruction_constraints.hpp"
#include "frontend/semantic.hpp"
#include "frontend/intrinsic_constraints.hpp"

#include "target/x86_64/features.hpp"
#include "target/x86_64/manual_endpoint.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace cross::x86_64 {
namespace {

AssemblySymbolVisibility assembly_visibility(
    hir::SymbolVisibility visibility) {
    switch (visibility) {
    case hir::SymbolVisibility::Default:
        return AssemblySymbolVisibility::Default;
    case hir::SymbolVisibility::Hidden:
        return AssemblySymbolVisibility::Hidden;
    case hir::SymbolVisibility::Protected:
        return AssemblySymbolVisibility::Protected;
    case hir::SymbolVisibility::Internal:
        return AssemblySymbolVisibility::Internal;
    }
    return AssemblySymbolVisibility::Default;
}

std::optional<std::uint64_t> integer_literal(const Expr& expression) {
    if (expression.kind == Expr::Kind::Parenthesized && expression.left) {
        return integer_literal(*expression.left);
    }
    if (expression.kind == Expr::Kind::Unary && expression.left &&
        (expression.text == "+" || expression.text == "-")) {
        const auto value = integer_literal(*expression.left);
        if (!value) return std::nullopt;
        return expression.text == "-" ? std::uint64_t{0} - *value : *value;
    }
    if (expression.kind != Expr::Kind::Integer) return std::nullopt;
    auto text = expression.text;
    static constexpr std::string_view suffixes[]{
        "iptr", "uptr", "i64", "u64", "i32", "u32", "i16", "u16", "i8", "u8",
    };
    for (const auto suffix : suffixes) {
        if (text.size() > suffix.size() && text.ends_with(suffix)) {
            text.resize(text.size() - suffix.size());
            break;
        }
    }
    text.erase(std::remove(text.begin(), text.end(), '_'), text.end());
    unsigned base = 10;
    std::string_view digits(text);
    if (digits.starts_with("0x") || digits.starts_with("0X")) {
        base = 16;
        digits.remove_prefix(2);
    } else if (digits.starts_with("0b") || digits.starts_with("0B")) {
        base = 2;
        digits.remove_prefix(2);
    } else if (digits.size() > 1 && digits.front() == '0') {
        base = 8;
        digits.remove_prefix(1);
    }
    std::uint64_t value{};
    const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), value,
                                        static_cast<int>(base));
    if (parsed.ec != std::errc{} || parsed.ptr != digits.data() + digits.size()) {
        return std::nullopt;
    }
    return value;
}

bool fits_instruction_immediate(
    std::uint64_t value, const InstructionOperandEntry& specification) {
    return instruction_immediate_fits(value, specification);
}

bool signed_integer_type(const hir::Type& type) {
    if (type.kind != hir::Type::Kind::Builtin) return false;
    return type.builtin == BuiltinType::I8 ||
           type.builtin == BuiltinType::I16 ||
           type.builtin == BuiltinType::I32 ||
           type.builtin == BuiltinType::I64 ||
           type.builtin == BuiltinType::I128 ||
           type.builtin == BuiltinType::Iptr;
}

bool signed_integer_type(const TypePtr& type) {
    if (!type || type->kind != Type::Kind::Builtin) return false;
    return type->builtin == BuiltinType::I8 ||
           type->builtin == BuiltinType::I16 ||
           type->builtin == BuiltinType::I32 ||
           type->builtin == BuiltinType::I64 ||
           type->builtin == BuiltinType::I128 ||
           type->builtin == BuiltinType::Iptr;
}

std::optional<unsigned> x87_position(std::string_view storage) {
    if (storage.size() != 3 || !storage.starts_with("st") ||
        storage[2] < '0' || storage[2] > '7') {
        return std::nullopt;
    }
    return static_cast<unsigned>(storage[2] - '0');
}

class RawLowerer {
public:
    RawLowerer(const hir::Module& hir_module, const Subtarget& subtarget,
               Diagnostics& diagnostics, const RawPlacement& place)
        : hir_(hir_module), subtarget_(subtarget), target_(subtarget.target()),
          diagnostics_(diagnostics), place_(place), next_patch_id_(hir_module.first_patch_identity) {}

    mir::RawModule run() {
        for (const auto& function : hir_.functions) {
            if (function.ownership == hir::BodyOwnership::RawMir && function.definition) {
                lower_function(function);
            }
        }
        return std::move(module_);
    }

private:
    const Subtarget& processor() const {
        return current_function_ ? current_function_->processor(subtarget_) : subtarget_;
    }

    bool feature_enabled(std::string_view feature) const {
        return processor().supports_registry_feature(feature);
    }

    std::optional<InstructionFeatureConflict> missing_feature(
        const InstructionEntry& instruction) const {
        if (!feature_enabled(instruction.feature)) {
            return InstructionFeatureConflict{instruction.feature};
        }
        const auto missing = std::find_if(
            instruction.required_features.begin(),
            instruction.required_features.end(),
            [&](std::string_view feature) {
                return !feature_enabled(feature);
            });
        if (missing != instruction.required_features.end()) {
            return InstructionFeatureConflict{*missing};
        }
        const auto conflict = processor().form_conflict(instruction);
        return conflict && conflict->unavailable ? conflict : std::nullopt;
    }

    struct RawMemoryAddress {
        const RegisterEntry* base{};
        const RegisterEntry* index{};
        unsigned scale{1};
        TypePtr pointee;
        std::int64_t displacement{};
        // A static-duration object in place of the base register.
        std::optional<hir::ObjectId> object;
    };

    std::optional<RawMemoryAddress> memory_address(
        const Expr& expression, bool diagnose) const {
        const auto fail = [&](SourceLocation location,
                              std::string message)
            -> std::optional<RawMemoryAddress> {
            if (diagnose) diagnostics_.error(location, std::move(message));
            return std::nullopt;
        };
        const auto& source = unparenthesized(expression);
        const Expr* pointer = nullptr;
        EvaluationInstructionOperand::Memory memory;
        using Shape = EvaluationInstructionOperand::Memory::Shape;
        const RegisterEntry* index_register = nullptr;
        const auto register_fact = [&](const Expr& operand) {
            EvaluationInstructionOperand::Memory::Register result;
            if (operand.kind != Expr::Kind::Name) return result;
            const auto binding = bindings_.find(name_key(operand));
            const auto type = binding_types_.find(name_key(operand));
            if (binding == bindings_.end() || type == binding_types_.end()) return result;
            result.object = true;
            result.type = type->second;
            result.fixed = binding->second->name;
            result.integer = is_integer(result.type);
            result.bits = result.type->kind == Type::Kind::Pointer ? hir_.address_bits
                : result.type->kind == Type::Kind::Builtin &&
                  (result.type->builtin == BuiltinType::Iptr || result.type->builtin == BuiltinType::Uptr)
                    ? hir_.address_bits : type_bits(result.type);
            return result;
        };
        if (source.kind == Expr::Kind::Unary && source.text == "*" &&
            source.left) {
            memory.shape = Shape::Dereference;
            pointer = &unparenthesized(*source.left);
        } else if (source.kind == Expr::Kind::Binary &&
                   source.text == "index" && source.left && source.right) {
            memory.shape = Shape::Index;
            pointer = &unparenthesized(*source.left);
            const auto& index = unparenthesized(*source.right);
            memory.index = register_fact(index);
            if (memory.index.object) index_register = find_register(target_, memory.index.fixed);
            else {
                memory.constant_index = source.right->evaluated_integer;
                if (!memory.constant_index) {
                    // Raw-compatible inlining can construct an operand after
                    // source checking. Reuse required integer semantics, with
                    // no runtime cells or foreign source declarations.
                    Program constants;
                    constants.address_bits = hir_.address_bits;
                    std::ostringstream output;
                    Diagnostics quiet(output);
                    const LayoutQuery size_of = [&](const TypePtr& type) { return hir::layout_size(hir_, type, target_); };
                    memory.constant_index = evaluate_target_integer_constant(constants, *source.right, quiet, size_of, {});
                }
                if (memory.constant_index) {
                    const auto builtin = memory.constant_index->type;
                    memory.constant_bits = builtin == BuiltinType::Iptr || builtin == BuiltinType::Uptr
                        ? hir_.address_bits : type_bits(builtin_type(builtin));
                    memory.constant_signed = signed_integer_type(builtin_type(builtin));
                }
            }
        } else {
            return fail(source.location,
                        "instruction memory operand requires '*pointer' or 'pointer[index]'");
        }
        if (!pointer || pointer->kind != Expr::Kind::Name) {
            return fail(pointer ? pointer->location : source.location,
                        "raw memory base must be one hard-bound pointer register");
        }
        const auto binding = bindings_.find(name_key(*pointer));
        const auto type = binding_types_.find(name_key(*pointer));
        if (binding == bindings_.end() || type == binding_types_.end() ||
            !type->second || type->second->kind != Type::Kind::Pointer ||
            !type->second->pointee) {
            return fail(pointer->location,
                        "raw memory base is not a typed hard-bound pointer");
        }
        memory.base = register_fact(*pointer);
        memory.element_bytes = hir::layout_size(hir_, type->second->pointee, target_);
        const auto selected = select_instruction_address(target_, processor(), memory);
        if (!selected.error.empty()) return fail(source.location, selected.error);
        const auto displacement = relocation_addend_i64(selected.displacement);
        if (selected.deferred || !displacement)
            return fail(source.location, "raw memory address has no concrete representable displacement");
        return RawMemoryAddress{binding->second, index_register,
                                selected.scale, type->second->pointee,
                                *displacement, std::nullopt};
    }

    bool operand_matches(const Expr& original_expression,
                         const InstructionOperandEntry& specification) const {
        const auto& expression = unparenthesized(original_expression);
        const Expr* source = &expression;
        if (expression.kind == Expr::Kind::Call && expression.left &&
            expression.left->kind == Expr::Kind::Name &&
            expression.left->text == "$::patch") {
            if (!specification.patchable || expression.arguments.empty() ||
                expression.arguments.size() > 2) return false;
            if (expression.arguments.size() == 2 &&
                specification.patch_address == PatchAddressRepresentation::Unavailable) return false;
            const auto& initial = unparenthesized(*expression.arguments.front());
            const auto type = initial.evaluated_integer ? builtin_type(initial.evaluated_integer->type) :
                expression_type(initial);
            return type && patch_operand_accepts_type(specification, type_name(type), type_bits(type));
        }
        if (specification.allow_memory) {
            const auto address = memory_address(*source, false);
            if (address) {
                const auto bits = type_bits(address->pointee);
                return (specification.memory_bits == 0 ||
                        bits == specification.memory_bits) &&
                       (!address->pointee->is_atomic ||
                        specification.allow_atomic_memory) &&
                       !((specification.role == InstructionOperandRole::Output ||
                          specification.role == InstructionOperandRole::InOut) &&
                         address->pointee->is_const);
            }
        }
        if (specification.allow_label) {
            return current_function_ && source->kind == Expr::Kind::Name &&
                   find_same_function_label(*source);
        }
        if (source->kind == Expr::Kind::Name && specification.allow_register) {
            const auto found = bindings_.find(name_key(*source));
            if (found != bindings_.end()) {
                const auto* entry = found->second;
                return entry->bits == specification.register_bits &&
                       (specification.register_class.empty() ||
                        entry->register_class == specification.register_class) &&
                       (specification.register_storage.empty() ||
                        entry->storage == specification.register_storage) &&
                       !((specification.role == InstructionOperandRole::Output ||
                          specification.role == InstructionOperandRole::InOut) &&
                         entry->storage == "rsp");
            }
        }
        if (!specification.allow_immediate) return false;
        const auto value = integer_literal(*source);
        return value && fits_instruction_immediate(*value, specification);
    }

    bool unbound_parameter(const Expr& source) {
        if (source.kind != Expr::Kind::Name || bindings_.contains(name_key(source))) return false;
        for (std::size_t i = 0; i < current_function_->parameters.size(); ++i) {
            const auto& parameter = current_function_->parameters[i];
            if (name_key(parameter) != name_key(source)) continue;
            const auto& args = incoming_.stack.arguments;
            const bool stack = i < args.size() && std::ranges::any_of(args[i].pieces, [](const auto& piece) {
                return piece.location.kind == LocationKind::Stack;
            });
            diagnostics_.error(source.location, "naked parameter '" + parameter.name +
                (stack ? "' is passed on the stack and has no register binding"
                       : "' is in no register of its type"));
            return true;
        }
        return false;
    }

    const InstructionEntry* select_instruction(
        std::string_view name,
        std::span<const std::unique_ptr<Expr>> arguments,
        SourceLocation location) {
        const auto forms = find_instruction_forms(target_, name);
        if (forms.empty()) return nullptr;
        for (const auto& argument : arguments)
            if (unbound_parameter(unparenthesized(*argument))) return nullptr;

        std::vector<const InstructionEntry*> arity_matches;
        std::vector<const InstructionEntry*> available_matches;
        std::optional<InstructionFeatureConflict> first_missing_feature;
        for (const auto* form : forms) {
            if (form->operands.size() != arguments.size()) continue;
            arity_matches.push_back(form);
            bool matches = true;
            for (std::size_t index = 0; index < arguments.size(); ++index) {
                if (!operand_matches(*arguments[index], form->operands[index])) {
                    matches = false;
                    break;
                }
            }
            if (!matches) continue;
            if (const auto missing = missing_feature(*form)) {
                if (!first_missing_feature) first_missing_feature = missing;
            } else {
                available_matches.push_back(form);
            }
        }
        if (available_matches.size() == 1) return available_matches.front();
        if (available_matches.size() > 1) {
            diagnostics_.error(location,
                               "target instruction '" + std::string(name) +
                                   "' has ambiguous typed forms for these operands");
            return nullptr;
        }
        if (first_missing_feature) {
            diagnostics_.error(location,
                               "target instruction '" + std::string(name) +
                                   "' " +
                                   instruction_conflict_reason(
                                       *first_missing_feature,
                                       processor().cpu()));
            return nullptr;
        }
        if (arity_matches.empty()) {
            const auto required = forms.front()->operands.size();
            const bool uniform = std::all_of(
                forms.begin(), forms.end(), [&](const auto* form) {
                    return form->operands.size() == required;
                });
            if (uniform) {
                diagnostics_.error(location,
                                   "target instruction '" + std::string(name) +
                                       "' requires " + std::to_string(required) +
                                       " operands");
            } else {
                diagnostics_.error(location,
                                   "no arity of target instruction '" +
                                       std::string(name) + "' accepts " +
                                       std::to_string(arguments.size()) + " operands");
            }
            return nullptr;
        }
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            const auto address = memory_address(*arguments[index], false);
            if (!address) continue;
            bool has_memory_form = false;
            bool has_atomic_form = false;
            bool has_read_form = false;
            for (const auto* form : arity_matches) {
                const auto& operand = form->operands[index];
                if (!operand.allow_memory ||
                    (operand.memory_bits != 0 &&
                     operand.memory_bits != type_bits(address->pointee))) continue;
                has_memory_form = true;
                has_atomic_form = has_atomic_form || operand.allow_atomic_memory;
                has_read_form = has_read_form ||
                                operand.role == InstructionOperandRole::Input;
            }
            if (has_memory_form && address->pointee->is_atomic &&
                !has_atomic_form) {
                diagnostics_.error(
                    arguments[index]->location,
                    "ordinary instruction form cannot access an atomic-qualified lvalue");
                return nullptr;
            }
            if (has_memory_form && address->pointee->is_const &&
                !has_read_form) {
                diagnostics_.error(arguments[index]->location,
                                   "instruction cannot write a const-qualified lvalue");
                return nullptr;
            }
        }
        if (arity_matches.size() == 1) {
            // Preserve the focused operand diagnostic used before typed
            // overloads were introduced (wrong register class, bad label,
            // immediate range, and so on).
            const auto* form = arity_matches.front();
            for (std::size_t index = 0; index < arguments.size(); ++index) {
                if (!operand_matches(*arguments[index], form->operands[index])) {
                    (void)lower_operand(*arguments[index], form->operands[index]);
                    return nullptr;
                }
            }
        }
        diagnostics_.error(location,
                           "no typed form of target instruction '" +
                               std::string(name) + "' matches these operands");
        return nullptr;
    }

    mir::BlockId new_block(SourceLocation location, std::string source_label = {},
                          std::optional<hir::LabelId> source_label_id = {}) {
        const mir::BlockId id{static_cast<std::uint32_t>(current_.blocks.size())};
        mir::RawBlock candidate;
        candidate.id = id;
        candidate.location = location;
        candidate.source_label = std::move(source_label);
        candidate.source_label_id = source_label_id;
        current_.blocks.push_back(std::move(candidate));
        return id;
    }

    mir::RawBlock& block(mir::BlockId id) { return current_.blocks.at(id.value); }
    const mir::RawBlock& block(mir::BlockId id) const { return current_.blocks.at(id.value); }

    void append_layout(mir::BlockId id) {
        if (laid_out_.insert(id.value).second) current_.layout.push_back(id);
    }

    const RegisterEntry* direct_register(std::string_view location,
                                         SourceLocation source_location,
                                         std::string_view entity_name) {
        const auto parsed = parse_manual_endpoint(location);
        if (!parsed || parsed.endpoint.kind != ManualEndpointKind::direct_register ||
            !parsed.endpoint.register_view) {
            diagnostics_.error(source_location,
                               "naked entity '" + std::string(entity_name) +
                                   "' requires one direct physical register endpoint");
            return nullptr;
        }
        const auto* entry = find_register(target_, parsed.endpoint.register_view->name);
        if (!entry || (entry->register_class != "integer" &&
                       entry->register_class != "simd" &&
                       entry->register_class != "mask" &&
                       entry->register_class != "x87")) {
            diagnostics_.error(source_location,
                               "raw x86-64 MIR requires a direct GPR, SIMD, opmask, or x87 register for '" +
                                   std::string(entity_name) + "'");
            return nullptr;
        }
        return entry;
    }

    bool raw_binding_type(const RegisterEntry& entry,
                          const TypePtr& type) const {
        if (!type || type->is_atomic || type->is_const ||
            type->is_volatile) {
            return false;
        }
        if (type->kind == Type::Kind::Vector) {
            return entry.register_class == "simd" && !type->scalable &&
                   type_bits(type) == entry.bits;
        }
        if (type->kind == Type::Kind::Builtin && is_floating(type)) {
            return (entry.register_class == "simd" &&
                    (type->builtin == BuiltinType::F32 ||
                     type->builtin == BuiltinType::F64)) ||
                   (entry.register_class == "x87" &&
                    type->builtin == BuiltinType::F80);
        }
        if (entry.register_class == "mask") {
            return type->kind == Type::Kind::Builtin &&
                   is_integer(type) && type_bits(type) == entry.bits;
        }
        return (type->kind == Type::Kind::Builtin ||
                type->kind == Type::Kind::Pointer) &&
               entry.register_class == "integer" &&
               type_bits(type) == entry.bits;
    }

    const hir::Function* raw_inline_function(std::string_view name) const {
        const hir::Function* result = nullptr;
        for (const auto& candidate : hir_.functions) {
            if (candidate.source_name != name || !candidate.definition ||
                !candidate.definition->attribute("raw_inline")) {
                continue;
            }
            if (result && result->definition != candidate.definition) {
                return nullptr;
            }
            result = &candidate;
        }
        return result;
    }

    const RegisterEntry* storage_view(std::string_view storage,
                                      const TypePtr& type) const {
        const auto found = std::find_if(
            target_.registers.begin(), target_.registers.end(),
            [&](const RegisterEntry& candidate) {
                return candidate.storage == storage &&
                       feature_enabled(candidate.feature) &&
                       raw_binding_type(candidate, type);
            });
        return found == target_.registers.end() ? nullptr : &*found;
    }

    const RegisterEntry* integer_storage_view(std::string_view storage,
                                              unsigned bits) const {
        const auto found = std::find_if(
            target_.registers.begin(), target_.registers.end(),
            [&](const RegisterEntry& candidate) {
                return candidate.storage == storage &&
                       candidate.register_class == "integer" &&
                       candidate.bits == bits &&
                       feature_enabled(candidate.feature);
            });
        return found == target_.registers.end() ? nullptr : &*found;
    }

    void initialize_raw_inline_resources(const hir::Function& function) {
        raw_inline_scratch_.clear();
        scratch_in_use_.clear();
        protected_storages_.clear();
        for (const auto& [name, binding] : bindings_) {
            (void)name;
            protected_storages_.insert(std::string(binding->storage));
        }
        if (incoming_.registers.back()) {
            const auto endpoint = parse_manual_endpoint(*incoming_.registers.back());
            if (endpoint && endpoint.endpoint.register_view) {
                protected_storages_.insert(
                    std::string(endpoint.endpoint.register_view->storage_name));
            }
        }
        for (const auto& clobber : function.clobbers) {
            const auto* entry = find_register(target_, clobber);
            if (!entry || entry->compiler_owned) continue;
            const auto storage = std::string(entry->storage);
            if (std::find(raw_inline_scratch_.begin(), raw_inline_scratch_.end(),
                          storage) == raw_inline_scratch_.end()) {
                raw_inline_scratch_.push_back(storage);
            }
        }
    }

    const RegisterEntry* acquire_scratch(const TypePtr& type,
                                         SourceLocation location,
                                         std::string_view purpose) {
        if (!type || !is_scalar(type) || type->is_atomic || type->is_volatile ||
            type->is_const) {
            diagnostics_.error(
                location,
                "raw-compatible " + std::string(purpose) +
                    " requires an unqualified scalar value");
            return nullptr;
        }
        for (const auto& storage : raw_inline_scratch_) {
            if (scratch_in_use_.contains(storage) ||
                protected_storages_.contains(storage)) {
                continue;
            }
            if (const auto* view = storage_view(storage, type)) {
                scratch_in_use_.insert(storage);
                return view;
            }
        }
        diagnostics_.error(
            location,
            "raw-compatible " + std::string(purpose) + " of type '" +
                type_name(type) +
                "' requires another matching register in the naked caller's "
                "clobber contract");
        return nullptr;
    }

    void release_scratch(const RegisterEntry* entry) {
        if (entry) scratch_in_use_.erase(std::string(entry->storage));
    }

    void bind_parameters(const hir::Function& function) {
        for (std::size_t i = 0; i < function.parameters.size(); ++i) {
            const auto& parameter = function.parameters[i];
            const auto& location = incoming_.registers[i];
            if (!location) continue;
            if (const auto* entry = direct_register(*location, parameter.location, parameter.name)) {
                if (hir_.type(parameter.type).kind == hir::Type::Kind::Record) continue;
                if (const auto position = x87_position(entry->storage)) {
                    if (parameter.mode != ParameterMode::Out) {
                        entry_ordered_depth_ =
                            std::max(entry_ordered_depth_, *position + 1);
                    }
                    if (parameter.mode != ParameterMode::In) {
                        return_ordered_depth_ =
                            std::max(return_ordered_depth_, *position + 1);
                    }
                }
                bindings_[name_key(parameter)] = entry;
                if (function.definition) {
                    const auto declaration = std::find_if(
                        function.definition->parameters.begin(),
                        function.definition->parameters.end(),
                        [&](const auto& candidate) {
                            return name_key(candidate) == name_key(parameter);
                        });
                    if (declaration != function.definition->parameters.end()) {
                        binding_types_[name_key(parameter)] = declaration->type;
                    }
                }
                const auto& type = hir_.type(parameter.type);
                binding_signed_[name_key(parameter)] = signed_integer_type(type);
                if (type.kind == hir::Type::Kind::Builtin &&
                    type.builtin == BuiltinType::Label) {
                    label_bindings_.insert(name_key(parameter));
                }
            }
        }
    }

    void lower_function(const hir::Function& function) {
        current_function_ = &function;
        current_patch_origins_.clear();
        bindings_.clear();
        binding_types_.clear();
        binding_signed_.clear();
        label_bindings_.clear();
        inline_frames_.clear();
        inline_call_stack_.clear();
        label_blocks_.clear();
        laid_out_.clear();
        loops_.clear();
        break_targets_.clear();
        entry_ordered_depth_ = 0;
        return_ordered_depth_ = 0;
        current_ = {};
        current_.source = function.id;
        current_.location = function.location;
        current_.symbol = function.link_symbol;
        current_.linkage = function.linkage;
        current_.section = function.section;
        current_.minimum_alignment = function.minimum_alignment;
        current_.entry = new_block(function.location, "entry");
        current_block_ = current_.entry;
        append_layout(current_.entry);
        for (const auto label_id : function.labels) {
            const auto& label = hir_.labels.at(label_id.value);
            label_blocks_.emplace(label_id.value,
                                  new_block(label.location, label.source_name, label.id));
        }
        incoming_ = place_(function);
        incoming_.registers = mir::naked_endpoints(function, std::move(incoming_.registers));
        bind_parameters(function);
        initialize_raw_inline_resources(function);
        if (incoming_.registers.back()) {
            const auto endpoint = parse_manual_endpoint(*incoming_.registers.back());
            if (endpoint && endpoint.endpoint.register_view) {
                if (const auto position =
                        x87_position(endpoint.endpoint.register_view->storage_name)) {
                    return_ordered_depth_ =
                        std::max(return_ordered_depth_, *position + 1);
                }
            }
        }
        if (function.definition && function.definition->body) {
            lower_statement(*function.definition->body);
        }
        verify_cfg(function);
        module_.definitions.insert(function.id.value);
        module_.functions.push_back(std::move(current_));
        raw_inline_scratch_.clear();
        scratch_in_use_.clear();
        protected_storages_.clear();
        current_function_ = nullptr;
    }

    const hir::Label* find_label(const Expr& expression) const {
        if (!current_function_ || expression.kind != Expr::Kind::Name) return nullptr;
        if (expression.text.find("::") == std::string::npos)
            return hir_.label(current_function_->id, expression);
        const auto address = data::relocatable_address(hir_,
            {current_function_->source_name, current_function_->source_unit},
            expression, processor(), false);
        if (!address || address->kind != data::AddressKind::Label || !address->label)
            return nullptr;
        return &hir_.labels.at(address->label->value);
    }

    const hir::Label* find_same_function_label(const Expr& expression) const {
        const auto* label = find_label(expression);
        if (!label) return nullptr;
        return label->owner == current_function_->id ? label : nullptr;
    }

    const hir::Label* resolve_label(const Expr& expression) {
        if (!current_function_) return nullptr;
        if (expression.kind == Expr::Kind::Parenthesized) {
            diagnostics_.error(expression.location,
                               "raw label instruction requires a literal "
                               "same-function label; use goto with a hard-bound "
                               "label value or $::_jmp_indirect for a register "
                               "target");
            return nullptr;
        }
        if (expression.kind != Expr::Kind::Name) {
            diagnostics_.error(expression.location,
                               "raw branch target must be a same-function label address");
            return nullptr;
        }
        if (const auto* label = find_same_function_label(expression)) return label;
        diagnostics_.error(expression.location,
                           "unknown same-function raw label '" + expression.text + "'");
        return nullptr;
    }

    mir::Operand label_operand(const hir::Label& label, SourceLocation location) {
        mir::Operand operand;
        operand.kind = mir::Operand::Kind::Label;
        operand.location = location;
        if (label.owner == current_function_->id)
            operand.label.target = label_blocks_.at(label.id.value);
        else
            operand.label.external = label.id;
        return operand;
    }

    static mir::Operand block_operand(mir::BlockId target,
                                      SourceLocation location) {
        mir::Operand operand;
        operand.kind = mir::Operand::Kind::Label;
        operand.location = location;
        operand.label = {target, {}};
        return operand;
    }

    void add_successor(mir::BlockId from, mir::BlockId to) {
        auto& successors = block(from).successors;
        if (std::find(successors.begin(), successors.end(), to) == successors.end()) {
            successors.push_back(to);
        }
    }

    void append_instruction(mir::Instruction instruction) {
        if (!current_block_) return;
        auto id = *current_block_;
        auto& current = block(id);
        current.instructions.push_back(std::move(instruction));
        const auto* form = current.instructions.back().form;
        switch (form->control) {
        case InstructionControlEffect::None:
            return;
        case InstructionControlEffect::RawReturn:
            current.exit = mir::BlockExitKind::Instruction;
            current_block_.reset();
            return;
        case InstructionControlEffect::Trap:
            current.exit = mir::BlockExitKind::Instruction;
            current_block_.reset();
            return;
        case InstructionControlEffect::UnconditionalBranch: {
            current.exit = mir::BlockExitKind::Instruction;
            const auto& target =
                current.instructions.back().operands.front();
            if (target.kind == mir::Operand::Kind::Label) {
                if (!target.label.external && !target.label.function) add_successor(id, target.label.target);
            } else {
                for (const auto& [label, destination] : label_blocks_) {
                    (void)label;
                    add_successor(id, destination);
                }
            }
            current_block_.reset();
            return;
        }
        case InstructionControlEffect::ConditionalBranch: {
            current.exit = mir::BlockExitKind::Instruction;
            const auto& target = current.instructions.back().operands.front().label;
            add_successor(id, target.target);
            const auto fallthrough = new_block(current.instructions.back().location);
            add_successor(id, fallthrough);
            append_layout(fallthrough);
            current_block_ = fallthrough;
            return;
        }
        }
    }

    void enter_block(mir::BlockId id) {
        append_layout(id);
        current_block_ = id;
    }

    bool terminate_jump(mir::BlockId target, SourceLocation location) {
        if (!current_block_) return false;
        const auto* form = find_instruction(target_, "$::_jmp");
        if (!form) {
            diagnostics_.error(location,
                               "selected target has no raw unconditional branch form");
            return false;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(block_operand(target, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool terminate_condition(std::string_view instruction_name,
                             mir::BlockId true_target,
                             mir::BlockId false_target,
                             SourceLocation location) {
        if (!current_block_) return false;
        if (true_target == false_target) {
            return terminate_jump(true_target, location);
        }
        const auto* form = find_instruction(target_, instruction_name);
        if (!form ||
            form->control != InstructionControlEffect::ConditionalBranch) {
            diagnostics_.error(location,
                               "selected target has no raw condition branch form '" +
                                   std::string(instruction_name) + "'");
            return false;
        }
        const auto id = *current_block_;
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(block_operand(true_target, location));
        auto& current = block(id);
        current.instructions.push_back(std::move(instruction));
        current.exit = mir::BlockExitKind::Instruction;
        add_successor(id, true_target);
        add_successor(id, false_target);
        current_block_.reset();
        return true;
    }

    void activate_label(const Statement& statement) {
        if (!current_function_) return;
        const auto* label = hir_.label(current_function_->id, statement);
        if (!label) return;
        const auto target = label_blocks_.at(label->id.value);
        if (current_block_) {
            auto& current = block(*current_block_);
            if (current.exit == mir::BlockExitKind::None) {
                current.exit = mir::BlockExitKind::Fallthrough;
                add_successor(*current_block_, target);
            }
        }
        append_layout(target);
        current_block_ = target;
    }

    void lower_statement(const Statement& statement) {
        if (!current_block_ && statement.kind != Statement::Kind::Compound &&
            statement.kind != Statement::Kind::Label) {
            if (!mir::contains_entry_label(statement)) return;
            current_block_ = new_block(statement.location);
            append_layout(*current_block_);
        }
        if (statement.kind == Statement::Kind::Label) {
            if (!inline_frames_.empty()) {
                diagnostics_.error(statement.location,
                                   "labels are not raw-compatible managed control flow");
            } else {
                activate_label(statement);
                if (statement.first) lower_statement(*statement.first);
            }
            return;
        }
        switch (statement.kind) {
        case Statement::Kind::DeclarationList:
            for (const auto& child : statement.statements) lower_statement(*child);
            return;
        case Statement::Kind::Compound:
            if (inline_frames_.empty()) {
                for (const auto& child : statement.statements) {
                    lower_statement(*child);
                }
                return;
            }
            {
                auto saved_bindings = bindings_;
                auto saved_types = binding_types_;
                auto saved_signed = binding_signed_;
                auto saved_labels = label_bindings_;
                auto saved_readonly = inline_frames_.back().readonly_names;
                const auto owned_size = inline_frames_.back().owned.size();
                for (const auto& child : statement.statements) {
                    if (!current_block_) break;
                    lower_statement(*child);
                }
                while (inline_frames_.back().owned.size() > owned_size) {
                    release_scratch(inline_frames_.back().owned.back());
                    inline_frames_.back().owned.pop_back();
                }
                bindings_ = std::move(saved_bindings);
                binding_types_ = std::move(saved_types);
                binding_signed_ = std::move(saved_signed);
                label_bindings_ = std::move(saved_labels);
                inline_frames_.back().readonly_names =
                    std::move(saved_readonly);
            }
            return;
        case Statement::Kind::Declaration:
            lower_declaration(*statement.declaration);
            return;
        case Statement::Kind::Expression:
            if (statement.expression) {
                lower_expression_statement(*statement.expression);
            }
            return;
        case Statement::Kind::Goto:
            if (!inline_frames_.empty()) {
                diagnostics_.error(statement.location,
                                   "goto is not raw-compatible managed control flow");
            } else {
                lower_goto(statement);
            }
            return;
        case Statement::Kind::Empty:
            return;
        case Statement::Kind::StaticAssert:
            diagnostics_.error(statement.location, "block assertion reached raw lowering unprepared");
            return;
        case Statement::Kind::Return:
            if (!inline_frames_.empty()) {
                lower_inline_return(statement);
            } else if (std::ranges::any_of(statement.attributes,
                                           [](const Attribute& attribute) { return attribute.name == "musttail"; })) {
                lower_musttail(statement);
                // Even an invalid return ends this path. Don't also report
                // that the function falls off its end.
                if (current_block_) {
                    block(*current_block_).exit = mir::BlockExitKind::Unreachable;
                    current_block_.reset();
                }
            } else {
                diagnostics_.error(statement.location,
                                   "ordinary return is not permitted in a naked function; use an explicit target control-transfer built-in");
            }
            return;
        case Statement::Kind::If:
            lower_if(statement);
            return;
        case Statement::Kind::Switch:
            lower_switch(statement);
            return;
        case Statement::Kind::Case:
        case Statement::Kind::Default:
            diagnostics_.error(statement.location,
                               "case/default label is not inside a raw-compatible switch");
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
        case Statement::Kind::Break:
            if (break_targets_.empty() ||
                (!inline_frames_.empty() &&
                 break_targets_.size() <=
                     inline_frames_.back().break_base)) {
                diagnostics_.error(statement.location,
                                   "raw break is not inside a loop or switch");
            } else {
                (void)terminate_jump(break_targets_.back(),
                                     statement.location);
            }
            return;
        case Statement::Kind::Continue:
            if (loops_.empty() ||
                (!inline_frames_.empty() &&
                 loops_.size() <= inline_frames_.back().loop_base)) {
                diagnostics_.error(statement.location,
                                   "raw continue is not inside a loop");
            } else {
                (void)terminate_jump(loops_.back().continue_target,
                                     statement.location);
            }
            return;
        case Statement::Kind::Label:
            if (!inline_frames_.empty()) {
                diagnostics_.error(statement.location,
                                   "labels are not raw-compatible managed control flow");
            }
            return;
        }
    }

    void jump_to(const hir::Function& function, SourceLocation location) {
        const auto* form = find_instruction(target_, "$::_jmp");
        if (!form) return;
        mir::Instruction instruction{location, form, {}};
        mir::Operand operand;
        operand.location = location;
        operand.kind = mir::Operand::Kind::Label;
        operand.label.function = function.id;
        module_.function_references.insert(function.id.value);
        instruction.operands.push_back(std::move(operand));
        append_instruction(std::move(instruction));
    }

    void lower_musttail(const Statement& statement) {
        const auto* call = returned_call(statement);
        const hir::Function* callee{};
        if (call && call->left && call->left->kind == Expr::Kind::Name &&
            !bindings_.contains(name_key(*call->left))) resolve_object(*call->left, &callee);
        if (!callee) {
            diagnostics_.error(statement.location, "musttail in a naked function requires a directly named callee");
            return;
        }
        const auto lookup = [&](const NameKey& name) -> std::optional<mir::NakedBinding> {
            const auto binding = bindings_.find(name);
            const auto type = binding_types_.find(name);
            if (binding == bindings_.end() || type == binding_types_.end()) return std::nullopt;
            return mir::NakedBinding{std::string(binding->second->name),
                                      {type_bits(type->second), is_floating(type->second),
                                       signed_integer_type(type->second)}};
        };
        auto outgoing = place_(*callee);
        outgoing.registers = mir::naked_endpoints(*callee, std::move(outgoing.registers));
        if (const auto hidden = naked_tail_hidden_input(outgoing.stack); !hidden.empty()) {
            diagnostics_.error(call->location, "musttail in a naked function cannot supply the implicit ABI "
                                               "value in '" + std::string(hidden) + "'");
            return;
        }
        for (const auto& arg : outgoing.stack.arguments) {
            const auto i = arg.argument_index;
            if (i >= call->arguments.size() || outgoing.registers[i]) continue;
            if (std::ranges::any_of(arg.pieces, [](const auto& piece) {
                    return piece.location.kind == LocationKind::Stack;
                })) {
                diagnostics_.error(call->arguments[i]->location, "musttail in a naked function cannot pass "
                                   "stack parameter '" + callee->parameters[i].name + "'");
                return;
            }
        }
        if (!mir::check_naked_tail(hir_, processor(), diagnostics_, *current_function_, incoming_.registers,
                                   *callee, outgoing.registers, *call, lookup)) return;
        const auto* own = find_abi(target_, current_function_->abi);
        const auto* theirs = find_abi(target_, callee->abi);
        if (!own || !theirs) return;
        const auto failure = tail_stack_failure(*own, incoming_.stack, incoming_.popped,
                                                 *theirs, outgoing.stack, outgoing.popped);
        if (!failure.empty()) {
            diagnostics_.error(call->location, "musttail in a naked function cannot reach '" +
                               callee->source_name + "': " + std::string(failure));
            return;
        }
        jump_to(*callee, statement.location);
    }

    void lower_goto(const Statement& statement) {
        if (!statement.expression) return;
        const auto& destination = unparenthesized(*statement.expression);
        if (destination.kind != Expr::Kind::Name) {
            diagnostics_.error(
                destination.location,
                "raw goto target must be a same-function label or hard-bound label value");
            return;
        }
        const auto binding = bindings_.find(name_key(destination));
        const bool object_expression = statement.expression->kind != Expr::Kind::Name &&
            binding != bindings_.end();
        if (const auto* target_label = object_expression
                ? nullptr : find_label(destination)) {
            std::string reason;
            if (target_label->owner != current_function_->id &&
                !hir::compatible_label_transfer(hir_, current_function_->id, *target_label, &reason)) {
                diagnostics_.error(destination.location, reason);
                return;
            }
            const auto* form = find_instruction(target_, "$::_jmp");
            if (!form) return;
            mir::Instruction instruction{statement.location, form, {}};
            instruction.operands.push_back(
                label_operand(*target_label, destination.location));
            append_instruction(std::move(instruction));
            return;
        }
        if (statement.expression->kind == Expr::Kind::Name &&
            resolved_label_binding(destination).kind == LabelBinding::Kind::Reference) {
            diagnostics_.error(destination.location,
                "raw goto target does not name a visible label in its retained source binding");
            return;
        }
        if (binding == bindings_.end()) {
            const hir::Function* function{};
            resolve_object(destination, &function);
            if (function && !function->fixed_address) {
                jump_to(*function, destination.location);
                return;
            }
        }
        if (binding == bindings_.end() ||
            !label_bindings_.contains(name_key(destination))) {
            diagnostics_.error(destination.location,
                               "raw goto target is not a hard-bound label value");
            return;
        }
        const auto* form = find_instruction(target_, "$::_jmp_indirect");
        if (!form) return;
        mir::Instruction instruction{statement.location, form, {}};
        instruction.operands.push_back(
            register_operand(*binding->second, destination.location));
        append_instruction(std::move(instruction));
    }

    void lower_declaration(const VariableDecl& declaration) {
        const Expr* initializer = declaration.initializer.get();
        if (initializer) {
            const auto unbraced = unbrace_initializer(*initializer, declaration.type);
            if (!unbraced.value) {
                if (unbraced.error) diagnostics_.error(unbraced.error_location, unbraced.error);
                return;
            }
            initializer = unbraced.value;
        }
        if (!inline_frames_.empty() && !declaration.storage_register &&
            !declaration.storage_stack && !declaration.storage_static &&
            !declaration.location_name) {
            if (declaration.dynamic_array_bound || !is_scalar(declaration.type)) {
                diagnostics_.error(
                    declaration.location,
                    "raw_inline automatic objects must be fixed-size non-address-taken scalars");
                return;
            }
            const auto* entry = acquire_scratch(
                declaration.type, declaration.location, "local '" +
                    declaration.name + "'");
            if (!entry) return;
            inline_frames_.back().owned.push_back(entry);
            bindings_[name_key(declaration)] = entry;
            binding_types_[name_key(declaration)] = declaration.type;
            binding_signed_[name_key(declaration)] =
                signed_integer_type(declaration.type);
            inline_frames_.back().readonly_names.erase(name_key(declaration));
            if (initializer) {
                (void)lower_inline_value(*initializer, *entry,
                                         declaration.type);
            }
            return;
        }
        if (!inline_frames_.empty()) {
            diagnostics_.error(
                declaration.location,
                "raw_inline local requires automatic scalar storage; explicit register, stack, static, and VLA storage are not compatible");
            return;
        }
        if (!declaration.storage_register || declaration.storage_stack ||
            !declaration.location_name || *declaration.location_name == "auto") {
            diagnostics_.error(declaration.location,
                               "ordinary automatic and stack objects are not permitted in a naked function");
            return;
        }
        const auto* entry = direct_register(*declaration.location_name,
                                            declaration.location, declaration.name);
        if (!entry) return;
        if (!raw_binding_type(*entry, declaration.type)) {
            diagnostics_.error(
                declaration.location,
                "raw register '" + std::string(entry->name) +
                    "' cannot carry object type '" +
                    type_name(declaration.type) + "'");
            return;
        }
        if (entry->storage == "rsp") {
            diagnostics_.error(declaration.location,
                               "a naked function cannot bind a local to 'rsp', use $::stack_address() to read it");
            return;
        }
        if (bindings_.contains(name_key(declaration))) {
            diagnostics_.error(declaration.location,
                               "duplicate raw register object '" + declaration.name + "'");
            return;
        }
        bindings_[name_key(declaration)] = entry;
        protected_storages_.insert(std::string(entry->storage));
        binding_types_[name_key(declaration)] = declaration.type;
        binding_signed_[name_key(declaration)] = signed_integer_type(declaration.type);
        if (declaration.type->kind == Type::Kind::Builtin &&
            declaration.type->builtin == BuiltinType::Label) {
            label_bindings_.insert(name_key(declaration));
        }
        if (!initializer) return;
        if (!raw_integer_type(declaration.type) &&
            !raw_scalar_float_type(declaration.type)) {
            diagnostics_.error(initializer->location,
                               "raw register initializer requires a supported scalar register value");
            return;
        }
        (void)lower_inline_value(*initializer, *entry,
                                 declaration.type);
    }

    static mir::Operand register_operand(const RegisterEntry& entry,
                                         SourceLocation location) {
        mir::Operand operand;
        operand.kind = mir::Operand::Kind::Register;
        operand.location = location;
        operand.reg = {std::string(entry.name), std::string(entry.storage), entry.bits};
        return operand;
    }

    static mir::Operand immediate_operand(std::uint64_t value, unsigned bits,
                                          SourceLocation location) {
        mir::Operand operand;
        operand.kind = mir::Operand::Kind::Immediate;
        operand.location = location;
        operand.immediate.value = value;
        operand.immediate.bits = bits;
        return operand;
    }

    static mir::Operand memory_operand(const RawMemoryAddress& address,
                                       SourceLocation location) {
        mir::Operand operand;
        operand.kind = mir::Operand::Kind::Memory;
        operand.location = location;
        operand.memory.object = address.object;
        if (address.base) {
            operand.memory.base = {
                std::string(address.base->name),
                std::string(address.base->storage), address.base->bits};
        }
        if (address.index) {
            operand.memory.index = mir::RegisterOperand{
                std::string(address.index->name),
                std::string(address.index->storage), address.index->bits};
            operand.memory.scale = address.scale;
        }
        operand.memory.displacement = address.displacement;
        operand.memory.bits = type_bits(address.pointee);
        operand.memory.is_volatile = address.pointee->is_volatile;
        operand.memory.is_atomic = address.pointee->is_atomic;
        return operand;
    }

    // The static-duration object a name in the current raw body denotes:
    // the unit's own static object, else the group's.
    const hir::Object* resolve_object(NameUse name, const hir::Function** entry = nullptr) const {
        if (!current_function_) return nullptr;
        const auto* source = current_function_->definition;
        for (const auto& candidate : namespace_candidates(name,
                source ? source->source_namespace : std::string{},
                source ? source->imports : std::vector<std::string>{})) {
            const hir::Object* result{};
            for (const auto& object : hir_.objects) {
                if (object.source_name != candidate) continue;
                if (object.linkage == Linkage::Static) {
                    if (object.source_unit == current_function_->source_unit) return &object;
                } else result = &object;
            }
            if (result) return result;
            for (const auto& function : hir_.functions)
                if (function.source_name == candidate &&
                    (function.linkage != Linkage::Static ||
                     function.source_unit == current_function_->source_unit)) {
                    if (entry) *entry = &function;
                    return nullptr;
                }
        }
        return nullptr;
    }

    // The memory of a static-duration object that `expression` names and no
    // register object shadows. Raw code reads, writes, and addresses it like
    // a pointer access, relative to the instruction pointer.
    std::optional<RawMemoryAddress> object_address(const Expr& expression) {
        const auto& source = unparenthesized(expression);
        if (source.kind != Expr::Kind::Name ||
            bindings_.contains(name_key(source))) {
            return std::nullopt;
        }
        const auto* object = resolve_object(NameUse(source));
        if (!object) return std::nullopt;
        const auto* declaration = object->definition ? object->definition
            : object->declarations.empty() ? nullptr
                                           : object->declarations.front();
        if (!declaration || !declaration->type) return std::nullopt;
        if (object->is_thread_local) {
            diagnostics_.error(source.location,
                               "raw code cannot address thread-local object '" +
                                   source.text + "'");
        }
        module_.object_references.insert(object->id.value);
        RawMemoryAddress result;
        result.pointee = declaration->type;
        result.object = object->id;
        return result;
    }

    std::optional<mir::PatchSink> resolve_patch_sink(
        const Expr& expression, PatchAddressRepresentation representation) {
        if (!current_function_) return std::nullopt;
        auto resolve = [&](NameUse name) { return resolve_object(name); };
        auto sink = mir::resolve_patch_sink_designator(
            expression, hir_, target_, representation, resolve, diagnostics_);
        if (!sink) return std::nullopt;
        module_.object_definitions.insert(sink->object.value);
        return sink;
    }

    bool reads_bound_object(const Expr& expression) const {
        if (expression.kind == Expr::Kind::Name && bindings_.contains(name_key(expression))) return true;
        for (const auto* child : {expression.left.get(), expression.right.get(), expression.third.get()})
            if (child && reads_bound_object(*child)) return true;
        return std::ranges::any_of(expression.arguments, [&](const auto& arg) { return reads_bound_object(*arg); });
    }

    std::optional<mir::Operand> patch_operand(const Expr& call,
                                               const InstructionOperandEntry* field = nullptr) {
        if (call.arguments.empty() || call.arguments.size() > 2) {
            diagnostics_.error(call.location, "$::patch requires an initial value and optional address sink");
            return std::nullopt;
        }
        const auto& initial = unparenthesized(*call.arguments.front());
        const auto& lexical = inline_frames_.empty() ? *current_function_ : *inline_frames_.back().function;
        const auto type = initial.evaluated_integer ? builtin_type(initial.evaluated_integer->type) :
            expression_type(initial);
        const auto* materializer = type ? find_patch_value_materializer(target_, type_name(type)) : nullptr;
        if (!materializer || (field && !patch_operand_accepts_type(*field, type_name(type), materializer->bits))) {
            diagnostics_.error(initial.location, field ?
                "raw patch initial requires a constant of exactly a registered patch-field type" :
                "selected target has no contiguous materializer for this $::patch type");
            return std::nullopt;
        }
        auto operand = immediate_operand(initial.evaluated_integer ? initial.evaluated_integer->value.low : 0,
                                         materializer->bits, call.location);
        auto& immediate = operand.immediate;
        immediate.patch = true;
        if (!initial.evaluated_integer) {
            if (materializer->supports_symbol_relocation && !reads_bound_object(initial))
                immediate.address = data::relocatable_address(hir_, {lexical.source_name, lexical.source_unit},
                                                               initial, processor(), true);
            if (!immediate.address || (immediate.address->object && hir_.object(*immediate.address->object).is_thread_local)) {
                diagnostics_.error(initial.location, "$::patch initial value must be a translation-time integer or relocatable address");
                return std::nullopt;
            }
            if (immediate.address->object) module_.object_references.insert(immediate.address->object->value);
        }
        if (call.arguments.size() == 2) {
            immediate.patch_sink = resolve_patch_sink(*call.arguments[1], materializer->patch_address);
            if (!immediate.patch_sink) return std::nullopt;
        }
        const auto origin = token_origin(call.left->location).identity;
        auto& origins = current_patch_origins_[lexical.id.value];
        if (const auto it = origins.find(origin); it != origins.end()) {
            const auto& previous = it->second;
            if (previous.type != type->builtin || previous.cell.value != immediate.value ||
                previous.cell.patch_sink != immediate.patch_sink || previous.cell.address != immediate.address) {
                diagnostics_.error(call.location, "copies of one $::patch expression disagree on type, initial value, or address sink");
                return std::nullopt;
            }
            immediate.patch_id = previous.cell.patch_id;
        } else {
            if (immediate.patch_sink &&
                !patch_sinks_.emplace(immediate.patch_sink->object.value, immediate.patch_sink->offset).second) {
                diagnostics_.error(call.location, "$::patch address sink is used by more than one site");
                return std::nullopt;
            }
            immediate.patch_id = next_patch_id_++;
            origins.emplace(origin, PatchCell{type->builtin, immediate});
            current_.patch_origins.push_back({lexical.id, call.location});
        }
        return operand;
    }

    bool materialize_patch(const Expr& source, const RegisterEntry& destination) {
        auto cell = patch_operand(source);
        if (!cell) return false;
        const auto bits = cell->immediate.bits;
        const auto* view = integer_storage_view(destination.storage, bits);
        if (!view) return false;
        const auto* form = binary_immediate_form(bits == 64 ? "$::_movabs" : "$::_mov", *view,
                                                  cell->immediate.value);
        if (!form) {
            diagnostics_.error(source.location, "no register move for this patch materializer");
            return false;
        }
        append_instruction({source.location, form, {register_operand(*view, source.location), *cell}});
        const auto& init = unparenthesized(*source.arguments.front());
        const bool sign = init.evaluated_integer && signed_integer_type(builtin_type(init.evaluated_integer->type));
        return bits >= destination.bits || emit_integer_extension(destination, *view, sign, source.location);
    }

    std::optional<mir::Operand> lower_operand(const Expr& original_expression,
                                             const InstructionOperandEntry& specification) {
        const auto& expression = unparenthesized(original_expression);
        const Expr* source = &expression;
        if (expression.kind == Expr::Kind::Call && expression.left && expression.left->text == "$::patch") {
            if (!specification.patchable) {
                diagnostics_.error(expression.location, "selected instruction operand has no stable patchable field");
                return std::nullopt;
            }
            return patch_operand(expression, &specification);
        }
        if (specification.allow_label) {
            if (const auto* label = resolve_label(*source)) {
                return label_operand(*label, source->location);
            }
            return std::nullopt;
        }
        if (specification.allow_memory) {
            const auto address = memory_address(*source, true);
            if (!address) return std::nullopt;
            const auto bits = type_bits(address->pointee);
            if (specification.memory_bits != 0 &&
                bits != specification.memory_bits) {
                diagnostics_.error(
                    source->location,
                    "instruction memory operand requires a " +
                        std::to_string(specification.memory_bits) +
                        "-bit lvalue");
                return std::nullopt;
            }
            if (address->pointee->is_atomic &&
                !specification.allow_atomic_memory) {
                diagnostics_.error(
                    source->location,
                    "ordinary instruction form cannot access an atomic-qualified lvalue");
                return std::nullopt;
            }
            if ((specification.role == InstructionOperandRole::Output ||
                 specification.role == InstructionOperandRole::InOut) &&
                address->pointee->is_const) {
                diagnostics_.error(source->location,
                                   "instruction cannot write a const-qualified lvalue");
                return std::nullopt;
            }
            return memory_operand(*address, source->location);
        }
        if (source->kind == Expr::Kind::Name && specification.allow_register) {
            const auto found = bindings_.find(name_key(*source));
            if (found == bindings_.end()) {
                diagnostics_.error(source->location,
                                    "unknown raw register object '" + source->text + "'");
                return std::nullopt;
            }
            const auto* entry = found->second;
            if (entry->bits != specification.register_bits) {
                diagnostics_.error(expression.location,
                                   "instruction operand requires a " +
                                       std::to_string(specification.register_bits) +
                                       "-bit register");
                return std::nullopt;
            }
            if (!specification.register_class.empty() &&
                entry->register_class != specification.register_class) {
                diagnostics_.error(
                    expression.location,
                    "instruction operand requires target register class '" +
                        std::string(specification.register_class) + "'");
                return std::nullopt;
            }
            if (!specification.register_storage.empty() &&
                entry->storage != specification.register_storage) {
                diagnostics_.error(
                    expression.location,
                    "instruction operand requires physical register '" +
                        std::string(specification.register_storage) + "'");
                return std::nullopt;
            }
            if ((specification.role == InstructionOperandRole::Output ||
                 specification.role == InstructionOperandRole::InOut) &&
                entry->storage == "rsp") {
                diagnostics_.error(expression.location,
                                   "raw stack pointer changes must use registry-declared stack instructions");
                return std::nullopt;
            }
            return register_operand(*entry, source->location);
        }
        if (specification.allow_immediate) {
            if (const auto value = integer_literal(*source)) {
                if (!fits_instruction_immediate(*value, specification)) {
                    diagnostics_.error(source->location, "immediate does not fit the selected x86-64 instruction form");
                    return std::nullopt;
                }
                auto operand = immediate_operand(*value, specification.immediate_bits, source->location);
                return operand;
            }
        }
        diagnostics_.error(expression.location,
                           "operand does not match the target instruction registry form");
        return std::nullopt;
    }

    static bool register_matches(const RegisterEntry& entry,
                                 const InstructionOperandEntry& operand) {
        return operand.allow_register && entry.bits == operand.register_bits &&
               (operand.register_class.empty() ||
                entry.register_class == operand.register_class) &&
               (operand.register_storage.empty() ||
                entry.storage == operand.register_storage);
    }

    const InstructionEntry* unary_register_form(
        std::string_view name, const RegisterEntry& destination) const {
        for (const auto* form : find_instruction_forms(target_, name)) {
            if (!missing_feature(*form) && form->operands.size() == 1 &&
                register_matches(destination, form->operands[0])) {
                return form;
            }
        }
        return nullptr;
    }

    const InstructionEntry* binary_register_form(
        std::string_view name, const RegisterEntry& destination,
        const RegisterEntry& source) const {
        for (const auto* form : find_instruction_forms(target_, name)) {
            if (!missing_feature(*form) && form->operands.size() == 2 &&
                register_matches(destination, form->operands[0]) &&
                register_matches(source, form->operands[1])) {
                return form;
            }
        }
        return nullptr;
    }

    const InstructionEntry* binary_immediate_form(
        std::string_view name, const RegisterEntry& destination,
        std::uint64_t value) const {
        for (const auto* form : find_instruction_forms(target_, name)) {
            if (!missing_feature(*form) && form->operands.size() == 2 &&
                register_matches(destination, form->operands[0]) &&
                form->operands[1].allow_immediate &&
                fits_instruction_immediate(value, form->operands[1])) {
                return form;
            }
        }
        return nullptr;
    }

    const InstructionEntry* register_memory_form(
        std::string_view name, const RegisterEntry& destination,
        const RawMemoryAddress& source) const {
        const auto bits = type_bits(source.pointee);
        for (const auto* form : find_instruction_forms(target_, name)) {
            if (!missing_feature(*form) && form->operands.size() == 2 &&
                register_matches(destination, form->operands[0]) &&
                form->operands[1].allow_memory &&
                (form->operands[1].memory_bits == 0 ||
                 form->operands[1].memory_bits == bits) &&
                (!source.pointee->is_atomic ||
                 form->operands[1].allow_atomic_memory)) {
                return form;
            }
        }
        return nullptr;
    }

    const InstructionEntry* memory_register_form(
        std::string_view name, const RawMemoryAddress& destination,
        const RegisterEntry& source) const {
        const auto bits = type_bits(destination.pointee);
        for (const auto* form : find_instruction_forms(target_, name)) {
            if (!missing_feature(*form) && form->operands.size() == 2 &&
                form->operands[0].allow_memory &&
                (form->operands[0].memory_bits == 0 ||
                 form->operands[0].memory_bits == bits) &&
                (!destination.pointee->is_atomic ||
                 form->operands[0].allow_atomic_memory) &&
                register_matches(source, form->operands[1])) {
                return form;
            }
        }
        return nullptr;
    }

    bool emit_register_move(const RegisterEntry& destination,
                            const RegisterEntry& source,
                            SourceLocation location) {
        if (destination.storage == source.storage &&
            destination.bits == source.bits) {
            return true;
        }
        const auto* form = binary_register_form("$::_mov", destination, source);
        if (!form) {
            diagnostics_.error(
                location,
                "raw-compatible value move has no legal target register form");
            return false;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(register_operand(destination, location));
        instruction.operands.push_back(register_operand(source, location));
        append_instruction(std::move(instruction));
        return true;
    }

    static bool raw_scalar_float_type(const TypePtr& type) {
        return type && type->kind == Type::Kind::Builtin &&
               (type->builtin == BuiltinType::F32 ||
                type->builtin == BuiltinType::F64);
    }

    static std::string_view scalar_float_name(const TypePtr& type,
                                              std::string_view f32,
                                              std::string_view f64) {
        return type && type->kind == Type::Kind::Builtin &&
                       type->builtin == BuiltinType::F32
                   ? f32
                   : f64;
    }

    bool emit_float_move(const RegisterEntry& destination,
                         const RegisterEntry& source,
                         const TypePtr& type, SourceLocation location) {
        if (destination.storage == source.storage) return true;
        const auto* form = binary_register_form(
            scalar_float_name(type, "$::_movss", "$::_movsd"),
            destination, source);
        if (!form) {
            diagnostics_.error(location,
                               "raw-compatible floating move has no legal target form");
            return false;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(register_operand(destination, location));
        instruction.operands.push_back(register_operand(source, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool emit_value_move(const RegisterEntry& destination,
                         const RegisterEntry& source, const TypePtr& type,
                         SourceLocation location) {
        return raw_scalar_float_type(type)
                   ? emit_float_move(destination, source, type, location)
                   : emit_register_move(destination, source, location);
    }

    bool emit_cross_class_move(std::string_view name,
                               const RegisterEntry& destination,
                               const RegisterEntry& source,
                               SourceLocation location) {
        const auto* form = binary_register_form(name, destination, source);
        if (!form) {
            diagnostics_.error(location,
                               "raw-compatible bit move has no legal target form");
            return false;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(register_operand(destination, location));
        instruction.operands.push_back(register_operand(source, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool emit_integer_constant(const RegisterEntry& destination,
                               std::uint64_t value,
                               SourceLocation location) {
        if (destination.register_class != "integer") {
            diagnostics_.error(location,
                               "raw-compatible integer constant requires an integer register");
            return false;
        }
        const auto* full = integer_storage_view(destination.storage, 64);
        const auto* form = find_instruction(target_, "$::_movabs");
        if (!full || !form || form->operands.size() != 2 ||
            !register_matches(*full, form->operands[0])) {
            diagnostics_.error(location,
                               "selected target cannot materialize a raw integer constant without a spill");
            return false;
        }
        if (destination.bits < 64) {
            value &= (std::uint64_t{1} << destination.bits) - 1;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(register_operand(*full, location));
        instruction.operands.push_back(immediate_operand(value, 64, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool emit_unary(std::string_view name, const RegisterEntry& destination,
                    SourceLocation location) {
        const auto* form = unary_register_form(name, destination);
        if (!form) {
            diagnostics_.error(location,
                               "raw-compatible unary operation has no legal target form");
            return false;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(register_operand(destination, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool emit_binary_register(std::string_view name,
                              const RegisterEntry& destination,
                              const RegisterEntry& source,
                              SourceLocation location) {
        const auto* form = binary_register_form(name, destination, source);
        if (!form) {
            diagnostics_.error(location,
                               "raw-compatible binary operation has no legal target register form");
            return false;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(register_operand(destination, location));
        instruction.operands.push_back(register_operand(source, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool emit_binary_immediate(std::string_view name,
                               const RegisterEntry& destination,
                               std::uint64_t value,
                               SourceLocation location) {
        const auto* form = binary_immediate_form(name, destination, value);
        if (!form) return false;
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(register_operand(destination, location));
        instruction.operands.push_back(
            immediate_operand(value, form->operands[1].immediate_bits, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool emit_load(const RegisterEntry& destination,
                   const RawMemoryAddress& source,
                   SourceLocation location) {
        const auto* form = register_memory_form("$::_mov", destination, source);
        if (!form) {
            diagnostics_.error(location,
                               "raw-compatible load has no legal target form");
            return false;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(register_operand(destination, location));
        instruction.operands.push_back(memory_operand(source, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool emit_store(const RawMemoryAddress& destination,
                    const RegisterEntry& source,
                    SourceLocation location) {
        if (destination.pointee->is_const) {
            diagnostics_.error(location,
                               "raw-compatible assignment cannot write a const-qualified lvalue");
            return false;
        }
        const auto* form = memory_register_form("$::_mov", destination, source);
        if (!form) {
            diagnostics_.error(location,
                               "raw-compatible store has no legal target form");
            return false;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(memory_operand(destination, location));
        instruction.operands.push_back(register_operand(source, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool emit_address(const RegisterEntry& destination,
                      const RawMemoryAddress& source,
                      SourceLocation location) {
        const auto* form = register_memory_form("$::_lea", destination, source);
        if (!form) {
            diagnostics_.error(location,
                               "raw-compatible address has no legal target form");
            return false;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(register_operand(destination, location));
        instruction.operands.push_back(memory_operand(source, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool emit_float_load(const RegisterEntry& destination,
                         const RawMemoryAddress& source,
                         const TypePtr& type, SourceLocation location) {
        const auto* form = register_memory_form(
            scalar_float_name(type, "$::_movss", "$::_movsd"),
            destination, source);
        if (!form) {
            diagnostics_.error(location,
                               "raw-compatible floating load has no legal target form");
            return false;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(register_operand(destination, location));
        instruction.operands.push_back(memory_operand(source, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool emit_float_store(const RawMemoryAddress& destination,
                          const RegisterEntry& source,
                          const TypePtr& type, SourceLocation location) {
        if (destination.pointee->is_const) {
            diagnostics_.error(location,
                               "raw-compatible assignment cannot write a const-qualified lvalue");
            return false;
        }
        const auto* form = memory_register_form(
            scalar_float_name(type, "$::_movss", "$::_movsd"),
            destination, source);
        if (!form) {
            diagnostics_.error(location,
                               "raw-compatible floating store has no legal target form");
            return false;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(memory_operand(destination, location));
        instruction.operands.push_back(register_operand(source, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool emit_integer_extension(const RegisterEntry& destination,
                                const RegisterEntry& source,
                                bool signed_source,
                                SourceLocation location) {
        if (destination.bits <= source.bits) {
            diagnostics_.error(location,
                               "internal raw extension requires a wider destination");
            return false;
        }
        if (!signed_source && source.bits == 32 && destination.bits == 64) {
            const auto* narrow_destination =
                integer_storage_view(destination.storage, 32);
            return narrow_destination &&
                   emit_register_move(*narrow_destination, source, location);
        }
        const auto* form = binary_register_form(
            signed_source ? "$::_movsx" : "$::_movzx", destination, source);
        if (!form) {
            diagnostics_.error(
                location,
                "selected target has no spill-free integer extension form");
            return false;
        }
        mir::Instruction instruction{location, form, {}};
        instruction.operands.push_back(register_operand(destination, location));
        instruction.operands.push_back(register_operand(source, location));
        append_instruction(std::move(instruction));
        return true;
    }

    bool lower_integer_cast(const Expr& expression,
                            const RegisterEntry& destination,
                            const TypePtr& destination_type,
                            const TypePtr& source_type) {
        if (!source_type || !raw_integer_type(source_type)) {
            diagnostics_.error(expression.location,
                               "raw-compatible cast requires an integer or pointer source");
            return false;
        }
        if (const auto immediate = integer_literal(expression)) {
            return emit_integer_constant(destination, *immediate,
                                         expression.location);
        }
        const RegisterEntry* source = nullptr;
        const RegisterEntry* scratch = nullptr;
        const auto& value = unparenthesized(expression);
        if (value.kind == Expr::Kind::Name) {
            const auto found = bindings_.find(name_key(value));
            if (found != bindings_.end()) {
                source = integer_storage_view(found->second->storage,
                                              type_bits(source_type));
            }
        }
        if (!source) {
            scratch = acquire_scratch(source_type, expression.location,
                                      "cast temporary");
            source = scratch;
            if (!source ||
                !lower_inline_value(expression, *source, source_type)) {
                release_scratch(scratch);
                return false;
            }
        }
        bool result{};
        if (destination.bits == source->bits) {
            result = emit_register_move(destination, *source,
                                        expression.location);
        } else if (destination.bits < source->bits) {
            const auto* narrowed = integer_storage_view(source->storage,
                                                        destination.bits);
            result = narrowed && emit_register_move(destination, *narrowed,
                                                    expression.location);
        } else {
            result = emit_integer_extension(destination, *source,
                                            signed_integer_type(source_type),
                                            expression.location);
        }
        release_scratch(scratch);
        (void)destination_type;
        return result;
    }

    static bool raw_integer_type(const TypePtr& type) {
        return type &&
               ((type->kind == Type::Kind::Builtin && is_integer(type)) ||
                type->kind == Type::Kind::Pointer) &&
               type_bits(type) <= 64;
    }

    static TypePtr floating_common_type(const TypePtr& left, const TypePtr& right) {
        if (!raw_scalar_float_type(left)) return raw_scalar_float_type(right) ? right : TypePtr{};
        if (!raw_scalar_float_type(right)) return left;
        return type_bits(left) >= type_bits(right) ? left : right;
    }

    TypePtr expression_type(const Expr& expression,
                            const TypePtr& fallback = {}) const {
        const auto& source = unparenthesized(expression);
        if (source.kind == Expr::Kind::Integer && source.evaluated_integer)
            return builtin_type(source.evaluated_integer->type);
        if (source.kind == Expr::Kind::Floating) {
            if (source.rare->evaluated_floating) {
                return builtin_type(source.rare->evaluated_floating->type);
            }
            return builtin_type(source.text.ends_with("f32")
                                    ? BuiltinType::F32 : BuiltinType::F64);
        }
        if (source.kind == Expr::Kind::Name) {
            const auto found = binding_types_.find(name_key(source));
            if (found != binding_types_.end()) return found->second;
            if (const auto* object = resolve_object(NameUse(source)); object && !object->declarations.empty())
                return object->declarations.front()->type;
        }
        if (source.kind == Expr::Kind::Cast && source.type) return source.type;
        if (source.kind == Expr::Kind::Unary && source.left &&
            (source.text == "+" || source.text == "-" ||
             source.text == "~")) {
            return expression_type(*source.left, fallback);
        }
        if (source.kind == Expr::Kind::Call && source.left &&
            source.left->kind == Expr::Kind::Name) {
            if (control_intrinsic(source) == ControlIntrinsic::Expect ||
                memory_intrinsic(source) != MemoryIntrinsic::None)
                return expression_type(*source.arguments.front(), fallback);
            if (floating_intrinsic(source) != FloatingIntrinsic::None)
                return expression_type(*source.arguments.front(), fallback);
            if (const auto bit = bit_intrinsic(source); bit != BitIntrinsic::None)
                return bit_count_intrinsic(bit) ? builtin_type(BuiltinType::U32) : expression_type(*source.arguments.front());
            if (source.left->text == "$::patch" && !source.arguments.empty()) {
                const auto& initial = unparenthesized(*source.arguments.front());
                return initial.evaluated_integer ? builtin_type(initial.evaluated_integer->type) : expression_type(initial);
            }
            if (const auto* callee = raw_inline_function(source.left->text);
                callee && callee->definition) {
                return callee->definition->return_type;
            }
        }
        if (source.kind == Expr::Kind::Unary && source.text == "*" &&
            source.left) {
            const auto pointer = expression_type(*source.left);
            if (pointer && pointer->kind == Type::Kind::Pointer) {
                return pointer->pointee;
            }
        }
        if (source.kind == Expr::Kind::Binary && source.text == "index" &&
            source.left) {
            const auto pointer = expression_type(*source.left);
            if (pointer && pointer->kind == Type::Kind::Pointer) {
                return pointer->pointee;
            }
        }
        if (source.kind == Expr::Kind::Binary && source.left &&
            !comparison_operator(source.text) && source.text != "&&" &&
            source.text != "||") {
            const auto left = expression_type(*source.left, fallback);
            const auto right = source.right ? expression_type(*source.right) : TypePtr{};
            if (const auto floating = floating_common_type(left, right)) return floating;
            return left;
        }
        return fallback;
    }

    static std::optional<std::string_view> binary_instruction(
        std::string_view operation, bool signed_value) {
        if (operation == "+" || operation == "+=") return "$::_add";
        if (operation == "-" || operation == "-=") return "$::_sub";
        if (operation == "^" || operation == "^=") return "$::_xor";
        if (operation == "&" || operation == "&=") return "$::_and";
        if (operation == "|" || operation == "|=") return "$::_or";
        if (operation == "*" || operation == "*=") return "$::_imul";
        if (operation == "<<" || operation == "<<=") return "$::_shl";
        if (operation == ">>" || operation == ">>=") {
            return signed_value ? "$::_sar" : "$::_shr";
        }
        return std::nullopt;
    }

    const RegisterEntry* acquire_fixed_scratch(
        std::string_view storage, const TypePtr& type,
        const RegisterEntry& destination, SourceLocation location,
        bool& owned) {
        owned = false;
        const auto* view = storage_view(storage, type);
        if (!view) {
            diagnostics_.error(location,
                               "selected target has no required fixed-register view");
            return nullptr;
        }
        if (destination.storage == storage) return view;
        if (std::find(raw_inline_scratch_.begin(), raw_inline_scratch_.end(),
                      storage) == raw_inline_scratch_.end() ||
            protected_storages_.contains(std::string(storage)) ||
            scratch_in_use_.contains(std::string(storage))) {
            diagnostics_.error(
                location,
                "raw-compatible division requires '" + std::string(storage) +
                    "' in the naked caller's available clobber contract");
            return nullptr;
        }
        scratch_in_use_.insert(std::string(storage));
        owned = true;
        return view;
    }

    bool apply_division_rhs(std::string_view operation,
                            const RegisterEntry& destination,
                            const TypePtr& type, const Expr& right,
                            SourceLocation location,
                            const RegisterEntry* prepared_divisor = nullptr) {
        if (destination.bits < 16 || destination.bits > 64) {
            diagnostics_.error(
                location,
                "raw-compatible division currently requires a 16-, 32-, or 64-bit integer value");
            return false;
        }
        bool accumulator_owned{};
        bool high_owned{};
        const auto* accumulator = acquire_fixed_scratch(
            "rax", type, destination, location, accumulator_owned);
        if (!accumulator) return false;
        const auto* high = acquire_fixed_scratch(
            "rdx", type, destination, location, high_owned);
        if (!high) {
            if (accumulator_owned) release_scratch(accumulator);
            return false;
        }

        const auto& divisor_expression = unparenthesized(right);
        const RegisterEntry* divisor = prepared_divisor;
        const RegisterEntry* divisor_scratch = nullptr;
        if (divisor && (divisor->storage == "rax" ||
                        divisor->storage == "rdx")) {
            diagnostics_.error(right.location,
                               "raw-compatible preserved division operand requires a non-fixed clobber register");
            if (high_owned) release_scratch(high);
            if (accumulator_owned) release_scratch(accumulator);
            return false;
        }
        if (!divisor && divisor_expression.kind == Expr::Kind::Name) {
            const auto found = bindings_.find(name_key(divisor_expression));
            if (found != bindings_.end()) {
                divisor = integer_storage_view(found->second->storage,
                                               destination.bits);
                if (divisor && (divisor->storage == "rax" ||
                                divisor->storage == "rdx")) {
                    divisor = nullptr;
                }
            }
        }
        if (!divisor) {
            divisor_scratch = acquire_scratch(type, right.location,
                                              "division operand");
            divisor = divisor_scratch;
            if (!divisor ||
                !lower_inline_value(right, *divisor, type)) {
                release_scratch(divisor_scratch);
                if (high_owned) release_scratch(high);
                if (accumulator_owned) release_scratch(accumulator);
                return false;
            }
        }

        bool result = emit_register_move(*accumulator, destination, location);
        const bool signed_division = signed_integer_type(type);
        if (result && signed_division) {
            const auto name = destination.bits == 16 ? "$::_cwd" :
                              destination.bits == 32 ? "$::_cdq" : "$::_cqo";
            const auto* extend = find_instruction(target_, name);
            if (!extend || missing_feature(*extend)) {
                diagnostics_.error(
                    location,
                    "selected target has no fixed-register signed-division setup");
                result = false;
            } else {
                append_instruction({location, extend, {}});
            }
        } else if (result) {
            result = emit_integer_constant(*high, 0, location);
        }
        if (result) {
            const auto* divide = unary_register_form(
                signed_division ? "$::_idiv" : "$::_div", *divisor);
            if (!divide) {
                diagnostics_.error(location,
                                   "selected target has no fixed-register division form");
                result = false;
            } else {
                mir::Instruction instruction{location, divide, {}};
                instruction.operands.push_back(
                    register_operand(*divisor, right.location));
                append_instruction(std::move(instruction));
            }
        }
        if (result) {
            const bool remainder = operation == "%" || operation == "%=";
            result = emit_register_move(destination,
                                        remainder ? *high : *accumulator,
                                        location);
        }
        release_scratch(divisor_scratch);
        if (high_owned) release_scratch(high);
        if (accumulator_owned) release_scratch(accumulator);
        return result;
    }

    bool apply_binary_rhs(std::string_view operation,
                          const RegisterEntry& destination,
                          const TypePtr& type, const Expr& right,
                          SourceLocation location,
                          const RegisterEntry* prepared_source = nullptr) {
        if (operation == "/" || operation == "/=" || operation == "%" ||
            operation == "%=") {
            return apply_division_rhs(operation, destination, type, right,
                                      location, prepared_source);
        }
        const auto instruction_name =
            binary_instruction(operation, signed_integer_type(type));
        if (!instruction_name) {
            diagnostics_.error(location,
                               "raw-compatible operator '" +
                                   std::string(operation) +
                                   "' has no spill-free target legalization");
            return false;
        }
        if (prepared_source) {
            return emit_binary_register(*instruction_name, destination,
                                        *prepared_source, location);
        }
        const auto& source = unparenthesized(right);
        if (const auto immediate = integer_literal(source)) {
            if (emit_binary_immediate(*instruction_name, destination,
                                      *immediate, location)) {
                return true;
            }
            if (operation == "<<" || operation == "<<=" ||
                operation == ">>" || operation == ">>=") {
                diagnostics_.error(
                    source.location,
                    "raw-compatible shift count does not fit the target's immediate form");
                return false;
            }
        }
        if (source.kind == Expr::Kind::Name) {
            const auto found = bindings_.find(name_key(source));
            if (found != bindings_.end() &&
                found->second->bits == destination.bits &&
                found->second->register_class == destination.register_class) {
                return emit_binary_register(*instruction_name, destination,
                                            *found->second, location);
            }
        }
        if (operation == "<<" || operation == "<<=" ||
            operation == ">>" || operation == ">>=") {
            diagnostics_.error(
                source.location,
                "raw-compatible variable shifts require an explicitly modeled count-register form");
            return false;
        }
        const auto* scratch = acquire_scratch(type, source.location,
                                              "expression temporary");
        if (!scratch) return false;
        const bool lowered = lower_inline_value(source, *scratch, type);
        const bool emitted = lowered &&
            emit_binary_register(*instruction_name, destination, *scratch,
                                 location);
        release_scratch(scratch);
        return emitted;
    }

    bool lower_inline_boolean(const Expr& expression,
                              const RegisterEntry& destination,
                              const TypePtr& type) {
        const auto yes = new_block(expression.location);
        const auto no = new_block(expression.location);
        const auto merge = new_block(expression.location);
        if (!lower_raw_condition(expression, yes, no)) return false;
        enter_block(yes);
        const bool yes_ok = emit_integer_constant(destination, 1,
                                                  expression.location);
        if (current_block_) (void)terminate_jump(merge, expression.location);
        enter_block(no);
        const bool no_ok = emit_integer_constant(destination, 0,
                                                 expression.location);
        if (current_block_) (void)terminate_jump(merge, expression.location);
        enter_block(merge);
        (void)type;
        return yes_ok && no_ok;
    }

    bool emit_float_constant(const Expr& expression,
                             const RegisterEntry& destination,
                             const TypePtr& type) {
        const auto format = type->builtin == BuiltinType::F32
                                ? floating::Format::Binary32
                                : floating::Format::Binary64;
        floating::Value value;
        if (expression.rare->evaluated_floating) {
            const auto& evaluated = *expression.rare->evaluated_floating;
            const auto source_format = evaluated.type == BuiltinType::F32
                ? floating::Format::Binary32
                : evaluated.type == BuiltinType::F80
                    ? floating::Format::Extended80
                    : evaluated.type == BuiltinType::F128
                        ? floating::Format::Binary128
                        : floating::Format::Binary64;
            value = {evaluated.bits, source_format};
        } else {
            auto literal = expression.text;
            auto source_format = floating::Format::Binary64;
            if (literal.ends_with("f32")) {
                source_format = floating::Format::Binary32;
                literal.resize(literal.size() - 3);
            } else if (literal.ends_with("f80")) {
                source_format = floating::Format::Extended80;
                literal.resize(literal.size() - 3);
            } else if (literal.ends_with("f128")) {
                source_format = floating::Format::Binary128;
                literal.resize(literal.size() - 4);
            } else if (literal.ends_with("f64")) {
                literal.resize(literal.size() - 3);
            } else if (literal.ends_with("fptr")) {
                literal.resize(literal.size() - 4);
            } else if (literal.ends_with('f') || literal.ends_with('F')) {
                source_format = floating::Format::Binary32;
                literal.pop_back();
            }
            const auto parsed = floating::parse(std::move(literal),
                                                source_format);
            if (!parsed) {
                diagnostics_.error(expression.location,
                                   "invalid raw-compatible floating literal");
                return false;
            }
            value = *parsed;
        }
        value = floating::convert(value, format, processor().nan_encoding());
        const auto* bits = acquire_scratch(
            builtin_type(type->builtin == BuiltinType::F32
                             ? BuiltinType::U32 : BuiltinType::U64),
            expression.location, "floating constant bits");
        if (!bits) return false;
        const bool emitted =
            emit_integer_constant(*bits, value.bits.low, expression.location) &&
            emit_cross_class_move(type->builtin == BuiltinType::F32
                                      ? "$::_movd" : "$::_movq",
                                  destination, *bits, expression.location);
        release_scratch(bits);
        return emitted;
    }

    bool apply_float_binary_rhs(std::string_view operation,
                                const RegisterEntry& destination,
                                const TypePtr& type, const Expr& right,
                                SourceLocation location,
                                const RegisterEntry* prepared_source = nullptr) {
        std::string_view instruction;
        if (operation == "+" || operation == "+=") {
            instruction = scalar_float_name(type, "$::_addss", "$::_addsd");
        } else if (operation == "-" || operation == "-=") {
            instruction = scalar_float_name(type, "$::_subss", "$::_subsd");
        } else if (operation == "*" || operation == "*=") {
            instruction = scalar_float_name(type, "$::_mulss", "$::_mulsd");
        } else if (operation == "/" || operation == "/=") {
            instruction = scalar_float_name(type, "$::_divss", "$::_divsd");
        } else {
            diagnostics_.error(location,
                               "raw-compatible floating operator '" +
                                   std::string(operation) +
                                   "' has no spill-free target legalization");
            return false;
        }
        if (prepared_source) {
            return emit_binary_register(instruction, destination,
                                        *prepared_source, location);
        }
        const auto& source = unparenthesized(right);
        if (source.kind == Expr::Kind::Name) {
            const auto found = bindings_.find(name_key(source));
            const auto found_type = binding_types_.find(name_key(source));
            if (found != bindings_.end() &&
                found_type != binding_types_.end() &&
                raw_scalar_float_type(found_type->second) &&
                found_type->second->builtin == type->builtin &&
                found->second->register_class == "simd") {
                return emit_binary_register(instruction, destination,
                                            *found->second, location);
            }
        }
        const auto* scratch = acquire_scratch(type, source.location,
                                              "floating expression temporary");
        if (!scratch) return false;
        const bool emitted = lower_inline_value(source, *scratch, type) &&
            emit_binary_register(instruction, destination, *scratch, location);
        release_scratch(scratch);
        return emitted;
    }

    bool expression_reads_storage(const Expr& expression,
                                  std::string_view storage) const {
        const auto& source = unparenthesized(expression);
        if (source.kind == Expr::Kind::Name) {
            const auto found = bindings_.find(name_key(source));
            return found != bindings_.end() &&
                   found->second->storage == storage;
        }
        for (const auto* child : {source.left.get(), source.right.get(),
                                  source.third.get()}) {
            if (child && expression_reads_storage(*child, storage)) return true;
        }
        for (const auto& argument : source.arguments) {
            if (argument && expression_reads_storage(*argument, storage)) {
                return true;
            }
        }
        return false;
    }

    bool direct_name_uses_storage(const Expr& expression,
                                  std::string_view storage) const {
        const auto& source = unparenthesized(expression);
        if (source.kind != Expr::Kind::Name) return false;
        const auto found = bindings_.find(name_key(source));
        return found != bindings_.end() &&
               found->second->storage == storage;
    }

    bool lower_float_intrinsic(const Expr& call, FloatingIntrinsic op, const RegisterEntry& dest,
                               const TypePtr& type) {
        const auto& left = *call.arguments.front();
        const auto loc = call.location;
        const bool single = type->builtin == BuiltinType::F32;
        const auto shl = single ? "$::_pslld" : "$::_psllq";
        const auto shr = single ? "$::_psrld" : "$::_psrlq";
        const auto magnitude = [&] {
            return emit_binary_immediate(shl, dest, 1, loc) && emit_binary_immediate(shr, dest, 1, loc);
        };
        if (op == FloatingIntrinsic::Sqrt || op == FloatingIntrinsic::Fabs) {
            if (!lower_inline_value(left, dest, type)) return false;
            return op == FloatingIntrinsic::Fabs ? magnitude() :
                emit_binary_register(single ? "$::_sqrtss" : "$::_sqrtsd", dest, dest, loc);
        }
        const auto& right = unparenthesized(*call.arguments[1]);
        const auto* input = right.kind == Expr::Kind::Name && bindings_.contains(name_key(right)) ?
            bindings_.at(name_key(right)) : nullptr;
        const RegisterEntry* scratch = nullptr;
        if (!input || input->storage == dest.storage || op == FloatingIntrinsic::Copysign) {
            scratch = acquire_scratch(type, loc, "floating intrinsic operand");
            if (!scratch || !lower_inline_value(right, *scratch, type)) {
                release_scratch(scratch);
                return false;
            }
            input = scratch;
        }
        bool ok = lower_inline_value(left, dest, type);
        if (op == FloatingIntrinsic::Copysign) {
            const auto shift = type_bits(type) - 1;
            ok = ok && magnitude() && emit_binary_immediate(shr, *input, shift, loc) &&
                emit_binary_immediate(shl, *input, shift, loc) &&
                emit_binary_register(single ? "$::_orps" : "$::_orpd", dest, *input, loc);
        } else {
            const auto compare = single ? "$::_ucomiss" : "$::_ucomisd";
            const auto ordered = new_block(loc), unordered = new_block(loc);
            const auto take_right = new_block(loc), done = new_block(loc);
            ok = ok && emit_binary_register(compare, dest, *input, loc) &&
                terminate_condition("$::_jp", unordered, ordered, loc);
            enter_block(ordered);
            ok &= terminate_condition(op == FloatingIntrinsic::Fmin ? "$::_ja" : "$::_jb", take_right, done, loc);
            enter_block(unordered);
            ok &= emit_binary_register(compare, *input, *input, loc) &&
                terminate_condition("$::_jp", done, take_right, loc);
            enter_block(take_right);
            ok &= emit_float_move(dest, *input, type, loc) && terminate_jump(done, loc);
            enter_block(done);
        }
        release_scratch(scratch);
        return ok;
    }

    bool lower_inline_float_value(const Expr& expression,
                                  const RegisterEntry& destination,
                                  const TypePtr& type) {
        const auto& source = unparenthesized(expression);
        if (destination.register_class != "simd" || destination.bits != 128) {
            diagnostics_.error(source.location,
                               "raw-compatible f32/f64 value requires a SIMD register");
            return false;
        }
        if (const auto op = floating_intrinsic(source); op != FloatingIntrinsic::None)
            return lower_float_intrinsic(source, op, destination, type);
        if (source.kind == Expr::Kind::Floating) {
            return emit_float_constant(source, destination, type);
        }
        if (source.kind == Expr::Kind::Name) {
            const auto found = bindings_.find(name_key(source));
            const auto found_type = binding_types_.find(name_key(source));
            if (found == bindings_.end()) {
                if (unbound_parameter(source)) return false;
                if (const auto address = object_address(source)) {
                    return emit_float_load(destination, *address, type,
                                           source.location);
                }
            }
            if (found == bindings_.end() ||
                found_type == binding_types_.end() ||
                !raw_scalar_float_type(found_type->second) ||
                found_type->second->builtin != type->builtin ||
                found->second->register_class != "simd") {
                diagnostics_.error(source.location,
                                   "raw-compatible floating value requires a matching f32/f64 SIMD register; conversion is not yet legalized");
                return false;
            }
            return emit_float_move(destination, *found->second, type,
                                   source.location);
        }
        if ((source.kind == Expr::Kind::Unary && source.text == "*") ||
            (source.kind == Expr::Kind::Binary && source.text == "index")) {
            const auto address = memory_address(source, true);
            return address && emit_float_load(destination, *address, type,
                                              source.location);
        }
        if (source.kind == Expr::Kind::Unary && source.left &&
            source.text == "+") {
            return lower_inline_value(*source.left, destination, type);
        }
        if (source.kind == Expr::Kind::Unary && source.left &&
            source.text == "-") {
            if (!lower_inline_value(*source.left, destination, type)) {
                return false;
            }
            const auto* sign = acquire_scratch(type, source.location,
                                               "floating sign mask");
            if (!sign) return false;
            const auto* bits = acquire_scratch(
                builtin_type(type->builtin == BuiltinType::F32
                                 ? BuiltinType::U32 : BuiltinType::U64),
                source.location, "floating sign bits");
            if (!bits) {
                release_scratch(sign);
                return false;
            }
            const bool emitted =
                emit_integer_constant(*bits,
                    type->builtin == BuiltinType::F32
                        ? UINT64_C(0x80000000)
                        : UINT64_C(0x8000000000000000),
                    source.location) &&
                emit_cross_class_move(type->builtin == BuiltinType::F32
                                          ? "$::_movd" : "$::_movq",
                                      *sign, *bits, source.location) &&
                emit_binary_register(type->builtin == BuiltinType::F32
                                         ? "$::_xorps" : "$::_xorpd",
                                     destination, *sign, source.location);
            release_scratch(bits);
            release_scratch(sign);
            return emitted;
        }
        if (source.kind == Expr::Kind::Binary && source.left && source.right) {
            const RegisterEntry* preserved = nullptr;
            if (expression_reads_storage(*source.right, destination.storage) &&
                !direct_name_uses_storage(*source.left,
                                          destination.storage)) {
                preserved = acquire_scratch(type, source.right->location,
                                            "preserved floating operand");
                if (!preserved) return false;
                if (!lower_inline_value(*source.right, *preserved, type)) {
                    release_scratch(preserved);
                    return false;
                }
            }
            const bool emitted =
                lower_inline_value(*source.left, destination, type) &&
                apply_float_binary_rhs(source.text, destination, type,
                                       *source.right, source.location,
                                       preserved);
            release_scratch(preserved);
            return emitted;
        }
        if (source.kind == Expr::Kind::Conditional && source.left &&
            source.right && source.third) {
            if (const auto condition = raw_constant_condition(*source.left)) {
                return lower_inline_value(
                    *(*condition ? source.right : source.third), destination,
                    type);
            }
            const auto yes = new_block(source.right->location);
            const auto no = new_block(source.third->location);
            const auto merge = new_block(source.location);
            if (!lower_raw_condition(*source.left, yes, no)) return false;
            enter_block(yes);
            const bool yes_ok = lower_inline_value(*source.right, destination,
                                                   type);
            if (current_block_) (void)terminate_jump(merge, source.location);
            enter_block(no);
            const bool no_ok = lower_inline_value(*source.third, destination,
                                                  type);
            if (current_block_) (void)terminate_jump(merge, source.location);
            enter_block(merge);
            return yes_ok && no_ok;
        }
        if (source.kind == Expr::Kind::Assign) {
            const auto assigned_type = source.left
                ? expression_type(*source.left) : TypePtr{};
            if (!raw_scalar_float_type(assigned_type) ||
                assigned_type->builtin != type->builtin) {
                diagnostics_.error(source.location,
                                   "raw-compatible floating assignment value requires a matching f32/f64 type");
                return false;
            }
            return lower_inline_assignment(source, &destination);
        }
        if (source.kind == Expr::Kind::Call) {
            const auto call_type = expression_type(source);
            if (!raw_scalar_float_type(call_type) ||
                call_type->builtin != type->builtin) {
                diagnostics_.error(source.location,
                                   "raw-compatible floating call result requires a matching f32/f64 type");
                return false;
            }
            return lower_raw_inline_call(source, &destination);
        }
        diagnostics_.error(source.location,
                           "raw-compatible floating expression cannot be legalized without a call, stack object, or spill");
        return false;
    }

    bool lower_memory_intrinsic(const Expr& call, MemoryIntrinsic op, const RegisterEntry* result) {
        const auto loc = call.location;
        const auto pointer = builtin_type(BuiltinType::Uptr);
        const auto byte = builtin_type(BuiltinType::U8);
        std::vector<const RegisterEntry*> temporaries;
        const auto temporary = [&](const TypePtr& type) {
            const auto* reg = acquire_scratch(type, loc, "memory intrinsic");
            temporaries.push_back(reg);
            return reg;
        };
        // An argument can use its bound register directly when subsequent
        // arguments cannot alter it. Otherwise snapshot it in source order.
        const auto argument = [&](std::size_t index, const TypePtr& type) -> const RegisterEntry* {
            const auto& expr = unparenthesized(*call.arguments[index]);
            const auto from = expression_type(expr, type);
            bool stable = true;
            for (auto i = index + 1; i < call.arguments.size(); ++i) {
                const auto& later = unparenthesized(*call.arguments[i]);
                stable &= later.kind == Expr::Kind::Name || integer_literal(later).has_value();
            }
            if (stable && expr.kind == Expr::Kind::Name && type_bits(from) >= type_bits(type)) {
                if (const auto it = bindings_.find(name_key(expr)); it != bindings_.end())
                    return integer_storage_view(it->second->storage, type_bits(type));
            }
            const auto* reg = temporary(type);
            return reg && lower_integer_cast(expr, *reg, type, from) ? reg : nullptr;
        };
        const bool empty = integer_literal(*call.arguments[2]) == 0;
        const auto& second = unparenthesized(*call.arguments[1]);
        if (empty && (integer_literal(second) ||
                      (second.kind == Expr::Kind::Name && bindings_.contains(name_key(second))))) {
            const auto& first = *call.arguments[0];
            if (result) return lower_integer_cast(first, *result, pointer, expression_type(first, pointer));
            const auto& value = unparenthesized(first);
            if (integer_literal(value) || (value.kind == Expr::Kind::Name && bindings_.contains(name_key(value))))
                return true;
        }
        const auto* dst = argument(0, pointer);
        const bool fill = op == MemoryIntrinsic::Set;
        const auto* src = argument(1, fill ? byte : pointer);
        const auto* count = empty ? nullptr : argument(2, pointer);
        bool ok = dst && src && (empty || count);
        if (ok && count) {
            const auto* index = temporary(pointer);
            const auto* data = fill ? src : temporary(byte);
            if (index && data) {
                const RawMemoryAddress output{dst, index, 1, byte, 0, {}};
                const RawMemoryAddress input{src, index, 1, byte, 0, {}};
                const auto copy = [&] {
                    return (fill || emit_load(*data, input, loc)) && emit_store(output, *data, loc);
                };
                const auto forward = new_block(loc), next = new_block(loc), done = new_block(loc);
                ok = emit_binary_register("$::_test", *count, *count, loc);
                if (op == MemoryIntrinsic::Move) {
                    const auto direction = new_block(loc), backward = new_block(loc), previous = new_block(loc);
                    ok &= terminate_condition("$::_je", done, direction, loc);
                    enter_block(direction);
                    ok &= emit_binary_register("$::_cmp", *dst, *src, loc) &&
                        terminate_condition("$::_ja", backward, forward, loc);
                    enter_block(backward);
                    ok &= emit_register_move(*index, *count, loc) && terminate_jump(previous, loc);
                    enter_block(previous);
                    ok &= emit_binary_immediate("$::_sub", *index, 1, loc) && copy() &&
                        terminate_condition("$::_jne", previous, done, loc);
                } else {
                    ok &= terminate_condition("$::_je", done, forward, loc);
                }
                enter_block(forward);
                ok &= emit_integer_constant(*index, 0, loc) && terminate_jump(next, loc);
                enter_block(next);
                ok &= copy() && emit_binary_immediate("$::_add", *index, 1, loc) &&
                    emit_binary_register("$::_cmp", *index, *count, loc) &&
                    terminate_condition("$::_jne", next, done, loc);
                enter_block(done);
            } else {
                ok = false;
            }
        }
        if (ok && result) ok = emit_register_move(*result, *dst, loc);
        for (const auto* reg : temporaries) release_scratch(reg);
        return ok;
    }

    bool lower_bit_value(const Expr& call, BitIntrinsic op, const RegisterEntry& destination) {
        const auto& arg = unparenthesized(*call.arguments.front());
        const auto type = expression_type(arg);
        if (!raw_integer_type(type)) {
            diagnostics_.error(arg.location, "raw bit intrinsic requires an integer operand of at most 64 bits");
            return false;
        }
        const auto bits = type_bits(type);
        const auto loc = call.location;
        auto* dest = integer_storage_view(destination.storage, bits);
        if (!dest) return false;
        const auto finish = [&] {
            return destination.bits <= bits || emit_integer_extension(destination, *dest, signed_integer_type(type), loc);
        };
        if (op == BitIntrinsic::Bswap) {
            return lower_inline_value(arg, *dest, type) &&
                (bits == 8 || (bits == 16 ? emit_binary_immediate("$::_rol", *dest, 8, loc) :
                                            emit_unary("$::_bswap", *dest, loc))) && finish();
        }
        if (op == BitIntrinsic::Rotl || op == BitIntrinsic::Rotr) {
            const auto& amount = unparenthesized(*call.arguments[1]);
            const auto name = op == BitIntrinsic::Rotl ? "$::_rol" : "$::_ror";
            if (const auto n = integer_literal(amount))
                return lower_inline_value(arg, *dest, type) &&
                    emit_binary_immediate(name, *dest, *n % bits, loc) && finish();
            const auto count_type = expression_type(amount);
            if (!raw_integer_type(count_type)) {
                diagnostics_.error(amount.location, "raw rotation requires an integer count of at most 64 bits");
                return false;
            }
            const auto* count = amount.kind == Expr::Kind::Name && bindings_.contains(name_key(amount)) ?
                bindings_.at(name_key(amount)) : nullptr;
            const RegisterEntry* saved = nullptr;
            if (!count || count->storage == dest->storage) {
                saved = acquire_scratch(count_type, loc, "rotation count");
                if (!saved || !lower_inline_value(amount, *saved, count_type)) {
                    release_scratch(saved);
                    return false;
                }
                count = saved;
            }
            bool ok = lower_inline_value(arg, *dest, type);
            // A count outside CL can stay in its bound register.
            for (unsigned step = 1; ok && step < bits; step *= 2) {
                const auto rotate = new_block(loc), next = new_block(loc);
                ok = emit_binary_immediate("$::_test", *count, step, loc) &&
                    terminate_condition("$::_jne", rotate, next, loc);
                enter_block(rotate);
                ok &= emit_binary_immediate(name, *dest, step, loc) && terminate_jump(next, loc);
                enter_block(next);
            }
            release_scratch(saved);
            return ok && finish();
        }
        const auto* input = arg.kind == Expr::Kind::Name && bindings_.contains(name_key(arg)) ?
            bindings_.at(name_key(arg)) : nullptr;
        const RegisterEntry* scratch = nullptr;
        const auto* count = integer_storage_view(destination.storage, 32);
        if (op == BitIntrinsic::Popcount && !feature_enabled("popcnt")) {
            if (!input || input->storage == dest->storage) {
                scratch = acquire_scratch(type, loc, "population count operand");
                if (!scratch || !lower_inline_value(arg, *scratch, type)) {
                    release_scratch(scratch);
                    return false;
                }
                input = scratch;
            }
            // BT masks its register index to the word width. Keep the count
            // above those index bits so a baseline CPU needs no third GPR.
            const auto word = std::max(16U, bits);
            input = integer_storage_view(input->storage, word);
            const auto* index = integer_storage_view(destination.storage, word);
            const auto test = new_block(loc), set = new_block(loc), advance = new_block(loc), done = new_block(loc);
            bool ok = emit_integer_constant(*count, 0, loc) && terminate_jump(test, loc);
            enter_block(test);
            ok &= emit_binary_register("$::_bt", *input, *index, loc) &&
                terminate_condition("$::_jb", set, advance, loc);
            enter_block(set);
            ok &= emit_binary_immediate("$::_add", *count, word, loc) && terminate_jump(advance, loc);
            enter_block(advance);
            ok &= emit_binary_immediate("$::_add", *count, 1, loc) &&
                emit_binary_immediate("$::_test", *count, bits - 1, loc) &&
                terminate_condition("$::_jne", test, done, loc);
            enter_block(done);
            ok &= emit_binary_immediate("$::_sub", *count, bits, loc) &&
                emit_binary_immediate("$::_shr", *count, static_cast<unsigned>(std::countr_zero(word)), loc);
            release_scratch(scratch);
            return ok;
        }
        if (!input) {
            if (!lower_inline_value(arg, *dest, type)) return false;
            input = dest;
        }
        if (bits < 32) {
            if (!emit_integer_extension(*count, *input, false, loc)) return false;
            input = count;
        }
        dest = integer_storage_view(destination.storage, input->bits);
        if (op == BitIntrinsic::Popcount)
            return emit_binary_register("$::_popcnt", *dest, *input, loc);
        const auto nonzero = new_block(loc), zero = new_block(loc), done = new_block(loc);
        bool ok = emit_binary_register(op == BitIntrinsic::Clz ? "$::_bsr" : "$::_bsf", *dest, *input, loc) &&
            terminate_condition("$::_je", zero, nonzero, loc);
        enter_block(nonzero);
        if (op == BitIntrinsic::Clz) ok &= emit_binary_immediate("$::_xor", *count, bits - 1, loc);
        ok &= terminate_jump(done, loc);
        enter_block(zero);
        ok &= emit_integer_constant(*count, bits, loc) && terminate_jump(done, loc);
        enter_block(done);
        return ok;
    }

    bool integer_to_float(const RegisterEntry& input, const TypePtr& from,
                          const RegisterEntry& result, const TypePtr& to,
                          SourceLocation location) {
        const auto convert = scalar_float_name(to, "$::_cvtsi2ss", "$::_cvtsi2sd");
        const bool sign = signed_integer_type(from);
        if (input.bits == 64 && !sign) {
            const auto low = new_block(location), high = new_block(location);
            const auto odd = new_block(location), scaled = new_block(location), done = new_block(location);
            const auto* half = acquire_scratch(from, location, "unsigned conversion");
            if (!half) return false;
            bool ok = emit_binary_immediate("$::_cmp", input, 0, location) &&
                terminate_condition("$::_jl", high, low, location);
            enter_block(low);
            ok &= emit_binary_register(convert, result, input, location) && terminate_jump(done, location);
            enter_block(high);
            // Round the discarded bit into the low bit before converting half.
            ok &= emit_register_move(*half, input, location) &&
                emit_binary_immediate("$::_shr", *half, 1, location) &&
                terminate_condition("$::_jb", odd, scaled, location);
            enter_block(odd);
            ok &= emit_binary_immediate("$::_or", *half, 1, location) && terminate_jump(scaled, location);
            enter_block(scaled);
            ok &= emit_binary_register(convert, result, *half, location) &&
                emit_binary_register(scalar_float_name(to, "$::_addss", "$::_addsd"), result, result, location) &&
                terminate_jump(done, location);
            enter_block(done);
            release_scratch(half);
            return ok;
        }
        if (input.bits == 64 || (input.bits == 32 && sign))
            return emit_binary_register(convert, result, input, location);
        const auto* wide = acquire_scratch(builtin_type(input.bits == 32 ? BuiltinType::I64 : BuiltinType::I32),
                                           location, "integer conversion");
        const bool ok = wide && emit_integer_extension(*wide, input, sign, location) &&
            emit_binary_register(convert, result, *wide, location);
        release_scratch(wide);
        return ok;
    }

    bool float_to_integer(const RegisterEntry& input, const TypePtr& from,
                          const RegisterEntry& result, const TypePtr& to,
                          SourceLocation location) {
        const auto convert = scalar_float_name(from, "$::_cvttss2si", "$::_cvttsd2si");
        if (result.bits != 64 || signed_integer_type(to)) {
            const auto width = result.bits == 32 && !signed_integer_type(to) ? 64U :
                               std::max(32U, result.bits);
            return emit_binary_register(convert, *integer_storage_view(result.storage, width), input, location);
        }
        const auto* temp = acquire_scratch(from, location, "unsigned conversion");
        if (!temp) return false;
        const bool single = from->builtin == BuiltinType::F32;
        const auto* bits = integer_storage_view(result.storage, single ? 32 : 64);
        const auto load = [&](std::uint64_t value) {
            return emit_integer_constant(*bits, value, location) &&
                emit_binary_register(single ? "$::_movd" : "$::_movq", *temp, *bits, location);
        };
        const auto low = new_block(location), high = new_block(location), done = new_block(location);
        bool ok = load(single ? 0x5f000000ULL : 0x43e0000000000000ULL) &&
            emit_binary_register(single ? "$::_ucomiss" : "$::_ucomisd", input, *temp, location) &&
            terminate_condition("$::_jae", high, low, location);
        enter_block(low);
        ok &= emit_binary_register(convert, result, input, location) && terminate_jump(done, location);
        enter_block(high);
        ok &= load(single ? 0xdf000000ULL : 0xc3e0000000000000ULL) &&
            emit_binary_register(single ? "$::_addss" : "$::_addsd", *temp, input, location) &&
            emit_binary_register(convert, result, *temp, location) &&
            emit_binary_immediate("$::_bts", result, 63, location) && terminate_jump(done, location);
        enter_block(done);
        release_scratch(temp);
        return ok;
    }

    bool lower_float_conversion(const Expr& value, const TypePtr& from,
                                const RegisterEntry& result, const TypePtr& to) {
        if (to->kind == Type::Kind::Builtin && to->builtin == BuiltinType::Bool)
            return lower_inline_boolean(value, result, to);
        const RegisterEntry* input = nullptr;
        const RegisterEntry* scratch = nullptr;
        if (value.kind == Expr::Kind::Name) {
            const auto found = bindings_.find(name_key(value));
            if (found != bindings_.end()) input = storage_view(found->second->storage, from);
        }
        if (!input) {
            scratch = acquire_scratch(from, value.location, "conversion operand");
            if (!scratch || !lower_inline_value(value, *scratch, from)) {
                release_scratch(scratch);
                return false;
            }
            input = scratch;
        }
        bool ok;
        if (!raw_scalar_float_type(from)) {
            ok = integer_to_float(*input, from, result, to, value.location);
        } else if (!raw_scalar_float_type(to)) {
            ok = float_to_integer(*input, from, result, to, value.location);
        } else {
            ok = emit_binary_register(scalar_float_name(from, "$::_cvtss2sd", "$::_cvtsd2ss"),
                                      result, *input, value.location);
        }
        release_scratch(scratch);
        return ok;
    }

    bool lower_inline_value(const Expr& expression,
                            const RegisterEntry& destination,
                            const TypePtr& type) {
        const auto& source = unparenthesized(expression);
        const bool cast = source.kind == Expr::Kind::Cast && source.left && source.type &&
            source.type->kind == type->kind && source.type->builtin == type->builtin;
        const auto& value = cast ? unparenthesized(*source.left) : source;
        const auto from = expression_type(value);
        if (from && (raw_scalar_float_type(from) || raw_scalar_float_type(type)) &&
            (raw_scalar_float_type(from) || raw_integer_type(from)) &&
            (raw_scalar_float_type(type) || raw_integer_type(type)) &&
            (from->kind != type->kind || from->builtin != type->builtin))
            return lower_float_conversion(value, from, destination, type);
        if (cast && raw_scalar_float_type(type))
            return lower_inline_value(value, destination, type);
        if (raw_scalar_float_type(type)) {
            return lower_inline_float_value(source, destination, type);
        }
        if (!raw_integer_type(type) || destination.register_class != "integer" ||
            destination.bits != type_bits(type)) {
            diagnostics_.error(
                source.location,
                "raw-compatible scalar lowering currently requires an integer or pointer value of at most 64 bits in a matching GPR");
            return false;
        }
        if (control_intrinsic(source) == ControlIntrinsic::Expect) {
            const auto& input = *source.arguments.front();
            return lower_integer_cast(input, destination, type, expression_type(input, type));
        }
        if (const auto op = memory_intrinsic(source); op != MemoryIntrinsic::None)
            return lower_memory_intrinsic(source, op, &destination);
        if (const auto bit = bit_intrinsic(source); bit != BitIntrinsic::None)
            return lower_bit_value(source, bit, destination);
        if (source.kind == Expr::Kind::Call && source.left && source.left->text == "$::patch")
            return materialize_patch(source, destination);
        if (source.kind == Expr::Kind::Call && source.left && source.left->kind == Expr::Kind::Name &&
            (source.left->text == "$::stack_address" || source.left->text == "$::return_address")) {
            if (!source.arguments.empty() || source.left->text == "$::return_address") {
                diagnostics_.error(source.location, source.left->text == "$::return_address"
                    ? "$::return_address requires managed entry state and is not permitted in a naked function"
                    : "$::stack_address takes no arguments");
                return false;
            }
            const auto* sp = find_register(target_, "rsp");
            return sp && emit_binary_register("$::_mov", destination, *sp, source.location);
        }
        if (const auto immediate = integer_literal(source)) {
            return emit_integer_constant(destination, *immediate,
                                         source.location);
        }
        if (source.kind == Expr::Kind::Name) {
            const auto found = bindings_.find(name_key(source));
            if (found == bindings_.end()) {
                if (unbound_parameter(source)) return false;
                if (const auto address = object_address(source)) {
                    return emit_load(destination, *address, source.location);
                }
                diagnostics_.error(source.location,
                                   "raw-compatible value refers to unavailable object '" +
                                       source.text + "'");
                return false;
            }
            const auto* view = integer_storage_view(found->second->storage,
                                                    destination.bits);
            if (!view) {
                diagnostics_.error(source.location,
                                   "raw-compatible value has no matching physical register view");
                return false;
            }
            return emit_register_move(destination, *view, source.location);
        }
        if ((source.kind == Expr::Kind::Unary && source.text == "*") ||
            (source.kind == Expr::Kind::Binary && source.text == "index")) {
            const auto address = memory_address(source, true);
            return address && emit_load(destination, *address, source.location);
        }
        if (source.kind == Expr::Kind::Cast && source.left) {
            const auto source_type = expression_type(*source.left, type);
            return lower_integer_cast(*source.left, destination, type,
                                      source_type);
        }
        if (source.kind == Expr::Kind::Unary && source.left) {
            if (source.text == "&") {
                if (const auto address = object_address(*source.left)) {
                    return emit_address(destination, *address,
                                        source.location);
                }
                diagnostics_.error(
                    source.location,
                    "raw-compatible code can take only the address of a "
                    "static-duration object");
                return false;
            }
            if (source.text == "+") {
                return lower_inline_value(*source.left, destination, type);
            }
            if (source.text == "-" || source.text == "~") {
                if (!lower_inline_value(*source.left, destination, type)) {
                    return false;
                }
                return emit_unary(source.text == "-" ? "$::_neg" : "$::_not",
                                  destination, source.location);
            }
            if (source.text == "!") {
                return lower_inline_boolean(source, destination, type);
            }
        }
        if (source.kind == Expr::Kind::Binary && source.left && source.right) {
            if (comparison_operator(source.text) || source.text == "&&" ||
                source.text == "||") {
                return lower_inline_boolean(source, destination, type);
            }
            const RegisterEntry* preserved = nullptr;
            if (expression_reads_storage(*source.right, destination.storage) &&
                !direct_name_uses_storage(*source.left,
                                          destination.storage)) {
                preserved = acquire_scratch(type, source.right->location,
                                            "preserved expression operand");
                if (!preserved) return false;
                if (!lower_inline_value(*source.right, *preserved, type)) {
                    release_scratch(preserved);
                    return false;
                }
            }
            const bool emitted =
                lower_inline_value(*source.left, destination, type) &&
                apply_binary_rhs(source.text, destination, type,
                                 *source.right, source.location, preserved);
            release_scratch(preserved);
            return emitted;
        }
        if (source.kind == Expr::Kind::Conditional && source.left &&
            source.right && source.third) {
            if (const auto condition = raw_constant_condition(*source.left)) {
                return lower_inline_value(
                    *(*condition ? source.right : source.third), destination,
                    type);
            }
            const auto yes = new_block(source.right->location);
            const auto no = new_block(source.third->location);
            const auto merge = new_block(source.location);
            if (!lower_raw_condition(*source.left, yes, no)) return false;
            enter_block(yes);
            const bool yes_ok =
                lower_inline_value(*source.right, destination, type);
            if (current_block_) (void)terminate_jump(merge, source.location);
            enter_block(no);
            const bool no_ok =
                lower_inline_value(*source.third, destination, type);
            if (current_block_) (void)terminate_jump(merge, source.location);
            enter_block(merge);
            return yes_ok && no_ok;
        }
        if (source.kind == Expr::Kind::Assign) {
            return lower_inline_assignment(source, &destination);
        }
        if (source.kind == Expr::Kind::Call) {
            return lower_raw_inline_call(source, &destination);
        }
        diagnostics_.error(
            source.location,
            "raw-compatible expression cannot be legalized without a call, stack object, or spill");
        return false;
    }

    bool lower_inline_assignment(const Expr& expression,
                                 const RegisterEntry* value_destination) {
        if (!expression.left || !expression.right) {
            diagnostics_.error(expression.location,
                               "raw-compatible assignment is incomplete");
            return false;
        }
        const auto& destination_expression =
            unparenthesized(*expression.left);
        auto object = object_address(destination_expression);
        if (destination_expression.kind == Expr::Kind::Name && !object) {
            const auto found = bindings_.find(name_key(destination_expression));
            const auto type_found =
                binding_types_.find(name_key(destination_expression));
            if (found == bindings_.end() || type_found == binding_types_.end()) {
                if (unbound_parameter(destination_expression)) return false;
                diagnostics_.error(
                    destination_expression.location,
                    "raw assignment destination is not an available scalar register");
                return false;
            }
            if (!inline_frames_.empty() &&
                inline_frames_.back().readonly_names.contains(
                    name_key(destination_expression))) {
                diagnostics_.error(
                    destination_expression.location,
                    "raw_inline cannot modify a const parameter cell");
                return false;
            }
            bool lowered{};
            if (expression.text == "=") {
                lowered = lower_inline_value(*expression.right, *found->second,
                                             type_found->second);
            } else {
                lowered = raw_scalar_float_type(type_found->second)
                    ? apply_float_binary_rhs(expression.text, *found->second,
                                             type_found->second,
                                             *expression.right,
                                             expression.location)
                    : apply_binary_rhs(expression.text, *found->second,
                                       type_found->second, *expression.right,
                                       expression.location);
            }
            if (!lowered || !value_destination) return lowered;
            const auto* view = raw_scalar_float_type(type_found->second)
                ? storage_view(found->second->storage, type_found->second)
                : integer_storage_view(found->second->storage,
                                       value_destination->bits);
            if (!view) {
                diagnostics_.error(
                    expression.location,
                    "raw-compatible assignment result has no matching register view");
                return false;
            }
            return emit_value_move(*value_destination, *view,
                                   type_found->second, expression.location);
        }
        if (!object &&
            !((destination_expression.kind == Expr::Kind::Unary &&
               destination_expression.text == "*") ||
              (destination_expression.kind == Expr::Kind::Binary &&
               destination_expression.text == "index"))) {
            diagnostics_.error(
                destination_expression.location,
                "raw-compatible assignment requires a scalar local/register, static object, or pointer lvalue");
            return false;
        }
        const auto address = object ? object
            : memory_address(destination_expression, true);
        if (!address) return false;
        if (expression.text != "=" && !is_integer(address->pointee) &&
            !raw_scalar_float_type(address->pointee)) {
            diagnostics_.error(expression.location,
                "raw-compatible pointer compound assignment requires an integer or f32/f64 pointee");
            return false;
        }
        const auto* scratch = acquire_scratch(address->pointee,
                                              expression.location,
                                              "store value");
        if (!scratch) return false;
        const bool floating = raw_scalar_float_type(address->pointee);
        bool lowered = expression.text == "="
            ? lower_inline_value(*expression.right, *scratch,
                                 address->pointee)
            : floating
                ? emit_float_load(*scratch, *address, address->pointee,
                                  expression.location) &&
                  apply_float_binary_rhs(expression.text, *scratch,
                      address->pointee, *expression.right,
                      expression.location)
                : emit_load(*scratch, *address, expression.location) &&
                  apply_binary_rhs(expression.text, *scratch,
                      address->pointee, *expression.right,
                      expression.location);
        if (lowered && value_destination) {
            const auto* view = floating
                ? storage_view(scratch->storage, address->pointee)
                : integer_storage_view(scratch->storage,
                                       value_destination->bits);
            lowered = view && emit_value_move(*value_destination, *view,
                                              address->pointee,
                                              expression.location);
        }
        if (lowered) {
            lowered = floating
                ? emit_float_store(*address, *scratch, address->pointee,
                                   expression.location)
                : emit_store(*address, *scratch, expression.location);
        }
        release_scratch(scratch);
        return lowered;
    }

    bool raw_parameter_written(const Expr& expression,
                               const NameKey& parameter) const {
        const bool write = expression.kind == Expr::Kind::Assign ||
            (expression.kind == Expr::Kind::Unary &&
             (expression.text == "++" || expression.text == "--" ||
              expression.text == "post++" || expression.text == "post--"));
        if (write && expression.left) {
            const auto& target = unparenthesized(*expression.left);
            if (target.kind == Expr::Kind::Name &&
                name_key(target) == parameter) return true;
        }
        if (expression.kind == Expr::Kind::Call && expression.left) {
            const auto* callee = expression.left->kind == Expr::Kind::Name
                ? raw_inline_function(expression.left->text) : nullptr;
            for (std::size_t index = 0; callee && index < expression.arguments.size(); ++index) {
                if (index >= callee->parameters.size() ||
                    callee->parameters[index].mode == ParameterMode::In)
                    continue;
                const auto& actual = unparenthesized(*expression.arguments[index]);
                if (actual.kind == Expr::Kind::Name &&
                    name_key(actual) == parameter) return true;
            }
        }
        if (expression.left && raw_parameter_written(*expression.left, parameter))
            return true;
        if (expression.right && raw_parameter_written(*expression.right, parameter))
            return true;
        if (expression.third && raw_parameter_written(*expression.third, parameter))
            return true;
        for (const auto& argument : expression.arguments)
            if (raw_parameter_written(*argument, parameter)) return true;
        for (const auto& entry : expression.initializer_entries) {
            if (entry.value && raw_parameter_written(*entry.value, parameter))
                return true;
            for (const auto& designator : entry.designators)
                if (designator.index &&
                    raw_parameter_written(*designator.index, parameter))
                    return true;
        }
        return false;
    }

    bool raw_parameter_written(const Statement& statement,
                               const NameKey& parameter) const {
        if (statement.declaration) {
            if (statement.declaration->dynamic_array_bound &&
                raw_parameter_written(*statement.declaration->dynamic_array_bound,
                                      parameter)) return true;
            if (statement.declaration->initializer &&
                raw_parameter_written(*statement.declaration->initializer,
                                      parameter)) return true;
        }
        for (const auto* expression : {statement.expression.get(),
                                       statement.condition.get()})
            if (expression && raw_parameter_written(*expression, parameter))
                return true;
        for (const auto& increment : statement.increments)
            if (raw_parameter_written(*increment, parameter)) return true;
        for (const auto& child : statement.statements)
            if (raw_parameter_written(*child, parameter)) return true;
        return (statement.first && raw_parameter_written(*statement.first, parameter)) ||
               (statement.second && raw_parameter_written(*statement.second, parameter));
    }

    // Diagnoses a call of `name`, which is neither a raw_inline function nor
    // a machine instruction, in a naked function or a raw_inline body.
    void naked_call_error(const Expr& expression, const std::string& name,
                          std::string_view ordinary) {
        diagnostics_.error(expression.location,
            name.starts_with("$::") && !name.starts_with("$::_")
                ? "built-in '" + name + "' is not implemented in an x86-64 naked function"
                : std::string(ordinary));
        for (auto frame = inline_frames_.rbegin(); frame != inline_frames_.rend(); ++frame)
            diagnostics_.note(frame->call, "inlined here");
    }

    bool lower_raw_inline_call(const Expr& expression,
                               const RegisterEntry* destination) {
        if (!expression.left || expression.left->kind != Expr::Kind::Name) {
            diagnostics_.error(expression.location,
                               "raw-compatible call must name a direct raw_inline function");
            return false;
        }
        const auto* callee = raw_inline_function(expression.left->text);
        if (!callee || !callee->definition || !callee->definition->body) {
            naked_call_error(expression, expression.left->text,
                "ordinary or indirect calls are not permitted in a naked function");
            return false;
        }
        if (!processor().includes(callee->processor(subtarget_))) {
            diagnostics_.error(expression.location, "incompatible target features for raw_inline call to '" +
                callee->source_name + "' from '" + current_function_->source_name + "'");
            return false;
        }
        if (expression.arguments.size() != callee->definition->parameters.size()) {
            diagnostics_.error(expression.location,
                               "raw_inline argument count does not match '" +
                                   callee->source_name + "'");
            return false;
        }
        if (inline_call_stack_.size() >= 128 ||
            std::find(inline_call_stack_.begin(), inline_call_stack_.end(),
                      callee->id.value) != inline_call_stack_.end()) {
            diagnostics_.error(
                expression.location,
                "recursive raw_inline call cannot be completely eliminated");
            return false;
        }
        const auto& result_type = callee->definition->return_type;
        const bool returns_void =
            result_type && result_type->kind == Type::Kind::Builtin &&
            result_type->builtin == BuiltinType::Void;
        if (returns_void == (destination != nullptr)) {
            diagnostics_.error(
                expression.location,
                returns_void
                    ? "void raw_inline call cannot produce a scalar value"
                    : "non-void raw_inline call requires a destination");
            return false;
        }
        if (destination && !raw_binding_type(*destination, result_type)) {
            diagnostics_.error(
                expression.location,
                "raw_inline result type does not match the physical destination register");
            return false;
        }

        auto saved_bindings = bindings_;
        auto saved_types = binding_types_;
        auto saved_signed = binding_signed_;
        auto saved_labels = label_bindings_;
        std::vector<const RegisterEntry*> owned;
        NameSet readonly_names;
        const auto cleanup = [&] {
            for (const auto* entry : owned) release_scratch(entry);
            bindings_ = std::move(saved_bindings);
            binding_types_ = std::move(saved_types);
            binding_signed_ = std::move(saved_signed);
            label_bindings_ = std::move(saved_labels);
        };

        std::vector<const RegisterEntry*> parameter_bindings;
        parameter_bindings.reserve(callee->definition->parameters.size());
        for (std::size_t index = 0;
             index < callee->definition->parameters.size(); ++index) {
            const auto& parameter = callee->definition->parameters[index];
            const auto& argument =
                unparenthesized(*expression.arguments[index]);
            const RegisterEntry* binding = nullptr;
            const bool copy_input_cell = parameter.mode == ParameterMode::In &&
                !parameter.type->is_const &&
                raw_parameter_written(*callee->definition->body,
                                      name_key(parameter));
            if (!copy_input_cell && argument.kind == Expr::Kind::Name) {
                const auto found = saved_bindings.find(name_key(argument));
                const auto found_type = saved_types.find(name_key(argument));
                const bool floating_mismatch =
                    raw_scalar_float_type(parameter.type) &&
                    (found_type == saved_types.end() ||
                     !raw_scalar_float_type(found_type->second) ||
                     found_type->second->builtin != parameter.type->builtin);
                if (found != saved_bindings.end() && !floating_mismatch) {
                    binding = storage_view(found->second->storage,
                                           parameter.type);
                }
            }
            if (!binding) {
                binding = acquire_scratch(parameter.type, argument.location,
                                          "raw_inline argument");
                if (!binding) {
                    cleanup();
                    return false;
                }
                owned.push_back(binding);
                if (!lower_inline_value(argument, *binding, parameter.type)) {
                    cleanup();
                    return false;
                }
            }
            parameter_bindings.push_back(binding);
        }
        for (std::size_t index = 0;
             index < callee->definition->parameters.size(); ++index) {
            const auto& parameter = callee->definition->parameters[index];
            const auto* binding = parameter_bindings[index];
            bindings_[name_key(parameter)] = binding;
            binding_types_[name_key(parameter)] = parameter.type;
            binding_signed_[name_key(parameter)] =
                signed_integer_type(parameter.type);
            if (parameter.type->is_const)
                readonly_names.insert(name_key(parameter));
        }

        const auto continuation = new_block(expression.location);
        inline_call_stack_.push_back(callee->id.value);
        inline_frames_.push_back(
            {callee, destination, result_type, continuation,
             std::move(owned), std::move(readonly_names), loops_.size(),
             break_targets_.size(), false, expression.location});
        lower_statement(*callee->definition->body);
        auto frame = std::move(inline_frames_.back());
        inline_frames_.pop_back();
        inline_call_stack_.pop_back();
        owned = std::move(frame.owned);
        if (current_block_) {
            if (!returns_void) {
                diagnostics_.error(
                    callee->location,
                    "raw_inline function can reach the end without returning a value");
            }
            (void)terminate_jump(continuation, expression.location);
        }
        cleanup();
        enter_block(continuation);
        return frame.saw_return || returns_void;
    }

    void lower_inline_return(const Statement& statement) {
        const auto* result = inline_frames_.back().result;
        const auto result_type = inline_frames_.back().result_type;
        const auto return_target = inline_frames_.back().return_target;
        const bool returns_void =
            result_type && result_type->kind == Type::Kind::Builtin &&
            result_type->builtin == BuiltinType::Void;
        if (returns_void) {
            if (statement.expression) {
                diagnostics_.error(statement.location,
                                   "void raw_inline function cannot return a value");
            }
        } else if (!statement.expression || !result) {
            diagnostics_.error(statement.location,
                               "non-void raw_inline function must return a value");
        } else {
            (void)lower_inline_value(*statement.expression, *result,
                                     result_type);
        }
        inline_frames_.back().saw_return = true;
        if (current_block_) {
            (void)terminate_jump(return_target, statement.location);
        }
    }

    void lower_expression_statement(const Expr& expression) {
        if (expression.kind == Expr::Kind::Assign) {
            lower_raw_assignment(expression);
            return;
        }
        if (!inline_frames_.empty() &&
            expression.kind == Expr::Kind::Unary && expression.left &&
            (expression.text == "++" || expression.text == "--" ||
             expression.text == "post++" || expression.text == "post--")) {
            const auto& subject = unparenthesized(*expression.left);
            if (subject.kind != Expr::Kind::Name) {
                diagnostics_.error(expression.location,
                                   "raw-compatible increment requires a scalar local");
                return;
            }
            const auto found = bindings_.find(name_key(subject));
            if (found == bindings_.end()) {
                diagnostics_.error(subject.location,
                                   "raw-compatible increment refers to an unavailable local");
                return;
            }
            (void)emit_unary((expression.text == "++" ||
                              expression.text == "post++")
                                 ? "$::_inc"
                                 : "$::_dec",
                             *found->second, expression.location);
            return;
        }
        if (expression.kind == Expr::Kind::Call && expression.left &&
            expression.left->kind == Expr::Kind::Name) {
            if (const auto* callee =
                    raw_inline_function(expression.left->text)) {
                const auto& result_type = callee->definition->return_type;
                const bool returns_void =
                    result_type && result_type->kind == Type::Kind::Builtin &&
                    result_type->builtin == BuiltinType::Void;
                const RegisterEntry* discarded = nullptr;
                if (!returns_void) {
                    discarded = acquire_scratch(result_type,
                                                expression.location,
                                                "discarded raw_inline result");
                    if (!discarded) return;
                }
                (void)lower_raw_inline_call(expression, discarded);
                release_scratch(discarded);
                return;
            }
        }
        if (expression.kind != Expr::Kind::Call || !expression.left ||
            expression.left->kind != Expr::Kind::Name) {
            diagnostics_.error(expression.location,
                               "naked expression statements must be target instruction calls");
            return;
        }
        const auto& name = expression.left->text;
        if (const auto op = memory_intrinsic(expression); op != MemoryIntrinsic::None) {
            (void)lower_memory_intrinsic(expression, op, nullptr);
            return;
        }
        if (name == "$::unreachable" && expression.arguments.empty()) {
            block(*current_block_).exit = mir::BlockExitKind::Unreachable;
            current_block_.reset();
            return;
        }
        if (!target_has_instruction(target_, name)) {
            naked_call_error(expression, name,
                "ordinary calls are not permitted in a naked function");
            return;
        }
        const auto* form = select_instruction(name, expression.arguments,
                                              expression.location);
        if (!form) return;
        if (!inline_frames_.empty() &&
            (form->control != InstructionControlEffect::None ||
             form->stack_delta != 0 || form->ordered_stack_delta != 0 ||
             form->ordered_stack_reset)) {
            diagnostics_.error(
                expression.location,
                "raw_inline body cannot perform a raw control transfer or alter machine stack state");
            return;
        }
        mir::Instruction instruction{expression.location, form, {}};
        for (std::size_t index = 0; index < form->operands.size(); ++index) {
            auto operand = lower_operand(*expression.arguments[index], form->operands[index]);
            if (!operand) return;
            instruction.operands.push_back(std::move(*operand));
        }
        if (form->assembly_mask_operand) {
            const auto index = *form->assembly_mask_operand;
            if (index >= instruction.operands.size() ||
                instruction.operands[index].kind != mir::Operand::Kind::Register ||
                instruction.operands[index].reg.storage == "k0") {
                diagnostics_.error(
                    index < expression.arguments.size()
                        ? expression.arguments[index]->location
                        : expression.location,
                    "explicit EVEX writemask must use k1-k7; k0 means no mask");
                return;
            }
        }
        append_instruction(std::move(instruction));
    }

    static const Expr& unparenthesized(const Expr& expression) {
        if (expression.kind == Expr::Kind::Parenthesized && expression.left) {
            return unparenthesized(*expression.left);
        }
        return expression;
    }

    static bool comparison_operator(std::string_view operation) {
        return operation == "==" || operation == "!=" ||
               operation == "<" || operation == "<=" ||
               operation == ">" || operation == ">=";
    }

    static std::string_view swapped_comparison(std::string_view operation) {
        if (operation == "<") return ">";
        if (operation == "<=") return ">=";
        if (operation == ">") return "<";
        if (operation == ">=") return "<=";
        return operation;
    }

    static bool explicitly_unsigned_literal(const Expr& expression) {
        const auto& source = unparenthesized(expression);
        if (source.kind == Expr::Kind::Unary && source.left &&
            (source.text == "+" || source.text == "-")) {
            return explicitly_unsigned_literal(*source.left);
        }
        if (source.kind != Expr::Kind::Integer) return false;
        const std::string_view text(source.text);
        return text.ends_with("u8") || text.ends_with("u16") ||
               text.ends_with("u32") || text.ends_with("u64") ||
               text.ends_with("u128") || text.ends_with("uptr") ||
               text.ends_with('u') || text.ends_with('U');
    }

    static bool evaluate_constant_comparison(std::string_view operation,
                                             std::uint64_t left,
                                             std::uint64_t right,
                                             bool signed_comparison) {
        if (operation == "==") return left == right;
        if (operation == "!=") return left != right;
        if (signed_comparison) {
            const auto signed_left = static_cast<std::int64_t>(left);
            const auto signed_right = static_cast<std::int64_t>(right);
            if (operation == "<") return signed_left < signed_right;
            if (operation == "<=") return signed_left <= signed_right;
            if (operation == ">") return signed_left > signed_right;
            return signed_left >= signed_right;
        }
        if (operation == "<") return left < right;
        if (operation == "<=") return left <= right;
        if (operation == ">") return left > right;
        return left >= right;
    }

    static std::optional<bool> raw_constant_condition(
        const Expr& expression) {
        const auto& source = unparenthesized(expression);
        if (const auto value = integer_literal(source)) return *value != 0;
        if (source.kind == Expr::Kind::Unary && source.left &&
            source.text == "!") {
            const auto value = raw_constant_condition(*source.left);
            return value ? std::optional<bool>{!*value} : std::nullopt;
        }
        if (source.kind == Expr::Kind::Binary && source.left && source.right) {
            if (source.text == "&&") {
                const auto left = raw_constant_condition(*source.left);
                if (left && !*left) return false;
                const auto right = raw_constant_condition(*source.right);
                if (left && right) return *left && *right;
                return std::nullopt;
            }
            if (source.text == "||") {
                const auto left = raw_constant_condition(*source.left);
                if (left && *left) return true;
                const auto right = raw_constant_condition(*source.right);
                if (left && right) return *left || *right;
                return std::nullopt;
            }
            if (comparison_operator(source.text)) {
                const auto left = integer_literal(*source.left);
                const auto right = integer_literal(*source.right);
                if (left && right) {
                    return evaluate_constant_comparison(
                        source.text, *left, *right,
                        !explicitly_unsigned_literal(*source.left) &&
                            !explicitly_unsigned_literal(*source.right));
                }
            }
        }
        if (source.kind == Expr::Kind::Conditional && source.left &&
            source.right && source.third) {
            const auto condition = raw_constant_condition(*source.left);
            if (condition) {
                return raw_constant_condition(
                    *(*condition ? source.right : source.third));
            }
        }
        return std::nullopt;
    }

    bool lower_raw_comparison(const Expr& expression,
                              mir::BlockId true_target,
                              mir::BlockId false_target) {
        const Expr* left = &unparenthesized(*expression.left);
        const Expr* right = &unparenthesized(*expression.right);
        auto operation = std::string_view(expression.text);
        const auto lhs_type = expression_type(*left);
        const auto rhs_type = expression_type(*right);
        auto comparison_type = floating_common_type(lhs_type, rhs_type);
        if (comparison_type) {
            const RegisterEntry* left_register = nullptr;
            const RegisterEntry* left_scratch = nullptr;
            if (left->kind == Expr::Kind::Name && raw_scalar_float_type(lhs_type) &&
                lhs_type->builtin == comparison_type->builtin) {
                const auto found = bindings_.find(name_key(*left));
                if (found != bindings_.end()) left_register = found->second;
            }
            if (!left_register) {
                left_scratch = acquire_scratch(comparison_type, left->location,
                                               "floating comparison value");
                left_register = left_scratch;
                if (!left_register ||
                    !lower_inline_value(*left, *left_register,
                                        comparison_type)) {
                    release_scratch(left_scratch);
                    return false;
                }
            }
            const RegisterEntry* right_register = nullptr;
            const RegisterEntry* right_scratch = nullptr;
            if (right->kind == Expr::Kind::Name && raw_scalar_float_type(rhs_type) &&
                rhs_type->builtin == comparison_type->builtin) {
                const auto found = bindings_.find(name_key(*right));
                if (found != bindings_.end()) right_register = found->second;
            }
            if (!right_register) {
                right_scratch = acquire_scratch(comparison_type,
                                                right->location,
                                                "floating comparison temporary");
                right_register = right_scratch;
                if (!right_register ||
                    !lower_inline_value(*right, *right_register,
                                        comparison_type)) {
                    release_scratch(right_scratch);
                    release_scratch(left_scratch);
                    return false;
                }
            }
            // The relational operators are signaling comparisons.
            const bool quiet = operation == "==" || operation == "!=";
            const auto* compare = binary_register_form(
                quiet ? scalar_float_name(comparison_type, "$::_ucomiss",
                                          "$::_ucomisd")
                      : scalar_float_name(comparison_type, "$::_comiss",
                                          "$::_comisd"),
                *left_register, *right_register);
            if (!compare) {
                diagnostics_.error(expression.location,
                                   "selected target has no spill-free floating comparison form");
                release_scratch(right_scratch);
                release_scratch(left_scratch);
                return false;
            }
            mir::Instruction instruction{expression.location, compare, {}};
            instruction.operands.push_back(
                register_operand(*left_register, left->location));
            instruction.operands.push_back(
                register_operand(*right_register, right->location));
            append_instruction(std::move(instruction));
            release_scratch(right_scratch);
            release_scratch(left_scratch);

            std::string_view branch;
            if (operation == "==") branch = "$::_je";
            else if (operation == "!=") branch = "$::_jne";
            else if (operation == "<") branch = "$::_jb";
            else if (operation == "<=") branch = "$::_jbe";
            else if (operation == ">") branch = "$::_ja";
            else branch = "$::_jae";
            if (operation == "==" || operation == "!=" ||
                operation == "<" || operation == "<=") {
                const auto ordered = new_block(expression.location);
                if (!terminate_condition("$::_jp",
                                         operation == "!=" ? true_target
                                                           : false_target,
                                         ordered, expression.location)) {
                    return false;
                }
                enter_block(ordered);
            }
            return terminate_condition(branch, true_target, false_target,
                                       expression.location);
        }
        const auto left_constant = integer_literal(*left);
        const auto right_constant = integer_literal(*right);
        if (left_constant && right_constant) {
            const bool signed_comparison =
                !explicitly_unsigned_literal(*left) &&
                !explicitly_unsigned_literal(*right);
            return terminate_jump(
                evaluate_constant_comparison(operation, *left_constant,
                                             *right_constant,
                                             signed_comparison)
                    ? true_target
                    : false_target,
                expression.location);
        }
        if (left_constant && !right_constant) {
            std::swap(left, right);
            operation = swapped_comparison(operation);
        }
        const RegisterEntry* left_register = nullptr;
        const RegisterEntry* left_scratch = nullptr;
        TypePtr left_type = expression_type(*left);
        if (left->kind == Expr::Kind::Name) {
            const auto binding = bindings_.find(name_key(*left));
            if (binding != bindings_.end()) left_register = binding->second;
        }
        if (!left_register && !inline_frames_.empty()) {
            left_type = expression_type(*left, expression_type(*right));
            left_scratch = acquire_scratch(left_type, left->location,
                                           "comparison value");
            left_register = left_scratch;
            if (left_register &&
                !lower_inline_value(*left, *left_register, left_type)) {
                release_scratch(left_scratch);
                return false;
            }
        }
        if (!left_register || left_register->register_class != "integer" ||
            left_register->bits > 64) {
            diagnostics_.error(
                left->location,
                "raw condition comparison requires an integer or pointer GPR value");
            release_scratch(left_scratch);
            return false;
        }

        const InstructionEntry* compare = nullptr;
        mir::Operand right_operand;
        const RegisterEntry* right_scratch = nullptr;
        if (const auto immediate = integer_literal(*right)) {
            compare = binary_immediate_form("$::_cmp", *left_register,
                                            *immediate);
            if (compare) {
                right_operand = immediate_operand(
                    *immediate, compare->operands[1].immediate_bits,
                    right->location);
            }
        }
        if (!compare && right->kind == Expr::Kind::Name) {
            const auto binding = bindings_.find(name_key(*right));
            if (binding != bindings_.end()) {
                const auto* view = integer_storage_view(
                    binding->second->storage, left_register->bits);
                if (view) {
                    compare = binary_register_form("$::_cmp", *left_register,
                                                   *view);
                    if (compare) {
                        right_operand = register_operand(*view,
                                                         right->location);
                    }
                }
            }
        }
        if (!compare && !inline_frames_.empty()) {
            if (!left_type) left_type = expression_type(*right);
            right_scratch = acquire_scratch(left_type, right->location,
                                            "comparison temporary");
            if (right_scratch &&
                lower_inline_value(*right, *right_scratch, left_type)) {
                compare = binary_register_form("$::_cmp", *left_register,
                                               *right_scratch);
                if (compare) {
                    right_operand = register_operand(*right_scratch,
                                                     right->location);
                }
            }
        }
        if (!compare) {
            diagnostics_.error(expression.location,
                               "selected target has no spill-free integer comparison form");
            release_scratch(right_scratch);
            release_scratch(left_scratch);
            return false;
        }
        mir::Instruction instruction{expression.location, compare, {}};
        instruction.operands.push_back(
            register_operand(*left_register, left->location));
        instruction.operands.push_back(std::move(right_operand));
        append_instruction(std::move(instruction));

        bool signed_comparison = signed_integer_type(left_type);
        if (right->kind == Expr::Kind::Name) {
            const auto found = binding_signed_.find(name_key(*right));
            signed_comparison = signed_comparison &&
                                found != binding_signed_.end() && found->second;
        } else if (explicitly_unsigned_literal(*right)) {
            signed_comparison = false;
        }

        release_scratch(right_scratch);
        release_scratch(left_scratch);

        std::string_view branch;
        if (operation == "==") branch = "$::_je";
        else if (operation == "!=") branch = "$::_jne";
        else if (operation == "<") branch = signed_comparison ? "$::_jl" : "$::_jb";
        else if (operation == "<=") branch = signed_comparison ? "$::_jle" : "$::_jbe";
        else if (operation == ">") branch = signed_comparison ? "$::_jg" : "$::_ja";
        else branch = signed_comparison ? "$::_jge" : "$::_jae";
        return terminate_condition(branch, true_target, false_target,
                                   expression.location);
    }

    bool lower_raw_condition(const Expr& expression,
                             mir::BlockId true_target,
                             mir::BlockId false_target) {
        if (!current_block_) return false;
        const auto& source = unparenthesized(expression);
        if (const auto constant = raw_constant_condition(source)) {
            return terminate_jump(*constant ? true_target : false_target,
                                  source.location);
        }
        if (source.kind == Expr::Kind::Unary && source.left &&
            source.text == "!") {
            return lower_raw_condition(*source.left, false_target, true_target);
        }
        if (source.kind == Expr::Kind::Assign && source.left) {
            lower_raw_assignment(source);
            return current_block_ &&
                   lower_raw_condition(*source.left, true_target, false_target);
        }
        if (source.kind == Expr::Kind::Binary && source.left && source.right) {
            if (source.text == "&&") {
                const auto right = new_block(source.right->location);
                if (!lower_raw_condition(*source.left, right, false_target)) {
                    return false;
                }
                enter_block(right);
                return lower_raw_condition(*source.right, true_target,
                                           false_target);
            }
            if (source.text == "||") {
                const auto right = new_block(source.right->location);
                if (!lower_raw_condition(*source.left, true_target, right)) {
                    return false;
                }
                enter_block(right);
                return lower_raw_condition(*source.right, true_target,
                                           false_target);
            }
            if (comparison_operator(source.text)) {
                return lower_raw_comparison(source, true_target, false_target);
            }
        }
        if (source.kind == Expr::Kind::Conditional && source.left &&
            source.right && source.third) {
            if (const auto condition = raw_constant_condition(*source.left)) {
                return lower_raw_condition(
                    *(*condition ? source.right : source.third), true_target,
                    false_target);
            }
            const auto yes = new_block(source.right->location);
            const auto no = new_block(source.third->location);
            if (!lower_raw_condition(*source.left, yes, no)) return false;
            enter_block(yes);
            const bool yes_ok = lower_raw_condition(*source.right, true_target,
                                                    false_target);
            enter_block(no);
            const bool no_ok = lower_raw_condition(*source.third, true_target,
                                                   false_target);
            return yes_ok && no_ok;
        }
        const RegisterEntry* condition_register = nullptr;
        const RegisterEntry* condition_scratch = nullptr;
        const auto condition_type = expression_type(source);
        if (source.kind == Expr::Kind::Name) {
            const auto found = bindings_.find(name_key(source));
            if (found != bindings_.end()) condition_register = found->second;
        } else {
            condition_scratch = acquire_scratch(condition_type, source.location,
                                                "condition value");
            condition_register = condition_scratch;
            if (condition_register &&
                !lower_inline_value(source, *condition_register,
                                    condition_type)) {
                release_scratch(condition_scratch);
                return false;
            }
        }
        if (condition_register && raw_scalar_float_type(condition_type)) {
            const auto* zero = acquire_scratch(condition_type,
                                               source.location,
                                               "floating condition zero");
            if (!zero) {
                release_scratch(condition_scratch);
                return false;
            }
            Expr zero_literal;
            zero_literal.kind = Expr::Kind::Floating;
            zero_literal.location = source.location;
            zero_literal.text = condition_type->builtin == BuiltinType::F32
                ? "0.0f32" : "0.0f64";
            const bool compared =
                emit_float_constant(zero_literal, *zero, condition_type) &&
                emit_binary_register(scalar_float_name(condition_type,
                    "$::_ucomiss", "$::_ucomisd"),
                    *condition_register, *zero, source.location);
            release_scratch(zero);
            release_scratch(condition_scratch);
            if (!compared) return false;
            const auto ordered = new_block(source.location);
            if (!terminate_condition("$::_jp", true_target, ordered,
                                     source.location)) {
                return false;
            }
            enter_block(ordered);
            return terminate_condition("$::_jne", true_target, false_target,
                                       source.location);
        }
        if (!condition_register ||
            condition_register->register_class != "integer" ||
            condition_register->bits > 64) {
            diagnostics_.error(
                source.location,
                "raw structured condition requires an integer or pointer GPR value");
            release_scratch(condition_scratch);
            return false;
        }
        const auto* compare = binary_immediate_form("$::_cmp", *condition_register,
                                                    0);
        if (!compare) {
            release_scratch(condition_scratch);
            return false;
        }
        mir::Instruction instruction{source.location, compare, {}};
        instruction.operands.push_back(
            register_operand(*condition_register, source.location));
        instruction.operands.push_back(immediate_operand(
            0, compare->operands[1].immediate_bits, source.location));
        append_instruction(std::move(instruction));
        release_scratch(condition_scratch);
        return terminate_condition("$::_jne", true_target, false_target,
                                   source.location);
    }

    void lower_if(const Statement& statement) {
        if (!statement.condition || !statement.first ||
            !current_block_) return;
        if (const auto condition = raw_constant_condition(*statement.condition)) {
            if (*condition) {
                lower_statement(*statement.first);
            } else if (statement.second) {
                lower_statement(*statement.second);
            }
            return;
        }
        const auto then_block = new_block(statement.first->location);
        const auto else_block = new_block(
            statement.second ? statement.second->location : statement.location);
        const auto merge_block = new_block(statement.location);
        if (!lower_raw_condition(*statement.condition, then_block, else_block)) return;

        enter_block(then_block);
        lower_statement(*statement.first);
        const bool then_reaches = current_block_.has_value();
        if (then_reaches) (void)terminate_jump(merge_block, statement.location);

        enter_block(else_block);
        if (statement.second) lower_statement(*statement.second);
        const bool else_reaches = current_block_.has_value();
        if (else_reaches) (void)terminate_jump(merge_block, statement.location);

        if (then_reaches || else_reaches) enter_block(merge_block);
    }

    static void flatten_switch_body(const Statement& statement,
                                    std::vector<const Statement*>& sequence) {
        if (statement.kind == Statement::Kind::Compound ||
            statement.kind == Statement::Kind::DeclarationList) {
            for (const auto& child : statement.statements) {
                flatten_switch_body(*child, sequence);
            }
            return;
        }
        sequence.push_back(&statement);
        if ((statement.kind == Statement::Kind::Case ||
             statement.kind == Statement::Kind::Default) &&
            statement.first) {
            flatten_switch_body(*statement.first, sequence);
        }
    }

    bool emit_switch_compare(const RegisterEntry& selector,
                             const TypePtr& selector_type,
                             std::uint64_t value, mir::BlockId match,
                             mir::BlockId next, SourceLocation location) {
        const InstructionEntry* compare =
            binary_immediate_form("$::_cmp", selector, value);
        const RegisterEntry* temporary = nullptr;
        mir::Operand right;
        if (compare) {
            right = immediate_operand(value,
                                      compare->operands[1].immediate_bits,
                                      location);
        } else {
            temporary = acquire_scratch(selector_type, location,
                                        "switch case value");
            if (!temporary ||
                !emit_integer_constant(*temporary, value, location)) {
                release_scratch(temporary);
                return false;
            }
            compare = binary_register_form("$::_cmp", selector, *temporary);
            if (!compare) {
                diagnostics_.error(
                    location,
                    "selected target has no spill-free switch comparison form");
                release_scratch(temporary);
                return false;
            }
            right = register_operand(*temporary, location);
        }
        mir::Instruction instruction{location, compare, {}};
        instruction.operands.push_back(register_operand(selector, location));
        instruction.operands.push_back(std::move(right));
        append_instruction(std::move(instruction));
        release_scratch(temporary);
        return terminate_condition("$::_je", match, next, location);
    }

    void lower_switch(const Statement& statement) {
        if (!statement.condition || !statement.first ||
            !current_block_) {
            return;
        }
        std::vector<const Statement*> sequence;
        flatten_switch_body(*statement.first, sequence);
        std::vector<const Statement*> labels;
        const Statement* fallback = nullptr;
        std::unordered_set<std::uint64_t> values;
        for (const auto* item : sequence) {
            if (item->kind == Statement::Kind::Default) {
                if (fallback) {
                    diagnostics_.error(item->location,
                                       "raw-compatible switch has more than one default label");
                }
                fallback = item;
            } else if (item->kind == Statement::Kind::Case) {
                const auto value = item->expression
                    ? integer_literal(*item->expression)
                    : std::nullopt;
                if (!value) {
                    diagnostics_.error(item->location,
                                       "raw-compatible case requires an integer constant");
                    continue;
                }
                if (!values.insert(*value).second) {
                    diagnostics_.error(item->location,
                                       "duplicate raw-compatible case value");
                }
                labels.push_back(item);
            }
        }
        if (fallback) labels.push_back(fallback);

        const auto end = new_block(statement.location);
        auto saved_bindings = bindings_;
        auto saved_types = binding_types_;
        auto saved_signed = binding_signed_;
        auto saved_labels = label_bindings_;
        const auto owned_size = inline_frames_.empty()
            ? std::size_t{0}
            : inline_frames_.back().owned.size();
        const auto restore_scope = [&] {
            if (!inline_frames_.empty()) {
                while (inline_frames_.back().owned.size() > owned_size) {
                    release_scratch(inline_frames_.back().owned.back());
                    inline_frames_.back().owned.pop_back();
                }
            }
            bindings_ = std::move(saved_bindings);
            binding_types_ = std::move(saved_types);
            binding_signed_ = std::move(saved_signed);
            label_bindings_ = std::move(saved_labels);
        };

        if (const auto selector = integer_literal(*statement.condition)) {
            const Statement* selected = fallback;
            for (const auto* label : labels) {
                if (label->kind == Statement::Kind::Case && label->expression &&
                    integer_literal(*label->expression) == selector) {
                    selected = label;
                    break;
                }
            }
            if (!selected) {
                restore_scope();
                return;
            }
            bool active = false;
            break_targets_.push_back(end);
            for (const auto* item : sequence) {
                if (item == selected) active = true;
                if (!active || item->kind == Statement::Kind::Case ||
                    item->kind == Statement::Kind::Default ||
                    !current_block_) {
                    continue;
                }
                lower_statement(*item);
            }
            break_targets_.pop_back();
            if (current_block_) (void)terminate_jump(end, statement.location);
            restore_scope();
            enter_block(end);
            return;
        }

        TypePtr selector_type = expression_type(*statement.condition);
        const RegisterEntry* selector_register = nullptr;
        const RegisterEntry* selector_scratch = nullptr;
        const auto& selector_expression =
            unparenthesized(*statement.condition);
        if (selector_expression.kind == Expr::Kind::Name) {
            const auto found = bindings_.find(name_key(selector_expression));
            if (found != bindings_.end()) selector_register = found->second;
        }
        if (!selector_register) {
            selector_scratch = acquire_scratch(
                selector_type, statement.condition->location,
                "switch selector");
            selector_register = selector_scratch;
            if (!selector_register ||
                !lower_inline_value(*statement.condition, *selector_register,
                                    selector_type)) {
                release_scratch(selector_scratch);
                restore_scope();
                return;
            }
        }
        if (!selector_type) {
            selector_type = expression_type(selector_expression);
        }

        std::unordered_map<const Statement*, mir::BlockId> blocks;
        for (const auto* label : labels) {
            blocks.emplace(label, new_block(label->location));
        }
        std::vector<const Statement*> cases;
        for (const auto* label : labels) {
            if (label->kind == Statement::Kind::Case) cases.push_back(label);
        }
        for (std::size_t index = 0; index < cases.size(); ++index) {
            const auto next = new_block(cases[index]->location);
            const auto value = integer_literal(*cases[index]->expression);
            if (!value || !emit_switch_compare(
                              *selector_register, selector_type, *value,
                              blocks.at(cases[index]), next,
                              cases[index]->location)) {
                release_scratch(selector_scratch);
                restore_scope();
                return;
            }
            enter_block(next);
        }
        (void)terminate_jump(fallback ? blocks.at(fallback) : end,
                             statement.location);
        release_scratch(selector_scratch);

        bool saw_label = false;
        break_targets_.push_back(end);
        for (const auto* item : sequence) {
            if (item->kind == Statement::Kind::Case ||
                item->kind == Statement::Kind::Default) {
                saw_label = true;
                if (current_block_) {
                    (void)terminate_jump(blocks.at(item), item->location);
                }
                enter_block(blocks.at(item));
                continue;
            }
            if (saw_label && current_block_) lower_statement(*item);
        }
        break_targets_.pop_back();
        if (current_block_) (void)terminate_jump(end, statement.location);
        restore_scope();
        enter_block(end);
    }

    void lower_while(const Statement& statement) {
        if (!statement.condition || !statement.first ||
            !current_block_) return;
        if (const auto condition = raw_constant_condition(*statement.condition);
            condition && !*condition) {
            return;
        }
        const auto test = new_block(statement.condition->location);
        const auto body = new_block(statement.first->location);
        const auto end = new_block(statement.location);
        (void)terminate_jump(test, statement.location);
        enter_block(test);
        if (!lower_raw_condition(*statement.condition, body, end)) return;
        enter_block(body);
        loops_.push_back({end, test});
        break_targets_.push_back(end);
        lower_statement(*statement.first);
        break_targets_.pop_back();
        loops_.pop_back();
        if (current_block_) (void)terminate_jump(test, statement.location);
        enter_block(end);
    }

    void lower_do_while(const Statement& statement) {
        if (!statement.condition || !statement.first ||
            !current_block_) return;
        const auto body = new_block(statement.first->location);
        const auto test = new_block(statement.condition->location);
        const auto end = new_block(statement.location);
        (void)terminate_jump(body, statement.location);
        enter_block(body);
        loops_.push_back({end, test});
        break_targets_.push_back(end);
        lower_statement(*statement.first);
        break_targets_.pop_back();
        loops_.pop_back();
        if (current_block_) (void)terminate_jump(test, statement.location);
        enter_block(test);
        if (!lower_raw_condition(*statement.condition, body, end)) return;
        enter_block(end);
    }

    void lower_for(const Statement& statement) {
        if (!statement.first || !statement.second ||
            !current_block_) return;
        lower_statement(*statement.first);
        if (!current_block_) return;
        if (statement.condition) {
            if (const auto condition =
                    raw_constant_condition(*statement.condition);
                condition && !*condition) {
                return;
            }
        }
        const auto test = new_block(statement.location);
        const auto body = new_block(statement.second->location);
        const auto increment = new_block(statement.location);
        const auto end = new_block(statement.location);
        (void)terminate_jump(test, statement.location);
        enter_block(test);
        if (statement.condition) {
            if (!lower_raw_condition(*statement.condition, body, end)) return;
        } else {
            (void)terminate_jump(body, statement.location);
        }
        enter_block(body);
        loops_.push_back({end, increment});
        break_targets_.push_back(end);
        lower_statement(*statement.second);
        break_targets_.pop_back();
        loops_.pop_back();
        if (current_block_) (void)terminate_jump(increment, statement.location);
        enter_block(increment);
        for (const auto& expression : statement.increments) lower_expression_statement(*expression);
        if (current_block_) (void)terminate_jump(test, statement.location);
        enter_block(end);
    }

    void lower_raw_assignment(const Expr& expression) {
        (void)lower_inline_assignment(expression, nullptr);
    }

    struct LoopContext {
        mir::BlockId break_target;
        mir::BlockId continue_target;
    };

    struct InlineFrame {
        const hir::Function* function{};
        const RegisterEntry* result{};
        TypePtr result_type;
        mir::BlockId return_target;
        std::vector<const RegisterEntry*> owned;
        NameSet readonly_names;
        std::size_t loop_base{};
        std::size_t break_base{};
        bool saw_return{};
        SourceLocation call;
    };

    struct RawState {
        int stack_depth{};
        unsigned ordered_depth{};
        std::unordered_set<std::string> defined_resources;
    };

    static bool tracked_resource(std::string_view resource) {
        return resource != "rsp" && resource != "memory";
    }

    void verify_cfg(const hir::Function& function) {
        for (auto& candidate : current_.blocks) {
            candidate.predecessors.clear();
            candidate.reachable = false;
        }
        for (const auto& candidate : current_.blocks) {
            for (const auto successor : candidate.successors) {
                auto& predecessors = block(successor).predecessors;
                if (std::find(predecessors.begin(), predecessors.end(), candidate.id) ==
                    predecessors.end()) predecessors.push_back(candidate.id);
            }
        }

        std::vector<std::optional<RawState>> entries(current_.blocks.size());
        std::vector<bool> queued(current_.blocks.size());
        std::vector<bool> depth_mismatch(current_.blocks.size());
        std::vector<bool> ordered_depth_mismatch(current_.blocks.size());
        std::deque<mir::BlockId> worklist;
        RawState entry_state;
        // A hard-bound raw register object denotes the physical state visible
        // at function entry even when it has no initializer.  This is what
        // permits explicit-state instructions such as CPUID to name their
        // architectural inputs without inventing an assignment.  Flags and
        // other non-register resources remain undefined until produced.
        for (const auto& [name, binding] : bindings_) {
            (void)name;
            if (binding->register_class == "x87") continue;
            entry_state.defined_resources.insert(
                std::string(binding->storage));
        }
        entry_state.ordered_depth = entry_ordered_depth_;
        for (const auto& candidate : current_.blocks) {
            if (candidate.source_label_id && hir_.labels.at(candidate.source_label_id->value).is_global) {
                entries[candidate.id.value] = entry_state;
                worklist.push_back(candidate.id);
                queued[candidate.id.value] = true;
            }
        }
        entries[current_.entry.value] = std::move(entry_state);
        worklist.push_back(current_.entry);
        queued[current_.entry.value] = true;
        std::unordered_set<std::string> undefined_resource_diagnostics;

        while (!worklist.empty()) {
            const auto id = worklist.front();
            worklist.pop_front();
            queued[id.value] = false;
            auto state = *entries[id.value];
            auto& candidate = block(id);
            candidate.reachable = true;
            for (const auto& instruction : candidate.instructions) {
                const auto diagnose_undefined = [&](std::string_view resource,
                                                    SourceLocation location) {
                    if (!tracked_resource(resource) ||
                        state.defined_resources.contains(
                            std::string(resource))) {
                        return;
                    }
                    const auto key = std::to_string(location.offset) + ':' +
                                     std::string(resource);
                    if (undefined_resource_diagnostics.insert(key).second) {
                        diagnostics_.error(
                            location,
                            "raw instruction reads undefined machine resource '" +
                                std::string(resource) + "'");
                    }
                };
                for (std::size_t operand_index = 0;
                     operand_index < instruction.operands.size();
                     ++operand_index) {
                    const auto& operand = instruction.operands[operand_index];
                    if (operand.kind != mir::Operand::Kind::Register) continue;
                    const auto position = x87_position(operand.reg.storage);
                    if (position && *position >= state.ordered_depth) {
                        diagnostics_.error(
                            operand.location,
                            "raw x87 operand st" + std::to_string(*position) +
                                " is above the current dense stack depth " +
                                std::to_string(state.ordered_depth));
                    }
                    if (!position &&
                        operand_index < instruction.form->operands.size()) {
                        const auto role =
                            instruction.form->operands[operand_index].role;
                        if (role == InstructionOperandRole::Input ||
                            role == InstructionOperandRole::InOut) {
                            diagnose_undefined(operand.reg.storage,
                                               operand.location);
                        }
                    }
                }
                for (const auto& operand : instruction.operands) {
                    if (operand.kind != mir::Operand::Kind::Memory ||
                        operand.memory.object) {
                        continue;
                    }
                    diagnose_undefined(operand.memory.base.storage,
                                       operand.location);
                    if (operand.memory.index) {
                        diagnose_undefined(operand.memory.index->storage,
                                           operand.location);
                    }
                }
                for (const auto resource : instruction.form->implicit_reads) {
                    if (const auto position = x87_position(resource)) {
                        if (*position >= state.ordered_depth) {
                            diagnostics_.error(
                                instruction.location,
                                "raw x87 instruction reads st" +
                                    std::to_string(*position) +
                                    " above the current dense stack depth " +
                                    std::to_string(state.ordered_depth));
                        }
                        continue;
                    }
                    diagnose_undefined(resource, instruction.location);
                }
                state.stack_depth -= instruction.form->stack_delta;
                current_.stack_depth = std::max(
                    current_.stack_depth,
                    static_cast<std::uint64_t>(std::max(state.stack_depth, 0)));
                if (state.stack_depth < 0) {
                    diagnostics_.error(instruction.location,
                                       "raw stack instruction reads above the entry stack baseline");
                    state.stack_depth = 0;
                }
                const auto next_ordered_depth = instruction.form->ordered_stack_reset
                    ? 0
                    : static_cast<int>(state.ordered_depth) +
                          instruction.form->ordered_stack_delta;
                if (next_ordered_depth < 0) {
                    diagnostics_.error(
                        instruction.location,
                        "raw x87 instruction pops above the empty stack baseline");
                    state.ordered_depth = 0;
                } else if (next_ordered_depth > 8) {
                    diagnostics_.error(instruction.location,
                                       "raw x87 instruction overflows the eight-entry stack");
                    state.ordered_depth = 8;
                } else {
                    state.ordered_depth =
                        static_cast<unsigned>(next_ordered_depth);
                }
                for (const auto resource : instruction.form->implicit_writes) {
                    if (!x87_position(resource) && tracked_resource(resource)) {
                        state.defined_resources.insert(std::string(resource));
                    }
                }
                for (std::size_t operand_index = 0;
                     operand_index < instruction.operands.size() &&
                     operand_index < instruction.form->operands.size();
                     ++operand_index) {
                    const auto& operand = instruction.operands[operand_index];
                    const auto role =
                        instruction.form->operands[operand_index].role;
                    if (operand.kind == mir::Operand::Kind::Register &&
                        !x87_position(operand.reg.storage) &&
                        (role == InstructionOperandRole::Output ||
                         role == InstructionOperandRole::InOut)) {
                        state.defined_resources.insert(operand.reg.storage);
                    }
                }
                if (!instruction.operands.empty() &&
                    (instruction.operands.front().label.external || instruction.operands.front().label.function)) {
                    if (state.stack_depth != 0)
                        diagnostics_.error(instruction.location,
                            "restore the entry stack depth before a cross-function goto (" +
                            std::to_string(state.stack_depth) + " bytes still pushed)");
                    else if (state.ordered_depth != entry_ordered_depth_)
                        diagnostics_.error(instruction.location,
                            "restore the entry x87 stack depth before a cross-function goto");
                }
                if (instruction.form->control == InstructionControlEffect::RawReturn &&
                    state.stack_depth != 0) {
                    diagnostics_.error(instruction.location,
                                       "raw stack depth is " +
                                           std::to_string(state.stack_depth) +
                                           " bytes at $::_ret; expected 0");
                }
                if (instruction.form->control == InstructionControlEffect::RawReturn &&
                    state.ordered_depth != return_ordered_depth_) {
                    diagnostics_.error(
                        instruction.location,
                        "raw x87 stack depth is " +
                            std::to_string(state.ordered_depth) +
                            " at $::_ret; interface requires " +
                            std::to_string(return_ordered_depth_));
                }
            }
            if (candidate.exit == mir::BlockExitKind::None) {
                diagnostics_.error(candidate.location.valid() ? candidate.location
                                                              : function.location,
                                   "reachable end of naked function requires an explicit target control transfer");
            }
            for (const auto successor : candidate.successors) {
                auto& incoming = entries[successor.value];
                bool changed = false;
                if (!incoming) {
                    incoming = state;
                    changed = true;
                } else {
                    if (incoming->stack_depth != state.stack_depth &&
                        !depth_mismatch[successor.value]) {
                        const auto& target_block = block(successor);
                        diagnostics_.error(
                            target_block.location.valid() ? target_block.location
                                                          : function.location,
                            "inconsistent raw stack depth at " +
                                (target_block.source_label.empty()
                                     ? std::string("control-flow join")
                                     : "label '" + target_block.source_label + "'") +
                                ": " + std::to_string(incoming->stack_depth) +
                                " bytes versus " + std::to_string(state.stack_depth) +
                                " bytes");
                        depth_mismatch[successor.value] = true;
                    }
                    if (incoming->ordered_depth != state.ordered_depth &&
                        !ordered_depth_mismatch[successor.value]) {
                        const auto& target_block = block(successor);
                        diagnostics_.error(
                            target_block.location.valid() ? target_block.location
                                                          : function.location,
                            "inconsistent raw x87 stack depth at " +
                                (target_block.source_label.empty()
                                     ? std::string("control-flow join")
                                     : "label '" + target_block.source_label + "'") +
                                ": " + std::to_string(incoming->ordered_depth) +
                                " entries versus " +
                                std::to_string(state.ordered_depth) + " entries");
                        ordered_depth_mismatch[successor.value] = true;
                    }
                    for (auto resource = incoming->defined_resources.begin();
                         resource != incoming->defined_resources.end();) {
                        if (!state.defined_resources.contains(*resource)) {
                            resource = incoming->defined_resources.erase(resource);
                            changed = true;
                        } else {
                            ++resource;
                        }
                    }
                }
                if (changed && !queued[successor.value]) {
                    worklist.push_back(successor);
                    queued[successor.value] = true;
                }
            }
        }
    }

    const hir::Module& hir_;
    const Subtarget& subtarget_;
    const TargetInfo& target_;
    Diagnostics& diagnostics_;
    mir::RawModule module_;
    mir::RawFunction current_;
    const RawPlacement& place_;
    NakedInterface incoming_;
    const hir::Function* current_function_{};
    std::optional<mir::BlockId> current_block_;
    NameMap<const RegisterEntry*> bindings_;
    NameMap<TypePtr> binding_types_;
    NameMap<bool> binding_signed_;
    NameSet label_bindings_;
    std::vector<std::string> raw_inline_scratch_;
    std::unordered_set<std::string> scratch_in_use_;
    std::unordered_set<std::string> protected_storages_;
    std::vector<InlineFrame> inline_frames_;
    std::vector<std::uint32_t> inline_call_stack_;
    std::unordered_map<std::uint32_t, mir::BlockId> label_blocks_;
    std::unordered_set<std::uint32_t> laid_out_;
    std::vector<LoopContext> loops_;
    std::vector<mir::BlockId> break_targets_;
    std::set<std::pair<std::uint32_t, std::uint64_t>> patch_sinks_;
    struct PatchCell {
        BuiltinType type;
        mir::ImmediateOperand cell;
    };
    std::unordered_map<std::uint32_t, std::unordered_map<TokenIdentity, PatchCell, TokenIdentityHash>> current_patch_origins_;
    std::uint32_t next_patch_id_{};
    unsigned entry_ordered_depth_{};
    unsigned return_ordered_depth_{};
};

bool safe_assembly_text(std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](unsigned char ch) {
        return ch >= 0x20 && ch != 0x7f && ch != '"' && ch != '\\';
    });
}

class RawAssemblyEmitter {
public:
    RawAssemblyEmitter(const mir::RawModule& module,
                       const mir::ManagedModule& managed_module,
                       const hir::Module& hir_module,
                       const Subtarget& subtarget,
                       const CompilerOptions& options,
                       Diagnostics& diagnostics,
                       native::DebugInfo* debug)
        : module_(module), managed_(managed_module), hir_(hir_module), target_(subtarget.target()),
          options_(options), diagnostics_(diagnostics),
          format_(subtarget.object_format()),
          preferred_alignment_(subtarget.function_alignment()),
          debug_(debug && debug->active() ? debug : nullptr) {}

    mir::AssemblyBundle run() {
        const auto managed_patch = first_managed_patch();
        if (format_ == ObjectFormat::Unsupported &&
            (!module_.functions.empty() || managed_patch)) {
            diagnostics_.error(!module_.functions.empty()
                                   ? module_.functions.front().location
                                   : managed_patch->location,
                               "raw x86-64 emission is not implemented for this object format");
            return bundle_;
        }
        check_patch_owners();
        bundle_.object_definitions = module_.object_definitions;
        for (const auto& function : module_.functions) {
            emit_function(function);
            // The call's return address precedes the body's own stack.
            bundle_.functions.push_back(
                {function.source, output_.str(), {8U + function.stack_depth, false}});
            bundle_.module_assembly += bundle_.functions.back().text;
            output_.str({});
        }
        collect_managed_patch_sinks();
        for (const auto& patch : patches_) {
            bundle_.patch_relocations.push_back(
                {patch.sink, patch.end_label, patch.field_bytes});
        }
        bundle_.definitions = module_.definitions;
        return std::move(bundle_);
    }

private:
    std::string block_symbol(const mir::RawFunction& function, mir::BlockId block) const {
        return assembly_local_prefix(format_) + "cross." + hir::label_stem(hir_.function(function.source)) +
               '.' + std::to_string(block.value);
    }

    static bool function_has_patch(const mir::RawFunction& function) {
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                for (const auto& operand : instruction.operands) {
                    if (operand.kind == mir::Operand::Kind::Immediate &&
                        operand.immediate.patch) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    void check_patch_owners() {
        std::unordered_map<std::uint32_t, std::unordered_map<TokenIdentity, hir::FunctionId, TokenIdentityHash>> owners;
        const auto record = [&](hir::FunctionId lexical, SourceLocation expression, hir::FunctionId owner) {
            const auto [first, inserted] = owners[lexical.value].emplace(token_origin(expression).identity, owner);
            if (!inserted && first->second != owner) {
                diagnostics_.error(expression, "required inlining emits this $::patch in more than one function; "
                                               "a sinkless patch must have exactly one emitted identity");
                for (const auto id : {first->second, owner})
                    diagnostics_.note(hir_.function(id).location, "patch emitted in '" + hir_.function(id).source_name + "'");
            }
        };
        for (const auto& function : module_.functions)
            for (const auto& origin : function.patch_origins)
                record(origin.lexical_function, origin.expression, function.source);
        if (owners.empty()) return;
        for (const auto& function : managed_.functions) {
            for (const auto& value : function.values) {
                if (value.kind != mir::ValueKind::PatchValue) continue;
                const auto lexical = value.inline_site ? function.inline_sites[value.inline_site->value].callee : function.source;
                if (owners.contains(lexical.value)) record(lexical, value.location, function.source);
            }
        }
    }

    const mir::ManagedValue* first_managed_patch() const {
        for (const auto& function : managed_.functions) {
            for (const auto& value : function.values) {
                if (value.kind == mir::ValueKind::PatchValue) return &value;
            }
        }
        return nullptr;
    }

    static unsigned managed_patch_bits(const hir::Type& type) {
        if (type.kind != hir::Type::Kind::Builtin) return 0;
        switch (type.builtin) {
        case BuiltinType::Bool:
        case BuiltinType::I8:
        case BuiltinType::U8: return 8;
        case BuiltinType::I16:
        case BuiltinType::U16: return 16;
        case BuiltinType::I32:
        case BuiltinType::U32: return 32;
        case BuiltinType::I64:
        case BuiltinType::U64:
        case BuiltinType::Iptr:
        case BuiltinType::Uptr: return 64;
        default: return 0;
        }
    }

    void collect_managed_patch_sinks() {
        std::unordered_set<std::uint32_t> collected;
        for (const auto& function : managed_.functions) {
            for (const auto& value : function.values) {
                if (value.kind != mir::ValueKind::PatchValue ||
                    !value.rare->patch_sink || !collected.insert(value.rare->patch_id).second) {
                    continue;
                }
                const auto& object = hir_.object(value.rare->patch_sink->object);
                bundle_.object_definitions.insert(object.id.value);
                if (std::ranges::any_of(
                        patches_, [&](const PatchEmission& patch) {
                            return patch.sink == *value.rare->patch_sink;
                        })) {
                    diagnostics_.error(
                        value.location,
                        "$::patch address sink is used by more than one site");
                    continue;
                }
                const auto bits = managed_patch_bits(hir_.type(value.type));
                if (bits == 0) {
                    diagnostics_.error(
                        value.location,
                        "managed $::patch value has no contiguous x86-64 field");
                    continue;
                }
                patches_.push_back(
                    {assembly_local_prefix(format_) + "cross.patch.value." +
                         std::to_string(value.rare->patch_id) + ".end",
                     bits / 8, *value.rare->patch_sink});
            }
        }
    }

    void emit_function(const mir::RawFunction& function) {
        const auto& entity = hir_.function(function.source);
        if (!safe_assembly_text(function.symbol) ||
            (function.section && !safe_assembly_text(*function.section))) {
            diagnostics_.error(function.location,
                               "raw symbol or section name cannot be represented by the selected assembler");
            return;
        }
        const auto symbol = assembly_symbol(format_, function.symbol);
        const auto patch_function = function_has_patch(function);
        const auto split_function = options_.function_sections ||
                                    entity.retain || entity.mergeable ||
                                    entity.temperature !=
                                        hir::FunctionTemperature::Normal;
        const auto section_prefix = [&]() -> std::string {
            if (format_ == ObjectFormat::Coff) {
                if (entity.temperature == hir::FunctionTemperature::Hot)
                    return ".text$hot.";
                if (entity.temperature == hir::FunctionTemperature::Cold)
                    return ".text$cold.";
                return ".text$";
            }
            if (entity.temperature == hir::FunctionTemperature::Hot)
                return ".text.hot.";
            if (entity.temperature == hir::FunctionTemperature::Cold)
                return ".text.unlikely.";
            return ".text.";
        };
        const auto section = function.section
            ? *function.section
            : patch_function
                  ? std::string(format_ == ObjectFormat::Coff
                                    ? ".text$cross.patch."
                                    : ".text.cross.patch.") +
                        function.symbol
            : split_function
                  ? section_prefix() + function.symbol
                  : std::string(".text");
        std::string section_error;
        const auto directive = assembly_section_directive(
            format_, {section, AssemblySectionKind::Code,
                      function.section.has_value(),
                      entity.retain || hir_.retained_code_sections.contains(section),
                      entity.mergeable ? std::string_view(symbol)
                                       : std::string_view{}},
            section_error, options_.section_group);
        if (!directive) {
            diagnostics_.error(function.location, section_error);
            return;
        }
        output_ << *directive << '\n';
        unsigned alignment_power = 4;
        if (options_.function_alignment != 0) {
            alignment_power = 0;
            for (auto alignment = options_.function_alignment;
                 alignment > 1; alignment >>= 1U) {
                ++alignment_power;
            }
        } else if (options_.optimize_for == OptimizationGoal::MinimumSize ||
                   options_.optimize_for == OptimizationGoal::Size) {
            alignment_power = 0;
        } else if (const auto preferred = preferred_alignment_) {
            // The -mtune CPU's alignment for speed.
            alignment_power =
                static_cast<unsigned>(std::countr_zero(*preferred));
        }
        alignment_power = std::max(
            alignment_power,
            static_cast<unsigned>(std::countr_zero(function.minimum_alignment)));
        output_ << ".p2align " << alignment_power << "\n";
        std::string symbol_error;
        const auto symbol_directives = assembly_symbol_directives(
            format_, {symbol, function.linkage == Linkage::Global, true,
                      entity.weak, assembly_visibility(entity.visibility),
                      entity.mergeable},
            symbol_error);
        if (!symbol_directives) {
            diagnostics_.error(function.location, symbol_error);
            return;
        }
        if (!symbol_directives->empty()) {
            output_ << *symbol_directives << '\n';
        }
        if (format_ == ObjectFormat::Elf) {
            output_ << ".type " << symbol << ",@function\n";
        } else if (format_ == ObjectFormat::Coff) {
            output_ << ".def " << symbol << "; .scl "
                    << (function.linkage == Linkage::Global ? "2" : "3")
                    << "; .type 32; .endef\n";
        }
        output_ << symbol << ":\n";
        if (debug_) debug_->begin_function(function.source);
        for (std::size_t layout_index = 0;
             layout_index < function.layout.size(); ++layout_index) {
            const auto id = function.layout[layout_index];
            if (id != function.entry) output_ << block_symbol(function, id) << ":\n";
            const auto& candidate = function.blocks[id.value];
            if (candidate.source_label_id) {
                const auto& label = hir_.labels.at(candidate.source_label_id->value);
                output_ << hir::local_label_symbol(hir_, label, assembly_local_prefix(format_)) << ":\n";
                if (label.is_global) {
                    const auto label_symbol =
                        assembly_symbol(format_, label.link_symbol);
                    output_ << ".globl " << label_symbol << "\n";
                    if (format_ == ObjectFormat::MachO) {
                        output_ << ".alt_entry " << label_symbol << '\n';
                    } else if (format_ == ObjectFormat::Elf) {
                        output_ << ".type " << label_symbol << ",@function\n";
                    } else if (format_ == ObjectFormat::Coff) {
                        output_ << ".def " << label_symbol
                                << "; .scl 2; .type 32; .endef\n";
                    }
                    output_ << label_symbol << ":\n";
                }
            }
            for (const auto& instruction : candidate.instructions) {
                emit_instruction(function, instruction);
            }
            if (!candidate.instructions.empty() &&
                candidate.instructions.back().form->control ==
                    InstructionControlEffect::ConditionalBranch &&
                candidate.successors.size() == 2) {
                const auto false_target = candidate.successors[1];
                const auto next = layout_index + 1 < function.layout.size()
                                      ? std::optional<mir::BlockId>(
                                            function.layout[layout_index + 1])
                                      : std::nullopt;
                if (!next || *next != false_target) {
                    output_ << "\tjmp\t"
                            << block_symbol(function, false_target) << '\n';
                }
            }
        }
        native::finish_function_code(
            std::any_of(function.blocks.begin(), function.blocks.end(),
                        [](const auto& block) { return !block.instructions.empty(); }),
            [&](const auto&) {
                mir::Instruction trap;
                trap.location = function.location;
                trap.form = find_instruction(target_, "$::_ud2");
                emit_instruction(function, trap);
            });
        if (debug_) output_ << debug_->end_function(function.source, symbol, false) << ":\n";
        if (format_ == ObjectFormat::Elf) {
            output_ << ".size " << symbol << ", .-" << symbol << "\n";
        } else if (options_.print_inlining || options_.measure_inline_sizes) {
            output_ << assembly_local_prefix(format_) << "cross.inline.end."
                    << hir::label_stem(entity) << ":\n";
        }
        if (entity.retain && format_ == ObjectFormat::Coff &&
            entity.linkage == Linkage::Global) {
            output_ << ".section .drectve\n.ascii \" -include:"
                    << entity.link_symbol << "\"\n";
        } else if (entity.retain && format_ == ObjectFormat::MachO) {
            output_ << ".no_dead_strip " << symbol << '\n';
        }
    }

    // A static-duration object's memory: its fixed address, or its symbol
    // relative to the instruction pointer, which the small and kernel code
    // models reach and which a symbol needing a GOT entry cannot use.
    std::string object_memory(hir::ObjectId id, std::int64_t displacement,
                              SourceLocation location) {
        const auto& object = hir_.object(id);
        if (object.fixed_address) {
            const auto address = static_cast<std::int64_t>(
                *object.fixed_address + static_cast<std::uint64_t>(displacement));
            if (address < std::numeric_limits<std::int32_t>::min() ||
                address > std::numeric_limits<std::int32_t>::max()) {
                diagnostics_.error(location,
                                   "raw code reaches fixed-address object '" +
                                       object.source_name +
                                       "' only through a 32-bit absolute address");
            }
            return std::to_string(address);
        }
        const bool preemptible =
            options_.position_independent &&
            object.linkage != Linkage::Static &&
            !options_.direct_external_data &&
            (format_ == ObjectFormat::Elf || format_ == ObjectFormat::MachO) &&
            (!object.definition ||
             (object.linkage == Linkage::Global && !options_.pie &&
              options_.semantic_interposition));
        if (options_.code_model == CodeModel::Medium ||
            options_.code_model == CodeModel::Large) {
            diagnostics_.error(location,
                               "raw code addresses object '" + object.source_name +
                                   "' relative to the instruction pointer, which "
                                   "needs the small or kernel code model");
        } else if (preemptible) {
            diagnostics_.error(location,
                               "raw code cannot address preemptible object '" +
                                   object.source_name + "' without a GOT entry");
        }
        auto text = assembly_symbol(format_, object.link_symbol);
        if (displacement > 0) text += '+';
        if (displacement != 0) text += std::to_string(displacement);
        return text + "(%rip)";
    }

    void emit_instruction(const mir::RawFunction& function,
                           const mir::Instruction& instruction) {
        if (debug_) debug_->row(output_, instruction.location);
        for (const auto& operand : instruction.operands) {
            const auto& cell = operand.immediate;
            if (!cell.patch || emitted_patch_cells_.insert(cell.patch_id).second) continue;
            // A copied materializer reads the original move's immediate field.
            output_ << "\tmov" << (cell.bits == 64 ? "q" : cell.bits == 32 ? "l" : cell.bits == 16 ? "w" : "b")
                    << "\t" << patch_label(cell.patch_id) << '-' << cell.bits / 8 << "(%rip), %"
                    << instruction.operands.front().reg.name << '\n';
            return;
        }
        output_ << '\t' << instruction.form->assembly_mnemonic;
        if (!instruction.operands.empty() ||
            !instruction.form->assembly_operand_prefix.empty()) {
            output_ << '\t';
        }
        const auto operand = [&](std::size_t index) {
            const auto& value = instruction.operands[index];
            if (value.kind == mir::Operand::Kind::Register) {
                const auto prefix =
                    index < instruction.form->operands.size() &&
                            instruction.form->operands[index].assembly_indirect
                        ? "*%"
                        : "%";
                if (const auto position = x87_position(value.reg.storage)) {
                    return *position == 0
                               ? std::string("%st")
                               : "%st(" + std::to_string(*position) + ')';
                }
                return std::string(prefix) + value.reg.name;
            }
            if (value.kind == mir::Operand::Kind::Memory) {
                const auto displacement = value.memory.displacement == 0
                                              ? std::string{}
                                              : std::to_string(
                                                    value.memory.displacement);
                auto address = value.memory.object
                    ? object_memory(*value.memory.object,
                                    value.memory.displacement, value.location)
                    : displacement + "(%" + value.memory.base.name;
                if (value.memory.index) {
                    address += ",%" + value.memory.index->name + ',' +
                               std::to_string(value.memory.scale);
                }
                if (!value.memory.object) address += ')';
                if (instruction.form->assembly_broadcast_operand == index) {
                    address += "{1to" + std::to_string(
                        instruction.form->assembly_broadcast_count) + '}';
                }
                return address;
            }
            if (value.kind == mir::Operand::Kind::Label) {
                if (value.label.function)
                    return assembly_symbol(format_, hir_.function(*value.label.function).link_symbol);
                if (value.label.external)
                    return assembly_symbol(format_, hir_.labels.at(value.label.external->value).link_symbol);
                return block_symbol(function, value.label.target);
            }
            if (value.immediate.address) {
                const auto& address = *value.immediate.address;
                auto symbol = address.object ? assembly_symbol(format_, hir_.object(*address.object).link_symbol) :
                    address.function ? assembly_symbol(format_, hir_.function(*address.function).link_symbol) :
                    hir_.labels.at(address.label->value).is_global ?
                        assembly_symbol(format_, hir_.labels.at(address.label->value).link_symbol) :
                        hir::local_label_symbol(hir_, hir_.labels.at(address.label->value), assembly_local_prefix(format_));
                if (address.addend) symbol += (address.addend > 0 ? "+" : "") + std::to_string(address.addend);
                return "$" + symbol;
            }
            if (index < instruction.form->operands.size()) {
                const auto& specification = instruction.form->operands[index];
                if (specification.immediate_signed &&
                    static_cast<std::int64_t>(value.immediate.value) < 0) {
                    return "$" + std::to_string(
                        static_cast<std::int64_t>(value.immediate.value));
                }
            }
            return "$" + std::to_string(value.immediate.value);
        };
        // Registry forms use semantic destination-first order.  GNU/LLVM
        // x86 AT&T syntax prints sources before destinations, so reverse the
        // complete list instead of special-casing one- and two-operand forms.
        // This also permits future VEX/EVEX forms with three or more operands.
        bool emitted_operand = false;
        auto rounding = instruction.form->assembly_operand_prefix;
        for (std::size_t index = instruction.operands.size(); index-- > 0;) {
            if (instruction.form->assembly_mask_operand == index) continue;
            if (emitted_operand) output_ << ", ";
            if (!rounding.empty()) {
                const auto& value = instruction.operands[index];
                const auto* reg = value.kind == mir::Operand::Kind::Register ? find_register(target_, value.reg.name) : nullptr;
                if (index == 0 || (value.kind != mir::Operand::Kind::Immediate && !(reg && reg->register_class == "integer"))) {
                    output_ << rounding << ", ";
                    rounding = {};
                }
            }
            output_ << operand(index);
            emitted_operand = true;
        }
        if (instruction.form->assembly_mask_operand) {
            const auto index = *instruction.form->assembly_mask_operand;
            const auto& mask = instruction.operands.at(index);
            output_ << " {%" << mask.reg.name << '}';
            if (instruction.form->assembly_zeroing) output_ << " {z}";
        }
        output_ << '\n';
        for (const auto& operand_value : instruction.operands) {
            if (operand_value.kind != mir::Operand::Kind::Immediate ||
                !operand_value.immediate.patch) {
                continue;
            }
            const auto label = patch_label(operand_value.immediate.patch_id);
            output_ << label << ":\n";
            if (!operand_value.immediate.patch_sink) continue;
            patches_.push_back(
                {label, operand_value.immediate.bits / 8,
                 *operand_value.immediate.patch_sink});
        }
    }

    std::string patch_label(std::uint32_t id) const {
        return assembly_local_prefix(format_) + "cross.patch." + std::to_string(id) + ".end";
    }

    std::unordered_set<std::uint32_t> emitted_patch_cells_;
    struct PatchEmission {
        std::string end_label;
        unsigned field_bytes{};
        mir::PatchSink sink;
    };

    const mir::RawModule& module_;
    const mir::ManagedModule& managed_;
    const hir::Module& hir_;
    const TargetInfo& target_;
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    ObjectFormat format_;
    // The -mtune CPU's function alignment.
    std::optional<unsigned> preferred_alignment_;
    // Null without -g.
    native::DebugInfo* debug_{};
    mir::AssemblyBundle bundle_;
    std::ostringstream output_;
    std::vector<PatchEmission> patches_;
};

} // namespace

mir::RawModule lower_raw(const hir::Module& hir_module, const Subtarget& subtarget,
                         Diagnostics& diagnostics, const RawPlacement& place) {
    return RawLowerer(hir_module, subtarget, diagnostics, place).run();
}

mir::AssemblyBundle emit_raw_assembly(const mir::RawModule& mir_module,
                                      const mir::ManagedModule& managed_module,
                                      const hir::Module& hir_module,
                                      const Subtarget& subtarget,
                                      const CompilerOptions& options,
                                      Diagnostics& diagnostics,
                                      native::DebugInfo* debug) {
    return RawAssemblyEmitter(mir_module, managed_module, hir_module,
                              subtarget, options, diagnostics, debug).run();
}

} // namespace cross::x86_64
