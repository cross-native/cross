// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/gcc/gimple_ir.hpp"

#include "target/target.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <iomanip>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace cross::debug {
namespace {

std::string c_string(std::string_view text) {
    std::ostringstream out;
    out << '"';
    for (const char byte : text) {
        const auto ch = static_cast<unsigned char>(byte);
        if (ch >= 0x20 && ch <= 0x7e && ch != '"' && ch != '\\') {
            out << static_cast<char>(ch);
        } else {
            out << '\\' << std::oct << std::setfill('0') << std::setw(3)
                << static_cast<unsigned>(ch) << std::dec;
        }
    }
    out << '"';
    return out.str();
}

std::string floating_builtin(mir::IntrinsicOperation operation, unsigned bits) {
    using mir::IntrinsicOperation;
    std::string name;
    switch (operation) {
    case IntrinsicOperation::Sqrt: name = "sqrt"; break;
    case IntrinsicOperation::Fabs: name = "fabs"; break;
    case IntrinsicOperation::Copysign: name = "copysign"; break;
    case IntrinsicOperation::Fmin: name = "fmin"; break;
    case IntrinsicOperation::Fmax: name = "fmax"; break;
    default: return {};
    }
    switch (bits) {
    case 32: return name + 'f';
    case 80: return name + 'l';
    case 128: return name + "f128";
    default: return name;
    }
}

bool floating_minmax(mir::IntrinsicOperation operation) {
    return operation == mir::IntrinsicOperation::Fmin ||
           operation == mir::IntrinsicOperation::Fmax;
}

std::string indirect_call_helper(const mir::ManagedValue& call) {
    std::string name = "cross_gimple_call_" + std::to_string(call.call_signature->value);
    for (const auto& argument : call.call_arguments) {
        if (argument.unnamed) name += "_" + std::to_string(argument.type.value);
    }
    return name;
}

std::string function_identifier(hir::FunctionId id) {
    return "cross_function_" + std::to_string(id.value);
}

std::string object_identifier(hir::ObjectId id) {
    return "cross_object_" + std::to_string(id.value);
}

bool parameter_cell(const hir::Parameter& parameter) {
    return parameter.mode != ParameterMode::In ||
           (parameter.physical_location &&
            *parameter.physical_location != "auto");
}

bool comparison(mir::BinaryOperation operation) {
    return operation >= mir::BinaryOperation::Equal;
}

enum class IntegerDomain { None, Signed, Unsigned };

// Under -fwrapv, signed +, -, *, and << are computed in the unsigned domain,
// where GCC defines them modulo 2^N.
IntegerDomain integer_domain(mir::BinaryOperation operation, bool wrapv) {
    using mir::BinaryOperation;
    switch (operation) {
    case BinaryOperation::Add:
    case BinaryOperation::Subtract:
    case BinaryOperation::Multiply:
    case BinaryOperation::ShiftLeft:
        return wrapv ? IntegerDomain::Unsigned : IntegerDomain::None;
    case BinaryOperation::SignedDivide:
    case BinaryOperation::SignedRemainder:
    case BinaryOperation::SignedMultiplyHigh:
    case BinaryOperation::ShiftRightArithmetic:
    case BinaryOperation::SignedLess:
    case BinaryOperation::SignedLessEqual:
    case BinaryOperation::SignedGreater:
    case BinaryOperation::SignedGreaterEqual: return IntegerDomain::Signed;
    case BinaryOperation::UnsignedDivide:
    case BinaryOperation::UnsignedRemainder:
    case BinaryOperation::UnsignedMultiplyHigh:
    case BinaryOperation::ShiftRightLogical:
    case BinaryOperation::UnsignedLess:
    case BinaryOperation::UnsignedLessEqual:
    case BinaryOperation::UnsignedGreater:
    case BinaryOperation::UnsignedGreaterEqual: return IntegerDomain::Unsigned;
    default: return IntegerDomain::None;
    }
}

bool domain_uses_right_operand(mir::BinaryOperation operation) {
    return operation != mir::BinaryOperation::ShiftRightArithmetic &&
           operation != mir::BinaryOperation::ShiftRightLogical &&
           operation != mir::BinaryOperation::ShiftLeft;
}

std::string binary_operator(mir::BinaryOperation operation) {
    using mir::BinaryOperation;
    switch (operation) {
    case BinaryOperation::Add: return "+";
    case BinaryOperation::Subtract: return "-";
    case BinaryOperation::Multiply: return "*";
    case BinaryOperation::SignedDivide:
    case BinaryOperation::UnsignedDivide: return "/";
    case BinaryOperation::SignedRemainder:
    case BinaryOperation::UnsignedRemainder: return "%";
    case BinaryOperation::BitAnd: return "&";
    case BinaryOperation::BitOr: return "|";
    case BinaryOperation::BitXor: return "^";
    case BinaryOperation::ShiftLeft: return "<<";
    case BinaryOperation::ShiftRightArithmetic:
    case BinaryOperation::ShiftRightLogical: return ">>";
    case BinaryOperation::RotateLeft:
    case BinaryOperation::RotateRight: return "|";
    case BinaryOperation::UnsignedMultiplyHigh:
    case BinaryOperation::SignedMultiplyHigh: return "__MULT_HIGHPART";
    case BinaryOperation::Equal: return "==";
    case BinaryOperation::NotEqual: return "!=";
    case BinaryOperation::SignedLess:
    case BinaryOperation::UnsignedLess: return "<";
    case BinaryOperation::SignedLessEqual:
    case BinaryOperation::UnsignedLessEqual: return "<=";
    case BinaryOperation::SignedGreater:
    case BinaryOperation::UnsignedGreater: return ">";
    case BinaryOperation::SignedGreaterEqual:
    case BinaryOperation::UnsignedGreaterEqual: return ">=";
    }
    return "+";
}

std::string_view atomic_builtin(mir::AtomicOperation operation) {
    using mir::AtomicOperation;
    switch (operation) {
    case AtomicOperation::Load: return "__atomic_load";
    case AtomicOperation::Store: return "__atomic_store";
    case AtomicOperation::Exchange: return "__atomic_exchange";
    case AtomicOperation::CompareExchange: return "__atomic_compare_exchange";
    case AtomicOperation::FetchAdd: return "__atomic_fetch_add";
    case AtomicOperation::FetchSub: return "__atomic_fetch_sub";
    case AtomicOperation::FetchAnd: return "__atomic_fetch_and";
    case AtomicOperation::FetchOr: return "__atomic_fetch_or";
    case AtomicOperation::FetchXor: return "__atomic_fetch_xor";
    case AtomicOperation::ThreadFence: return "__atomic_thread_fence";
    case AtomicOperation::SignalFence: return "__atomic_signal_fence";
    case AtomicOperation::FetchUpdate: return {};
    }
    return {};
}

std::string atomic_update_helper(const mir::ManagedValue& value) {
    return "cross_gimple_update_" + std::to_string(value.type.value) + "_" +
           std::to_string(static_cast<unsigned>(value.binary));
}

unsigned memory_order(mir::MemoryOrder order) {
    // GCC's __ATOMIC_* constants are stable public values.  Spelling the
    // values keeps the generated file independent of headers.
    switch (order) {
    case mir::MemoryOrder::Relaxed: return 0;
    case mir::MemoryOrder::Acquire: return 2;
    case mir::MemoryOrder::Release: return 3;
    case mir::MemoryOrder::AcqRel: return 4;
    case mir::MemoryOrder::SeqCst: return 5;
    }
    return 5;
}

bool has_attribute(const hir::Function& function, std::string_view name) {
    for (const auto* declaration : function.declarations) {
        if (declaration && declaration->attribute(name)) return true;
    }
    return false;
}

std::string_view visibility_name(hir::SymbolVisibility visibility) {
    switch (visibility) {
    case hir::SymbolVisibility::Default: return "default";
    case hir::SymbolVisibility::Hidden: return "hidden";
    case hir::SymbolVisibility::Protected: return "protected";
    case hir::SymbolVisibility::Internal: return "internal";
    }
    return "default";
}

class TypeEmitter {
public:
    TypeEmitter(const hir::Module& hir_module, const TargetInfo* target,
                Diagnostics& diagnostics)
        : hir_(hir_module), target_(target), diagnostics_(diagnostics),
          emitted_(hir_module.types.size()), active_(hir_module.types.size()),
          required_(hir_module.types.size()) {}

    std::string name(hir::TypeId id) const {
        return "cross_t" + std::to_string(id.value);
    }

    // GCC requires a register parameter for a default SSA definition.
    // MIR represents the volatile accesses to the parameter's cell explicitly.
    std::string parameter_name(const hir::Parameter& parameter) const {
        const auto& type = hir_.type(parameter.type);
        if (!parameter_cell(parameter) && type.kind == hir::Type::Kind::Builtin &&
            type.is_volatile)
            return builtin(type);
        return name(parameter.type);
    }

    std::string mask_name(hir::TypeId id) const {
        return "cross_mask_t" + std::to_string(id.value);
    }

    unsigned bits(hir::TypeId id) const {
        const auto& type = hir_.type(id);
        if (type.kind == hir::Type::Kind::Pointer) return hir_.address_bits;
        if ((type.kind == hir::Type::Kind::Vector ||
             type.kind == hir::Type::Kind::Array) &&
            type.element) {
            return bits(*type.element) * type.lanes;
        }
        if (type.kind == hir::Type::Kind::Record && type.record) {
            return static_cast<unsigned>(hir_.record(*type.record).size * 8U);
        }
        switch (type.builtin) {
        case BuiltinType::Void: return 0;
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
        case BuiltinType::Label: return hir_.address_bits;
        case BuiltinType::F80: return 80;
        case BuiltinType::I128:
        case BuiltinType::U128:
        case BuiltinType::F128: return 128;
        }
        return 0;
    }

    unsigned bytes(hir::TypeId id) const {
        return std::max(1U, (bits(id) + 7U) / 8U);
    }

    // The distance between array elements, including the padding of a
    // typedef's alignment request.
    std::uint64_t stride(hir::TypeId id) const {
        if (target_) {
            if (const auto size = hir::layout_size(hir_, id, *target_)) {
                return *size;
            }
        }
        return bytes(id);
    }

    // A typedef's alignment request pads an object beyond its value, whose
    // type keeps the base spelling; such an object is a packed structure
    // that leads with the value.
    std::uint64_t padding(hir::TypeId id) const {
        if (!target_ || hir_.type(id).alignment == 0) return 0;
        const auto layout = hir::layout_size(hir_, id, *target_);
        const auto natural = hir::natural_size(hir_, id, *target_);
        return layout && natural && *layout > *natural ? *layout - *natural
                                                       : 0;
    }

    std::string calling_attribute(AbiId abi) const {
        const auto* entry = target_ ? find_abi(*target_, abi) : nullptr;
        if (!entry || entry->gcc_calling_attribute.empty()) return {};
        return " __attribute__((" + entry->gcc_calling_attribute + "))";
    }

    std::string storage_name(hir::TypeId id) const {
        return padding(id) != 0
            ? "struct cross_storage_" + std::to_string(id.value)
            : name(id);
    }

    bool is_void(hir::TypeId id) const {
        const auto& type = hir_.type(id);
        return type.kind == hir::Type::Kind::Builtin &&
               type.builtin == BuiltinType::Void;
    }

    bool is_vector(hir::TypeId id) const {
        return hir_.type(id).kind == hir::Type::Kind::Vector;
    }

    bool is_floating(hir::TypeId id) const {
        const auto& type = hir_.type(id);
        if (type.kind == hir::Type::Kind::Vector && type.element) {
            return is_floating(*type.element);
        }
        return type.kind == hir::Type::Kind::Builtin &&
               (type.builtin == BuiltinType::F32 ||
                type.builtin == BuiltinType::F64 ||
                type.builtin == BuiltinType::Fptr ||
                type.builtin == BuiltinType::F80 ||
                type.builtin == BuiltinType::F128);
    }

    bool is_integer(hir::TypeId id) const {
        const auto& type = hir_.type(id);
        if (type.kind == hir::Type::Kind::Vector && type.element) {
            return is_integer(*type.element);
        }
        if (type.kind != hir::Type::Kind::Builtin) return false;
        switch (type.builtin) {
        case BuiltinType::Bool:
        case BuiltinType::I8:
        case BuiltinType::U8:
        case BuiltinType::I16:
        case BuiltinType::U16:
        case BuiltinType::I32:
        case BuiltinType::U32:
        case BuiltinType::I64:
        case BuiltinType::U64:
        case BuiltinType::Iptr:
        case BuiltinType::Uptr:
        case BuiltinType::I128:
        case BuiltinType::U128: return true;
        default: return false;
        }
    }

    std::string integer_domain_name(hir::TypeId id,
                                    IntegerDomain domain) const {
        if (is_vector(id)) {
            return "cross_gimple_" + integer_domain_spelling(domain) + "_v" +
                   std::to_string(id.value);
        }
        return integer_scalar(bits(id), domain);
    }

    std::string integer_domain_mask_name(hir::TypeId id,
                                         IntegerDomain domain) const {
        return "cross_gimple_" + integer_domain_spelling(domain) + "_mask_v" +
               std::to_string(id.value);
    }

    void require(hir::TypeId id) {
        required_.at(id.value) = true;
    }

    // Records are opaque bytes, so their definitions precede the typedefs
    // and arrays of them.
    void emit(std::ostringstream& out) {
        out << "typedef __SIZE_TYPE__ cross_gimple_size;\n";
        for (const auto& record : hir_.records) {
            if (!record.complete) {
                out << "struct cross_record_" << record.id.value << ";\n";
                continue;
            }
            out << "struct __attribute__((packed, aligned("
                << std::max(1U, record.alignment) << "))) cross_record_"
                << record.id.value << " { unsigned char bytes["
                << std::max<std::uint64_t>(1, record.size) << "]; };\n";
        }
        if (!hir_.records.empty()) out << '\n';
        for (std::uint32_t id = 0; id < hir_.types.size(); ++id) {
            if (!required_[id]) continue;
            emit_one({id}, out);
        }
    }

private:
    static std::string integer_domain_spelling(IntegerDomain domain) {
        return domain == IntegerDomain::Signed ? "signed" : "unsigned";
    }

    static std::string integer_scalar(unsigned width, IntegerDomain domain) {
        const bool is_signed = domain == IntegerDomain::Signed;
        if (width <= 8) return is_signed ? "signed char" : "unsigned char";
        if (width <= 16) return is_signed ? "short" : "unsigned short";
        if (width <= 32) return is_signed ? "int" : "unsigned int";
        if (width <= 64) return is_signed ? "long long" : "unsigned long long";
        return is_signed ? "__int128" : "unsigned __int128";
    }

    std::string qualifiers(const hir::Type& type) const {
        std::string result;
        if (type.is_const) result += "const ";
        if (type.is_volatile) result += "volatile ";
        return result;
    }

    static std::string attributes(const hir::Type& type) {
        return type.may_alias ? " __attribute__((may_alias))" : "";
    }

    std::string builtin(const hir::Type& type) const {
        switch (type.builtin) {
        case BuiltinType::Void: return "void";
        case BuiltinType::Bool: return "_Bool";
        case BuiltinType::I8: return "signed char";
        case BuiltinType::U8: return "unsigned char";
        case BuiltinType::I16: return "short";
        case BuiltinType::U16: return "unsigned short";
        case BuiltinType::I32: return "int";
        case BuiltinType::U32: return "unsigned int";
        case BuiltinType::I64: return "long long";
        case BuiltinType::U64: return "unsigned long long";
        case BuiltinType::Iptr:
            return hir_.address_bits == 32 ? "int" : "long long";
        case BuiltinType::Uptr:
            return hir_.address_bits == 32 ? "unsigned int"
                                           : "unsigned long long";
        case BuiltinType::I128: return "__int128";
        case BuiltinType::U128: return "unsigned __int128";
        case BuiltinType::F32: return "float";
        case BuiltinType::F64: return "double";
        case BuiltinType::Fptr:
            return hir_.address_bits == 32 ? "float" : "double";
        case BuiltinType::F80: return "long double";
        case BuiltinType::F128: return "__float128";
        case BuiltinType::Label: return "void *";
        }
        return "void";
    }

    void emit_one(hir::TypeId id, std::ostringstream& out) {
        if (emitted_.at(id.value)) return;
        if (active_.at(id.value)) {
            diagnostics_.command_error(
                "GIMPLE type serialization found a non-record type cycle");
            return;
        }
        active_[id.value] = true;
        const auto& type = hir_.type(id);
        switch (type.kind) {
        case hir::Type::Kind::Function: {
            if (!type.function) {
                diagnostics_.command_error("GIMPLE type serialization found a "
                                           "function type without a signature");
                break;
            }
            const auto& signature = *type.function;
            emit_one(signature.result_type, out);
            for (const auto& parameter : signature.parameters) {
                emit_one(parameter.type, out);
            }
            out << "typedef " << name(signature.result_type) << ' ' << name(id)
                << '(';
            for (std::size_t index = 0; index < signature.parameters.size();
                 ++index) {
                if (index != 0) out << ", ";
                out << name(signature.parameters[index].type);
                if (parameter_cell(signature.parameters[index])) out << " *";
            }
            if (signature.variadic) {
                out << (signature.parameters.empty() ? "..." : ", ...");
            } else if (signature.parameters.empty()) {
                out << "void";
            }
            out << ')' << calling_attribute(signature.abi) << ";\n";
            break;
        }
        case hir::Type::Kind::Builtin:
            out << "typedef " << qualifiers(type) << builtin(type) << ' '
                << name(id) << attributes(type) << ";\n";
            break;
        case hir::Type::Kind::Pointer:
            if (!type.pointee) {
                diagnostics_.command_error("GIMPLE type serialization found a "
                                           "pointer without a pointee");
                break;
            }
            emit_one(*type.pointee, out);
            out << "typedef " << name(*type.pointee) << " *" << name(id)
                << attributes(type) << ";\n";
            break;
        case hir::Type::Kind::Vector: {
            if (!type.element || type.scalable) {
                diagnostics_.command_error(
                    "GCC GIMPLE serialization requires fixed vector types");
                break;
            }
            emit_one(*type.element, out);
            const auto& element = hir_.type(*type.element);
            const auto element_name = element.kind == hir::Type::Kind::Builtin
                                          ? builtin(element)
                                          : name(*type.element);
            // Bulk memory operations can access unrelated scalar types
            // through a may_alias vector, independent of its lane type.
            out << "typedef " << element_name << ' ' << name(id)
                << " __attribute__((vector_size(" << bytes(id) << ")))"
                << attributes(type) << ";\n"
                << "typedef " << name(id) << ' ' << mask_name(id)
                << " __attribute__((vector_mask));\n";
            if (is_integer(*type.element)) {
                for (const auto domain :
                     {IntegerDomain::Signed, IntegerDomain::Unsigned}) {
                    out << "typedef "
                        << integer_domain_name(*type.element, domain) << ' '
                        << integer_domain_name(id, domain)
                        << " __attribute__((vector_size(" << bytes(id)
                        << ")));\n"
                        << "typedef " << integer_domain_name(id, domain) << ' '
                        << integer_domain_mask_name(id, domain)
                        << " __attribute__((vector_mask));\n";
                }
            }
            break;
        }
        case hir::Type::Kind::Array:
            if (!type.element) {
                diagnostics_.command_error("GIMPLE type serialization found an "
                                           "array without an element");
                break;
            }
            emit_one(*type.element, out);
            out << "typedef " << storage_name(*type.element) << ' ' << name(id)
                << '[' << type.lanes << ']' << attributes(type) << ";\n";
            break;
        case hir::Type::Kind::Record:
            if (!type.record) {
                diagnostics_.command_error("GIMPLE type serialization found a "
                                           "record without an identity");
                break;
            }
            out << "typedef struct cross_record_" << type.record->value << ' '
                << name(id) << attributes(type) << ";\n";
            break;
        }
        if (const auto pad = padding(id); pad != 0) {
            out << "struct __attribute__((packed, aligned("
                << hir::layout_alignment(hir_, id, *target_).value_or(1)
                << "))) cross_storage_" << id.value << " { " << name(id)
                << " value; unsigned char padding[" << pad << "]; };\n";
        }
        active_[id.value] = false;
        emitted_[id.value] = true;
    }

    const hir::Module& hir_;
    const TargetInfo* target_;
    Diagnostics& diagnostics_;
    std::vector<bool> emitted_;
    std::vector<bool> active_;
    std::vector<bool> required_;
};

class FunctionEmitter {
public:
    struct CopyoutTemporary {
        mir::BlockId block;
        std::size_t parameter{};
        unsigned version{};
    };

    struct IntegerDomainTemporary {
        IntegerDomain domain{IntegerDomain::None};
        unsigned left_version{};
        std::optional<unsigned> right_version;
        std::optional<unsigned> result_version;
    };

    FunctionEmitter(const hir::Module& hir_module,
                    const mir::ManagedFunction& function,
                    const CompilerOptions& options, Diagnostics& diagnostics,
                    TypeEmitter& types, GimpleStart start)
        : hir_(hir_module), function_(function), diagnostics_(diagnostics),
          types_(types), start_(start),
          entity_(hir_module.function(function.source)),
          auxiliary_(function.values.size()),
          temporaries_(function.values.size()),
          integer_temporaries_(function.values.size()),
          next_version_(static_cast<unsigned>(function.values.size() + 1)) {
        for (const auto& value : function_.values) {
            if ((value.kind == mir::ValueKind::Binary &&
                 comparison(value.binary)) ||
                value.kind == mir::ValueKind::Select ||
                value.kind == mir::ValueKind::IndexedAddress) {
                auxiliary_[value.id.value] = next_version_++;
            }
            for (const auto& type : temporary_types(value)) {
                temporaries_[value.id.value].push_back(
                    {type, next_version_++});
            }
            if (options.wrapv && value.kind == mir::ValueKind::Unary &&
                value.unary == mir::UnaryOperation::Negate &&
                types_.is_integer(value.type)) {
                IntegerDomainTemporary temporary;
                temporary.domain = IntegerDomain::Unsigned;
                temporary.left_version = next_version_++;
                temporary.result_version = next_version_++;
                integer_temporaries_[value.id.value] = temporary;
                continue;
            }
            if (value.kind != mir::ValueKind::Binary ||
                value.operands.size() != 2) {
                continue;
            }
            const auto domain = integer_domain(value.binary, options.wrapv);
            const auto operand_type =
                function_.values.at(value.operands.front().value).type;
            if (domain == IntegerDomain::None ||
                !types_.is_integer(operand_type)) {
                continue;
            }
            IntegerDomainTemporary temporary;
            temporary.domain = domain;
            temporary.left_version = next_version_++;
            if (domain_uses_right_operand(value.binary)) {
                temporary.right_version = next_version_++;
            }
            if (!comparison(value.binary)) {
                temporary.result_version = next_version_++;
            }
            integer_temporaries_[value.id.value] = temporary;
        }
        for (const auto& block : function_.blocks) {
            if (block.terminator.kind != mir::TerminatorKind::Return) continue;
            for (std::size_t index = 0; index < entity_.parameters.size();
                 ++index) {
                if (entity_.parameters[index].mode == ParameterMode::In ||
                    transport_pointer(entity_.parameters[index]))
                    continue;
                copyouts_.push_back({block.id, index, next_version_++});
            }
        }
    }

    std::string run() {
        out_ << (entity_.linkage == Linkage::Global ? "" : "static ")
             << types_.name(entity_.result_type) << " __GIMPLE (ssa";
        if (start_ == GimpleStart::Rtl) {
            out_ << ", startwith(\"optimized\")";
        }
        out_ << ") " << function_identifier(entity_.id) << '(';
        emit_parameters(out_, true);
        out_ << ")\n{\n";
        emit_declarations();
        for (const auto& block : function_.blocks)
            emit_block(block);
        out_ << "}\n\n";
        return out_.str();
    }

private:
    std::string main_base(mir::ValueId id) const {
        return "v" + std::to_string(id.value);
    }

    std::string main_reference(mir::ValueId id,
                               bool default_definition = false) const {
        return main_base(id) + '_' + std::to_string(id.value + 1) +
               (default_definition ? "(D)" : "");
    }

    // Address arithmetic is in GCC's size type. A constant index is spelled
    // there directly; another index converts first.
    bool size_index(mir::ValueId id) const {
        const auto& index = function_.values.at(id.value);
        if (index.kind == mir::ValueKind::ConstantInteger) return true;
        const auto& type = hir_.type(index.type);
        return type.kind == hir::Type::Kind::Builtin &&
               (type.builtin == BuiltinType::Uptr ||
                type.builtin == (hir_.address_bits == 32 ? BuiltinType::U32
                                                         : BuiltinType::U64));
    }

    std::uint64_t sign_extended(const mir::ManagedValue& constant) const {
        const auto bits = types_.bits(constant.type);
        const auto& type = hir_.type(constant.type);
        const bool is_signed = type.builtin == BuiltinType::I8 ||
            type.builtin == BuiltinType::I16 ||
            type.builtin == BuiltinType::I32 ||
            type.builtin == BuiltinType::Iptr;
        if (!is_signed || bits >= 64 ||
            ((constant.integer >> (bits - 1U)) & 1U) == 0) {
            return constant.integer;
        }
        return constant.integer | (~std::uint64_t{} << bits);
    }

    struct Temporary {
        std::string type;
        unsigned version{};
    };

    std::vector<std::string> temporary_types(const mir::ManagedValue& value) const {
        using mir::AtomicOperation;
        switch (value.kind) {
        case mir::ValueKind::Atomic: {
            if (value.operands.empty() || value.atomic == AtomicOperation::FetchUpdate)
                return {};
            const auto address = function_.values.at(value.operands.front().value).type;
            const auto object = *hir_.type(address).pointee;
            const auto bits = types_.integer_domain_name(object, IntegerDomain::Unsigned);
            if (value.atomic == AtomicOperation::Load) return {bits};
            if (value.atomic == AtomicOperation::Store ||
                value.atomic == AtomicOperation::CompareExchange) return {bits};
            return {bits, bits};
        }
        case mir::ValueKind::IndexedAddress:
            if (size_index(value.operands.at(1))) return {};
            return {"cross_gimple_size"};
        case mir::ValueKind::ReturnAddress:
        case mir::ValueKind::StackAddress:
        case mir::ValueKind::DynamicStackSave:
        case mir::ValueKind::DynamicStackRestore: return {"void *"};
        case mir::ValueKind::DynamicAlloca:
            return {"cross_gimple_size", "cross_gimple_size", "void *"};
        default: return {};
        }
    }

    std::string temporary_base(mir::ValueId id, std::size_t index) const {
        return "cross_temporary_" + std::to_string(id.value) + '_' +
               std::to_string(index);
    }

    std::string temporary(mir::ValueId id, std::size_t index) const {
        return temporary_base(id, index) + '_' +
               std::to_string(temporaries_.at(id.value).at(index).version);
    }

    std::string auxiliary_base(mir::ValueId id) const {
        return "p" + std::to_string(id.value);
    }

    std::string auxiliary_reference(mir::ValueId id) const {
        return auxiliary_base(id) + '_' +
               std::to_string(auxiliary_.at(id.value));
    }

    std::string integer_temporary_base(mir::ValueId id,
                                       std::string_view role) const {
        return "cross_domain_" + std::string(role) + '_' +
               std::to_string(id.value);
    }

    std::string integer_temporary_reference(mir::ValueId id,
                                            std::string_view role,
                                            unsigned version) const {
        return integer_temporary_base(id, role) + '_' + std::to_string(version);
    }

    std::string slot_name(mir::SlotId id) const {
        return "cross_slot_" + std::to_string(id.value);
    }

    std::string copyout_base(mir::BlockId block, std::size_t parameter) const {
        return "cross_copyout_" + std::to_string(block.value) + '_' +
               std::to_string(parameter);
    }

    std::string copyout_reference(const CopyoutTemporary& temporary) const {
        return copyout_base(temporary.block, temporary.parameter) + '_' +
               std::to_string(temporary.version);
    }

    unsigned block_number(mir::BlockId id) const { return id.value + 2U; }

    std::string block_name(mir::BlockId id) const {
        return "__BB" + std::to_string(block_number(id));
    }

    std::string block_definition(mir::BlockId id) const {
        return "__BB(" + std::to_string(block_number(id)) + ')';
    }

    std::string integer_literal(const mir::ManagedValue& value) {
        if (value.integer_high != 0) {
            diagnostics_.error(
                value.location,
                "GCC GIMPLE serialization does not yet materialize a "
                "nonzero high half of an i128/u128 constant");
            return "0";
        }
        auto text = std::to_string(value.integer);
        if (value.integer > 0x7fffffffffffffffULL) text += "ULL";
        return "_Literal (" + types_.name(value.type) + ") " + text;
    }

    std::string zero(hir::TypeId type) const {
        if (!types_.is_vector(type)) {
            return "_Literal (" + types_.name(type) + ") 0";
        }
        const auto& shape = hir_.type(type);
        std::string result = "_Literal (" + types_.name(type) + ") {";
        for (std::uint32_t lane = 0; lane < shape.lanes; ++lane) {
            if (lane != 0) result += ", ";
            result += "0";
        }
        return result + '}';
    }

    std::string reference(mir::ValueId id) {
        const auto& value = function_.values.at(id.value);
        if (value.kind == mir::ValueKind::Parameter) {
            const auto& parameter =
                entity_.parameters.at(value.parameter_index);
            if (!parameter_cell(parameter) || transport_pointer(parameter)) {
                return "arg" + std::to_string(value.parameter_index) + '_' +
                       std::to_string(value.id.value + 1) + "(D)";
            }
            return main_reference(id, parameter.mode == ParameterMode::Out);
        }
        if (value.kind == mir::ValueKind::ConstantInteger) {
            return integer_literal(value);
        }
        if (value.kind == mir::ValueKind::LabelAddress) {
            diagnostics_.error(value.location,
                               "GCC's __GIMPLE parser cannot represent a Cross "
                               "local-label address");
            return "_Literal (void *) 0";
        }
        return main_reference(id);
    }

    bool needs_result(const mir::ManagedValue& value) const {
        using mir::AtomicOperation;
        using mir::IntrinsicOperation;
        using mir::ValueKind;
        if (types_.is_void(value.type)) return false;
        switch (value.kind) {
        case ValueKind::ConstantInteger:
        case ValueKind::LabelAddress: return false;
        case ValueKind::Parameter:
            return parameter_cell(entity_.parameters.at(value.parameter_index)) &&
                   !transport_pointer(entity_.parameters.at(value.parameter_index));
        case ValueKind::Atomic:
            return value.atomic != AtomicOperation::Store &&
                   value.atomic != AtomicOperation::ThreadFence &&
                   value.atomic != AtomicOperation::SignalFence;
        case ValueKind::Intrinsic:
            return value.intrinsic == IntrinsicOperation::Expect ||
                   mir::floating_intrinsic_operation(value.intrinsic);
        default: return true;
        }
    }

    void emit_parameters(std::ostringstream& out, bool names) const {
        for (std::size_t index = 0; index < entity_.parameters.size();
             ++index) {
            if (index != 0) out << ", ";
            const auto& parameter = entity_.parameters[index];
            out << types_.parameter_name(parameter);
            if (parameter_cell(parameter)) out << " *";
            if (names) out << " arg" << index;
        }
        if (entity_.variadic) {
            if (!entity_.parameters.empty()) out << ", ";
            out << "...";
        } else if (entity_.parameters.empty()) {
            out << "void";
        }
    }

    void emit_declarations() {
        for (const auto& slot : function_.slots) {
            // GCC's GIMPLE parser takes attributes of a local only before
            // its type.
            const auto alignment = std::max(
                slot.minimum_alignment,
                hir::requested_alignment(hir_, slot.type));
            out_ << "  ";
            if (alignment > 1) {
                out_ << "__attribute__((aligned(" << alignment << "))) ";
            }
            if (slot.is_volatile) out_ << "volatile ";
            out_ << types_.storage_name(slot.type) << ' '
                 << slot_name(slot.id) << ";\n";
        }
        for (const auto& value : function_.values) {
            if (needs_result(value)) {
                out_ << "  " << types_.name(value.type) << ' '
                     << main_base(value.id) << ";\n";
            }
            if (!auxiliary_.at(value.id.value)) continue;
            out_ << "  ";
            if (value.kind == mir::ValueKind::IndexedAddress) {
                out_ << "cross_gimple_size ";
            } else {
                const auto condition_type =
                    function_.values.at(value.operands.front().value).type;
                const auto& integer_temporary =
                    integer_temporaries_.at(value.id.value);
                out_ << (types_.is_vector(condition_type)
                             ? integer_temporary
                                   ? types_.integer_domain_mask_name(
                                         condition_type,
                                         integer_temporary->domain)
                                   : types_.mask_name(condition_type)
                             : std::string("_Bool"))
                     << ' ';
            }
            out_ << auxiliary_base(value.id) << ";\n";
        }
        for (const auto& value : function_.values) {
            const auto& temporaries = temporaries_.at(value.id.value);
            for (std::size_t index = 0; index < temporaries.size(); ++index) {
                out_ << "  " << temporaries[index].type << ' '
                     << temporary_base(value.id, index) << ";\n";
            }
        }
        for (const auto& value : function_.values) {
            const auto& temporary = integer_temporaries_.at(value.id.value);
            if (!temporary) continue;
            const auto left = value.operands.at(0);
            out_ << "  "
                 << types_.integer_domain_name(
                        function_.values.at(left.value).type, temporary->domain)
                 << ' ' << integer_temporary_base(value.id, "left") << ";\n";
            if (temporary->right_version) {
                const auto right = value.operands.at(1);
                out_ << "  "
                     << types_.integer_domain_name(
                            function_.values.at(right.value).type,
                            temporary->domain)
                     << ' ' << integer_temporary_base(value.id, "right")
                     << ";\n";
            }
            if (temporary->result_version) {
                out_ << "  "
                     << types_.integer_domain_name(value.type,
                                                   temporary->domain)
                     << ' ' << integer_temporary_base(value.id, "result")
                     << ";\n";
            }
        }
        for (const auto& temporary : copyouts_) {
            out_ << "  "
                 << types_.name(entity_.parameters[temporary.parameter].type)
                 << ' ' << copyout_base(temporary.block, temporary.parameter)
                 << ";\n";
        }
        out_ << '\n';
    }

    std::string memory_reference(hir::TypeId type, std::string address,
                                 unsigned alignment, bool is_volatile) const {
        std::string result = "__MEM <";
        if (is_volatile) result += "volatile ";
        result += types_.name(type);
        if (alignment != 0) {
            result += ", " + std::to_string(alignment * 8U);
        }
        result += "> (" + std::move(address) + ')';
        return result;
    }

    std::string indexed_address(const mir::ManagedValue& value) {
        const auto base = value.operands.at(0);
        const auto index = value.operands.at(1);
        const auto& pointer = hir_.type(function_.values.at(base.value).type);
        const auto element = pointer.pointee.value_or(value.type);
        return reference(base) + " + " + reference(index) +
               " * _Literal (cross_gimple_size) " +
               std::to_string(types_.stride(element));
    }

    void emit_phi(const mir::ManagedValue& value) {
        out_ << "  " << reference(value.id) << " = __PHI (";
        for (std::size_t index = 0; index < value.incoming.size(); ++index) {
            if (index != 0) out_ << ", ";
            out_ << block_name(value.incoming[index].predecessor) << ": "
                 << reference(value.incoming[index].value);
        }
        out_ << ");\n";
    }

    void emit_floating_constant(const mir::ManagedValue& value) {
        const auto bits = types_.bits(value.type);
        if (bits != 32 && bits != 64) {
            diagnostics_.error(
                value.location,
                "GCC GIMPLE serialization currently supports exact "
                "f32/f64 constants only");
            return;
        }
        out_ << "  " << reference(value.id) << " = __VIEW_CONVERT <"
             << types_.name(value.type) << ">(_Literal ("
             << (bits == 32 ? "unsigned int" : "unsigned long long") << ") "
             << value.integer << (bits == 64 ? "ULL" : "U") << ");\n";
    }

    std::optional<std::uint64_t> constant_index(mir::ValueId id) const {
        const auto& value = function_.values.at(id.value);
        if (value.kind != mir::ValueKind::ConstantInteger ||
            value.integer_high != 0) {
            return std::nullopt;
        }
        return value.integer;
    }

    void emit_atomic(const mir::ManagedValue& value) {
        using mir::AtomicOperation;
        const auto order = memory_order(value.memory_order);
        if (value.operands.empty()) {
            out_ << "  " << atomic_builtin(value.atomic) << " (" << order << ");\n";
            return;
        }
        const auto address = reference(value.operands.front());
        if (value.atomic == AtomicOperation::FetchUpdate) {
            out_ << "  " << reference(value.id) << " = " << atomic_update_helper(value)
                 << " (" << address << ", " << reference(value.operands.back())
                 << ", " << order << ", " << memory_order(value.failure_order) << ");\n";
            return;
        }
        const auto pointer = function_.values.at(value.operands.front().value).type;
        const auto object = *hir_.type(pointer).pointee;
        const auto bits = types_.integer_domain_name(object, IntegerDomain::Unsigned);
        const auto convert = [&](const std::string& type, const std::string& operand) {
            return types_.is_floating(object)
                ? "__VIEW_CONVERT <" + type + ">(" + operand + ')'
                : '(' + type + ") " + operand;
        };
        const bool load = value.atomic == AtomicOperation::Load;
        const bool store = value.atomic == AtomicOperation::Store;
        const bool compare = value.atomic == AtomicOperation::CompareExchange;
        if (!load) {
            const auto operand = reference(value.operands.back());
            out_ << "  " << temporary(value.id, 0) << " = "
                 << convert(bits, operand) << ";\n";
        }
        out_ << "  ";
        if (!store) {
            out_ << (compare ? reference(value.id) : temporary(value.id, load ? 0 : 1))
                 << " = ";
        }
        out_ << atomic_builtin(value.atomic) << '_' << types_.bytes(object)
             << " (" << address;
        if (compare) out_ << ", " << reference(value.operands.at(1));
        if (!load) out_ << ", " << temporary(value.id, 0);
        if (compare) out_ << ", _Literal (_Bool) 0";
        out_ << ", " << order;
        if (compare) out_ << ", " << memory_order(value.failure_order);
        out_ << ");\n";
        if (!compare && !store) {
            out_ << "  " << reference(value.id) << " = "
                 << convert(types_.name(value.type), temporary(value.id, load ? 0 : 1))
                 << ";\n";
        }
    }

    void emit_value(const mir::ManagedValue& value) {
        using mir::ValueKind;
        if (value.kind == ValueKind::Parameter) {
            const auto& parameter =
                entity_.parameters.at(value.parameter_index);
            if (!parameter_cell(parameter) || transport_pointer(parameter) ||
                parameter.mode == ParameterMode::Out) {
                return;
            }
            const auto& type = hir_.type(parameter.type);
            out_ << "  " << reference(value.id) << " = "
                 << memory_reference(parameter.type,
                                     "arg" +
                                         std::to_string(value.parameter_index),
                                     0, type.is_volatile)
                 << ";\n";
            return;
        }
        // GCC parses &symbol as a complete RHS. Materialize address values
        // once so casts, comparisons and pointer arithmetic can use an SSA name.
        if (value.kind == ValueKind::SlotAddress || value.kind == ValueKind::GlobalAddress ||
            value.kind == ValueKind::FunctionAddress) {
            out_ << "  " << reference(value.id) << " = &";
            if (value.kind == ValueKind::SlotAddress) out_ << slot_name(*value.slot);
            else if (value.kind == ValueKind::GlobalAddress) out_ << object_identifier(*value.object);
            else out_ << function_identifier(*value.callee);
            out_ << ";\n";
            return;
        }
        if (value.kind == ValueKind::VoidValue ||
            value.kind == ValueKind::Undefined ||
            value.kind == ValueKind::ConstantInteger ||
            value.kind == ValueKind::LabelAddress ||
            value.kind == ValueKind::Phi) {
            return;
        }
        if (value.kind == ValueKind::ConstantFloating) {
            emit_floating_constant(value);
            return;
        }
        if (value.kind == ValueKind::IndexedAddress) {
            const auto base = value.operands.at(0);
            const auto index = value.operands.at(1);
            const auto& pointer =
                hir_.type(function_.values.at(base.value).type);
            const auto element = pointer.pointee.value_or(value.type);
            auto offset = reference(index);
            if (!size_index(index)) {
                offset = temporary(value.id, 0);
                out_ << "  " << offset << " = (cross_gimple_size) "
                     << reference(index) << ";\n";
            } else if (const auto& constant = function_.values.at(index.value);
                       constant.kind == ValueKind::ConstantInteger) {
                const auto mask = hir_.address_bits >= 64
                    ? ~std::uint64_t{}
                    : (std::uint64_t{1} << hir_.address_bits) - 1U;
                offset = "_Literal (cross_gimple_size) " +
                         std::to_string(sign_extended(constant) & mask) +
                         "ULL";
            }
            out_ << "  " << auxiliary_reference(value.id) << " = " << offset
                 << " * _Literal (cross_gimple_size) "
                 << types_.stride(element) << ";\n"
                 << "  " << reference(value.id) << " = " << reference(base)
                 << " + " << auxiliary_reference(value.id) << ";\n";
            return;
        }
        if (value.kind == ValueKind::VariadicState) {
            diagnostics_.error(
                value.location,
                "GCC GIMPLE serialization does not yet model a Cross "
                "variadic ABI cursor");
            return;
        }
        if (value.kind == ValueKind::ReturnAddress || value.kind == ValueKind::StackAddress) {
            const auto pointer = temporary(value.id, 0);
            out_ << "  " << pointer << " = "
                 << (value.kind == ValueKind::ReturnAddress ? "__builtin_return_address (0)" : "__builtin_stack_save ()")
                 << ";\n  " << reference(value.id) << " = (" << types_.name(value.type) << ") " << pointer << ";\n";
            return;
        }
        if (value.kind == ValueKind::DynamicStackSave) {
            const auto mark = temporary(value.id, 0);
            out_ << "  " << mark << " = __builtin_stack_save ();\n"
                 << "  " << reference(value.id) << " = ("
                 << types_.name(value.type) << ") " << mark << ";\n";
            return;
        }
        if (value.kind == ValueKind::DynamicAlloca) {
            const auto count = temporary(value.id, 0);
            const auto bytes = temporary(value.id, 1);
            const auto storage = temporary(value.id, 2);
            out_ << "  " << count << " = (cross_gimple_size) "
                 << reference(value.operands.front()) << ";\n"
                 << "  " << bytes << " = " << count
                 << " * _Literal (cross_gimple_size) " << value.integer
                 << ";\n"
                 << "  " << storage << " = __builtin_alloca_with_align ("
                 << bytes << ", _Literal (cross_gimple_size) "
                 << value.integer_high * 8U << ");\n"
                 << "  " << reference(value.id) << " = ("
                 << types_.name(value.type) << ") " << storage << ";\n";
            return;
        }
        if (value.kind == ValueKind::DynamicStackRestore) {
            const auto mark = temporary(value.id, 0);
            out_ << "  " << mark << " = (void *) "
                 << reference(value.operands.front()) << ";\n"
                 << "  __builtin_stack_restore (" << mark << ");\n";
            return;
        }
        if (value.kind == ValueKind::Splat) {
            const auto source = reference(value.operands.front());
            const auto& shape = hir_.type(value.type);
            out_ << "  " << reference(value.id) << " = _Literal ("
                 << types_.name(value.type) << ") {";
            for (std::uint32_t lane = 0; lane < shape.lanes; ++lane) {
                if (lane != 0) out_ << ", ";
                out_ << source;
            }
            out_ << "};\n";
            return;
        }
        if (value.kind == ValueKind::ExtractElement) {
            const auto index = constant_index(value.operands.at(1));
            const auto& vector =
                hir_.type(function_.values.at(value.operands.at(0).value).type);
            if (!index || !vector.element || *index >= vector.lanes) {
                diagnostics_.error(
                    value.location,
                    "GCC GIMPLE serialization requires a constant "
                    "in-range vector extraction index");
                return;
            }
            const auto element_bits = types_.bits(*vector.element);
            out_ << "  " << reference(value.id) << " = __BIT_FIELD_REF <"
                 << types_.name(value.type) << "> ("
                 << reference(value.operands.at(0)) << ", " << element_bits
                 << ", " << (*index * element_bits) << ");\n";
            return;
        }
        if (value.kind == ValueKind::InsertElement) {
            const auto index = constant_index(value.operands.at(1));
            const auto& vector = hir_.type(value.type);
            if (!index || !vector.element || *index >= vector.lanes) {
                diagnostics_.error(
                    value.location,
                    "GCC GIMPLE serialization requires a constant "
                    "in-range vector insertion index");
                return;
            }
            out_ << "  " << reference(value.id) << " = __BIT_INSERT ("
                 << reference(value.operands.at(0)) << ", "
                 << reference(value.operands.at(2)) << ", "
                 << (*index * types_.bits(*vector.element)) << ");\n";
            return;
        }
        if (value.kind == ValueKind::LifetimeStart ||
            value.kind == ValueKind::LifetimeEnd) {
            return;
        }
        if (value.kind == ValueKind::Load) {
            const auto& slot = function_.slots.at(value.slot->value);
            out_ << "  " << reference(value.id) << " = "
                 << memory_reference(value.type, '&' + slot_name(*value.slot),
                                     0, slot.is_volatile)
                 << ";\n";
            return;
        }
        if (value.kind == ValueKind::Store) {
            const auto& slot = function_.slots.at(value.slot->value);
            const auto source = value.operands.front();
            out_ << "  "
                 << memory_reference(function_.values.at(source.value).type,
                                     '&' + slot_name(*value.slot), 0,
                                     slot.is_volatile)
                 << " = " << reference(source) << ";\n";
            return;
        }
        if (value.kind == ValueKind::PointerLoad) {
            out_ << "  " << reference(value.id) << " = "
                 << memory_reference(
                        value.type, reference(value.operands.front()),
                        value.memory_alignment, value.is_volatile_access)
                 << ";\n";
            return;
        }
        if (value.kind == ValueKind::PointerStore) {
            const auto source = value.operands.at(1);
            // A store through a may_alias pointee uses that type even when
            // the stored value's conversion to it was folded away.
            const auto& pointer = hir_.type(function_.values.at(value.operands.at(0).value).type);
            const auto access = pointer.pointee && hir_.type(*pointer.pointee).may_alias
                ? *pointer.pointee : function_.values.at(source.value).type;
            out_ << "  "
                 << memory_reference(access,
                                     reference(value.operands.at(0)),
                                     value.memory_alignment,
                                     value.is_volatile_access)
                 << " = " << reference(source) << ";\n";
            return;
        }
        if (value.kind == ValueKind::IndexedLoad) {
            out_ << "  " << reference(value.id) << " = "
                 << memory_reference(value.type, indexed_address(value),
                                     value.memory_alignment,
                                     value.is_volatile_access)
                 << ";\n";
            return;
        }
        if (value.kind == ValueKind::GlobalLoad) {
            out_ << "  " << reference(value.id) << " = "
                 << memory_reference(value.type,
                                     '&' + object_identifier(*value.object), 0,
                                     value.is_volatile_access)
                 << ";\n";
            return;
        }
        if (value.kind == ValueKind::GlobalStore) {
            const auto source = value.operands.front();
            out_ << "  "
                 << memory_reference(function_.values.at(source.value).type,
                                     '&' + object_identifier(*value.object), 0,
                                     value.is_volatile_access)
                 << " = " << reference(source) << ";\n";
            return;
        }
        if (value.kind == ValueKind::Atomic) {
            emit_atomic(value);
            return;
        }
        if (value.kind == ValueKind::Call) {
            if (value.must_tail) {
                diagnostics_.error(
                    value.location,
                    "GCC GIMPLE serialization cannot guarantee a Cross musttail transfer");
            }
            if (!value.callee &&
                (!value.call_signature || value.operands.empty())) {
                diagnostics_.error(
                    value.location,
                    "GCC GIMPLE indirect call lacks its target or signature");
                return;
            }
            out_ << "  ";
            if (!types_.is_void(value.type)) {
                out_ << reference(value.id) << " = ";
            }
            if (value.callee) {
                out_ << function_identifier(*value.callee) << " (";
            } else {
                out_ << indirect_call_helper(value) << " ("
                     << reference(value.operands.front())
                     << (value.call_arguments.empty() ? "" : ", ");
            }
            for (std::size_t index = 0; index < value.call_arguments.size();
                 ++index) {
                if (index != 0) out_ << ", ";
                const auto& argument = value.call_arguments[index];
                if (argument.value) {
                    out_ << reference(*argument.value);
                } else {
                    out_ << '&' << slot_name(*argument.cell);
                }
            }
            out_ << ");\n";
            return;
        }
        if (value.kind == ValueKind::MachineInstruction) {
            diagnostics_.error(
                value.location,
                "the GCC GIMPLE serializer does not represent machine "
                "instruction built-ins");
            return;
        }
        if (value.kind == ValueKind::PatchValue) {
            diagnostics_.error(
                value.location,
                "GCC's __GIMPLE parser has no inline-assembly "
                "statement for preserving $::patch materialization");
            return;
        }
        if (value.kind == ValueKind::Intrinsic) {
            switch (value.intrinsic) {
            case mir::IntrinsicOperation::UnsignedRoundedAverage:
            case mir::IntrinsicOperation::UnsignedSaturatingAdd:
            case mir::IntrinsicOperation::SignedFractionalMultiply:
            case mir::IntrinsicOperation::ByteSum:
            case mir::IntrinsicOperation::ByteDistanceSum:
            case mir::IntrinsicOperation::EqualByteCount:
            case mir::IntrinsicOperation::SignedPairProducts:
            case mir::IntrinsicOperation::SignExtendLow:
            case mir::IntrinsicOperation::SignExtendHigh:
            case mir::IntrinsicOperation::ZeroExtendLow:
            case mir::IntrinsicOperation::ZeroExtendHigh:
            case mir::IntrinsicOperation::TruncateLanes:
            case mir::IntrinsicOperation::SaturateSigned:
            case mir::IntrinsicOperation::SaturateSignedToUnsigned:
            case mir::IntrinsicOperation::SaturateUnsigned:
            case mir::IntrinsicOperation::ShiftNarrow:
            case mir::IntrinsicOperation::RoundShiftNarrow:
            case mir::IntrinsicOperation::SignedMultiplyHigh:
            case mir::IntrinsicOperation::UnsignedMultiplyHigh:
            case mir::IntrinsicOperation::SignedPairSum:
            case mir::IntrinsicOperation::UnsignedPairSum:
            case mir::IntrinsicOperation::LaneClz:
            case mir::IntrinsicOperation::LaneCtz:
            case mir::IntrinsicOperation::LanePopcount:
            case mir::IntrinsicOperation::LaneBswap:
            case mir::IntrinsicOperation::LaneRotateLeft:
            case mir::IntrinsicOperation::LaneRotateRight:
            case mir::IntrinsicOperation::PackMask:
            case mir::IntrinsicOperation::MaskedStore:
            case mir::IntrinsicOperation::PermuteLanes:
            case mir::IntrinsicOperation::SignedAbsoluteDifference:
            case mir::IntrinsicOperation::UnsignedAbsoluteDifference:
            case mir::IntrinsicOperation::SelectNonnegative:
                diagnostics_.error(value.location, "packed intrinsic requires the native backend");
                break;
            case mir::IntrinsicOperation::Memcpy:
            case mir::IntrinsicOperation::Memmove:
            case mir::IntrinsicOperation::Memset:
                diagnostics_.error(value.location, "memory intrinsic was not expanded");
                break;
            case mir::IntrinsicOperation::Expect:
                out_ << "  " << reference(value.id) << " = __builtin_expect ("
                     << reference(value.operands.front()) << ", "
                     << value.integer << ");\n";
                break;
            case mir::IntrinsicOperation::Assume:
                // Cross assumptions are intentionally unevaluated and carry
                // no runtime operand in MIR.  Its facts have already been
                // consumed by the Cross middle end.
                break;
            case mir::IntrinsicOperation::Unreachable:
            case mir::IntrinsicOperation::Trap: break;
            case mir::IntrinsicOperation::MachineNop:
                diagnostics_.error(
                    value.location,
                    "GCC GIMPLE serialization cannot preserve managed $::_nop");
                break;
            case mir::IntrinsicOperation::Sqrt:
            case mir::IntrinsicOperation::Fabs:
            case mir::IntrinsicOperation::Copysign:
            case mir::IntrinsicOperation::Fmin:
            case mir::IntrinsicOperation::Fmax: {
                out_ << "  " << reference(value.id) << " = "
                     << (floating_minmax(value.intrinsic) ? "cross_gimple_" : "__builtin_")
                     << floating_builtin(value.intrinsic, types_.bits(value.type))
                     << " (" << reference(value.operands.front());
                if (value.operands.size() == 2) {
                    out_ << ", " << reference(value.operands.back());
                }
                out_ << ");\n";
                break;
            }
            case mir::IntrinsicOperation::Clz:
            case mir::IntrinsicOperation::Ctz:
            case mir::IntrinsicOperation::Popcount:
            case mir::IntrinsicOperation::Bswap:
                diagnostics_.error(
                    value.location,
                    "the GCC GIMPLE serializer does not represent bit "
                    "intrinsics");
                break;
            }
            return;
        }
        if (value.kind == ValueKind::Select) {
            const auto condition = value.operands.at(0);
            const auto condition_type =
                function_.values.at(condition.value).type;
            out_ << "  " << auxiliary_reference(value.id) << " = "
                 << reference(condition) << " != " << zero(condition_type)
                 << ";\n"
                 << "  " << reference(value.id) << " = "
                 << auxiliary_reference(value.id) << " ? "
                 << reference(value.operands.at(1)) << " : "
                 << reference(value.operands.at(2)) << ";\n";
            return;
        }
        if (value.kind == ValueKind::Unary) {
            const auto operand = value.operands.front();
            if (const auto& wrapping = integer_temporaries_.at(value.id.value)) {
                const auto left = integer_temporary_reference(
                    value.id, "left", wrapping->left_version);
                const auto result = integer_temporary_reference(
                    value.id, "result", *wrapping->result_version);
                out_ << "  " << left << " = __VIEW_CONVERT <"
                     << types_.integer_domain_name(value.type, wrapping->domain)
                     << ">(" << reference(operand) << ");\n"
                     << "  " << result << " = -" << left << ";\n"
                     << "  " << reference(value.id) << " = __VIEW_CONVERT <"
                     << types_.name(value.type) << ">(" << result << ");\n";
                return;
            }
            out_ << "  " << reference(value.id) << " = ";
            if (value.unary == mir::UnaryOperation::IsZero) {
                out_ << reference(operand)
                     << " == " << zero(function_.values.at(operand.value).type);
            } else {
                out_ << (value.unary == mir::UnaryOperation::Negate ? "-" : "~")
                     << reference(operand);
            }
            out_ << ";\n";
            return;
        }
        if (value.kind == ValueKind::Cast) {
            const auto operand = reference(value.operands.front());
            out_ << "  " << reference(value.id) << " = ";
            if (value.cast == mir::CastOperation::Reinterpret) {
                out_ << "__VIEW_CONVERT <" << types_.name(value.type) << ">("
                     << operand << ')';
            } else {
                out_ << '(' << types_.name(value.type) << ") " << operand;
            }
            out_ << ";\n";
            return;
        }
        if (value.kind == ValueKind::Binary) {
            const auto left = value.operands.at(0);
            const auto right = value.operands.at(1);
            const auto operand_type = function_.values.at(left.value).type;
            if (value.binary == mir::BinaryOperation::RotateLeft ||
                value.binary == mir::BinaryOperation::RotateRight) {
                out_ << "  " << reference(value.id) << " = cross_gimple_"
                     << (value.binary == mir::BinaryOperation::RotateLeft
                             ? "rotl_" : "rotr_")
                     << operand_type.value << " (" << reference(left)
                     << ", " << reference(right) << ");\n";
                return;
            }
            const auto& integer_temporary =
                integer_temporaries_.at(value.id.value);
            if (integer_temporary) {
                const auto domain_type = types_.integer_domain_name(
                    operand_type, integer_temporary->domain);
                const auto left_reference = integer_temporary_reference(
                    value.id, "left", integer_temporary->left_version);
                out_ << "  " << left_reference << " = __VIEW_CONVERT <"
                     << domain_type << ">(" << reference(left) << ");\n";
                std::string right_reference = reference(right);
                if (integer_temporary->right_version) {
                    right_reference = integer_temporary_reference(
                        value.id, "right", *integer_temporary->right_version);
                    out_ << "  " << right_reference << " = __VIEW_CONVERT <"
                         << types_.integer_domain_name(
                                function_.values.at(right.value).type,
                                integer_temporary->domain)
                         << ">(" << reference(right) << ");\n";
                }
                if (comparison(value.binary)) {
                    out_ << "  " << auxiliary_reference(value.id) << " = "
                         << left_reference << ' '
                         << binary_operator(value.binary) << ' '
                         << right_reference << ";\n"
                         << "  " << reference(value.id) << " = ";
                    if (types_.is_vector(operand_type)) {
                        out_ << "__VIEW_CONVERT <" << types_.name(value.type)
                             << ">(" << auxiliary_reference(value.id) << ')';
                    } else {
                        out_ << '(' << types_.name(value.type) << ") "
                             << auxiliary_reference(value.id);
                    }
                    out_ << ";\n";
                    return;
                }
                const auto result_reference = integer_temporary_reference(
                    value.id, "result", *integer_temporary->result_version);
                out_ << "  " << result_reference << " = " << left_reference
                     << ' ' << binary_operator(value.binary) << ' '
                     << right_reference << ";\n"
                     << "  " << reference(value.id) << " = __VIEW_CONVERT <"
                     << types_.name(value.type) << ">(" << result_reference
                     << ");\n";
                return;
            }
            const bool floating_divide =
                types_.is_floating(operand_type) &&
                (value.binary == mir::BinaryOperation::SignedDivide ||
                 value.binary == mir::BinaryOperation::UnsignedDivide);
            if (floating_divide) {
                // GCC's experimental GIMPLE parser maps '/' to
                // TRUNC_DIV_EXPR even for floating modes.  A normal-C
                // always-inline shim enters GCC as RDIV_EXPR and is inlined
                // before both requested start points.
                out_ << "  " << reference(value.id) << " = "
                     << "cross_gimple_fdiv_" << operand_type.value << " ("
                     << reference(left) << ", " << reference(right) << ");\n";
                return;
            }
            if (!comparison(value.binary)) {
                out_ << "  " << reference(value.id) << " = " << reference(left)
                     << ' ' << binary_operator(value.binary) << ' '
                     << reference(right) << ";\n";
                return;
            }
            out_ << "  " << auxiliary_reference(value.id) << " = "
                 << reference(left) << ' ' << binary_operator(value.binary)
                 << ' ' << reference(right) << ";\n"
                 << "  " << reference(value.id) << " = ";
            if (types_.is_vector(operand_type)) {
                out_ << "__VIEW_CONVERT <" << types_.name(value.type) << ">("
                     << auxiliary_reference(value.id) << ')';
            } else {
                out_ << '(' << types_.name(value.type) << ") "
                     << auxiliary_reference(value.id);
            }
            out_ << ";\n";
            return;
        }
    }

    // Outside a manual interface an `out`/`inout` parameter's MIR value is
    // its transport pointer, and MIR performs the copy-in and copy-out.
    bool transport_pointer(const hir::Parameter& parameter) const {
        return parameter.mode != ParameterMode::In &&
               !hir::manual_interface(entity_);
    }

    void emit_parameter_copyout(mir::BlockId block) {
        for (std::size_t index = 0; index < entity_.parameters.size();
             ++index) {
            const auto& parameter = entity_.parameters[index];
            if (parameter.mode == ParameterMode::In ||
                transport_pointer(parameter)) {
                continue;
            }
            const auto expected_name = "$param." + std::to_string(index);
            const auto slot =
                std::find_if(function_.slots.begin(), function_.slots.end(),
                             [&](const mir::ManagedSlot& candidate) {
                                 return candidate.name == expected_name;
                             });
            if (slot == function_.slots.end()) {
                diagnostics_.error(parameter.location,
                                   "managed output parameter has no cell");
                continue;
            }
            const auto temporary =
                std::find_if(copyouts_.begin(), copyouts_.end(),
                             [&](const CopyoutTemporary& candidate) {
                                 return candidate.block == block &&
                                        candidate.parameter == index;
                             });
            if (temporary == copyouts_.end()) {
                diagnostics_.error(
                    parameter.location,
                    "managed output parameter has no GIMPLE copyout temporary");
                continue;
            }
            const auto& type = hir_.type(parameter.type);
            out_ << "  " << copyout_reference(*temporary) << " = "
                 << memory_reference(parameter.type, '&' + slot_name(slot->id),
                                     0, slot->is_volatile)
                 << ";\n  "
                 << memory_reference(parameter.type,
                                     "arg" + std::to_string(index), 0,
                                     type.is_volatile)
                 << " = " << copyout_reference(*temporary) << ";\n";
        }
    }

    void emit_block(const mir::ManagedBlock& block) {
        out_ << '\n' << block_definition(block.id) << ":\n";
        for (const auto id : block.values) {
            const auto& value = function_.values.at(id.value);
            if (value.kind == mir::ValueKind::Phi) emit_phi(value);
        }
        for (const auto id : block.values) {
            emit_value(function_.values.at(id.value));
        }
        const auto& terminator = block.terminator;
        switch (terminator.kind) {
        case mir::TerminatorKind::Return:
            emit_parameter_copyout(block.id);
            out_ << "  return";
            if (terminator.value) out_ << ' ' << reference(*terminator.value);
            out_ << ";\n";
            break;
        case mir::TerminatorKind::Branch:
            out_ << "  goto " << block_name(terminator.successors.front())
                 << ";\n";
            break;
        case mir::TerminatorKind::ConditionalBranch: {
            const auto condition = *terminator.value;
            out_ << "  if (" << reference(condition)
                 << " != " << zero(function_.values.at(condition.value).type)
                 << ")\n"
                 << "    goto " << block_name(terminator.successors.at(0))
                 << ";\n  else\n    goto "
                 << block_name(terminator.successors.at(1)) << ";\n";
            break;
        }
        case mir::TerminatorKind::IndirectBranch:
            diagnostics_.error(
                terminator.location,
                "GCC's __GIMPLE parser cannot represent an indirect goto");
            break;
        case mir::TerminatorKind::Unreachable:
            out_ << "  __builtin_unreachable ();\n";
            break;
        case mir::TerminatorKind::Trap: out_ << "  __builtin_trap ();\n"; break;
        case mir::TerminatorKind::None:
            diagnostics_.error(
                terminator.location,
                "GIMPLE serializer found an unterminated MIR block");
            break;
        }
    }

    const hir::Module& hir_;
    const mir::ManagedFunction& function_;
    Diagnostics& diagnostics_;
    TypeEmitter& types_;
    GimpleStart start_;
    const hir::Function& entity_;
    std::vector<unsigned> auxiliary_;
    std::vector<std::vector<Temporary>> temporaries_;
    std::vector<std::optional<IntegerDomainTemporary>> integer_temporaries_;
    unsigned next_version_;
    std::vector<CopyoutTemporary> copyouts_;
    std::ostringstream out_;
};

class ModuleEmitter {
public:
    ModuleEmitter(const CompilerOptions& options, Diagnostics& diagnostics,
                  const codegen::ModuleView& module, GimpleStart start)
        : options_(options), diagnostics_(diagnostics), hir_(module.hir()),
          data_(module.data()), managed_(module.managed()),
          raw_assembly_(module.raw_assembly()),
          types_(hir_, target_for_triple(options.target), diagnostics),
          start_(start) {}

    std::string run() {
        for (const auto& label : hir_.labels) {
            if (!label.is_global || !label.definition ||
                raw_assembly_.owns(label.owner)) {
                continue;
            }
            diagnostics_.error(
                label.location,
                "GIMPLE serialization cannot define an externally named global label");
            return {};
        }
        std::ostringstream out;
        out << "/* Cross language 0.9: experimental GCC __GIMPLE bridge.\n"
               "   Compile this file with GCC -fgimple. */\n\n";
        collect_required_types();
        types_.emit(out);
        emit_rotate_helpers(out);
        emit_floating_division_helpers(out);
        emit_minmax_helpers(out);
        emit_atomic_update_helpers(out);
        emit_indirect_call_helpers(out);
        emit_function_declarations(out);
        emit_object_declarations(out);
        emit_object_definitions(out);
        if (!raw_assembly_.module_assembly.empty()) {
            out << "__asm__(" << c_string(raw_assembly_.module_assembly)
                << ");\n\n";
        }
        for (const auto& function : hir_.functions) {
            if (!function.definition || raw_assembly_.owns(function.id) ||
                function.ownership == hir::BodyOwnership::Discarded) {
                continue;
            }
            const auto* body = managed_.find(function.id);
            if (!body) {
                diagnostics_.error(
                    function.location,
                    "GIMPLE serializer received a function without "
                    "managed MIR ownership");
                continue;
            }
            out << definition_attributes(function)
                << FunctionEmitter(hir_, *body, options_, diagnostics_, types_,
                                   start_)
                       .run();
        }
        return out.str();
    }

private:
    void collect_required_types() {
        for (const auto& function : hir_.functions) {
            types_.require(function.result_type);
            for (const auto& parameter : function.parameters) {
                types_.require(parameter.type);
            }
            for (const auto& binding : function.variadic_bindings) {
                types_.require(binding.type);
            }
        }
        for (const auto& object : data_.objects) {
            if (object.initializer != data::InitializerKind::Aggregate)
                types_.require(object.type);
        }
        for (const auto& function : managed_.functions) {
            types_.require(function.result_type);
            for (const auto& slot : function.slots) {
                types_.require(slot.type);
            }
            for (const auto& value : function.values) {
                types_.require(value.type);
                if (value.call_signature) {
                    types_.require(*value.call_signature);
                }
                for (const auto& argument : value.call_arguments) {
                    types_.require(argument.type);
                }
            }
        }
    }

    void emit_rotate_helpers(std::ostringstream& out) const {
        struct UsedType {
            hir::TypeId type;
            bool left{};
            bool right{};
        };
        std::vector<UsedType> used;
        for (const auto& function : managed_.functions) {
            for (const auto& value : function.values) {
                if (value.kind != mir::ValueKind::Binary ||
                    (value.binary != mir::BinaryOperation::RotateLeft &&
                     value.binary != mir::BinaryOperation::RotateRight) ||
                    value.operands.empty()) {
                    continue;
                }
                const auto type =
                    function.values.at(value.operands.front().value).type;
                auto found = std::find_if(
                    used.begin(), used.end(), [&](const UsedType& candidate) {
                        return candidate.type == type;
                    });
                if (found == used.end()) {
                    used.push_back({type});
                    found = used.end() - 1;
                }
                if (value.binary == mir::BinaryOperation::RotateLeft) {
                    found->left = true;
                } else {
                    found->right = true;
                }
            }
        }
        std::sort(used.begin(), used.end(),
                  [](const UsedType& left, const UsedType& right) {
                      return left.type.value < right.type.value;
                  });
        for (const auto& entry : used) {
            const auto type = types_.name(entry.type);
            const auto domain = types_.integer_domain_name(
                entry.type, IntegerDomain::Unsigned);
            const auto bits = types_.bits(entry.type);
            const auto emit = [&](std::string_view name, bool left) {
                out << "static __attribute__((always_inline, artificial)) "
                       "inline "
                    << type << " cross_gimple_" << name << '_'
                    << entry.type.value << '(' << type << " value, " << type
                    << " amount) { " << domain << " bits_value = ("
                    << domain << ") value; " << domain << " count = ("
                    << domain << ") amount & " << (bits - 1U) << "; return ("
                    << type << ") ((bits_value " << (left ? "<<" : ">>")
                    << " count) | (bits_value " << (left ? ">>" : "<<")
                    << " ((0 - count) & " << (bits - 1U) << "))); }\n";
            };
            if (entry.left) emit("rotl", true);
            if (entry.right) emit("rotr", false);
        }
        if (!used.empty()) out << '\n';
    }

    // A general read-modify-write retries from the bits observed by the
    // failed compare-exchange. The address and RHS are evaluated once.
    void emit_atomic_update_helpers(std::ostringstream& out) const {
        std::set<std::string> emitted;
        for (const auto& function : managed_.functions) {
            for (const auto& value : function.values) {
                if (value.kind != mir::ValueKind::Atomic ||
                    value.atomic != mir::AtomicOperation::FetchUpdate) continue;
                const auto name = atomic_update_helper(value);
                if (!emitted.insert(name).second) continue;
                const auto type = types_.name(value.type);
                const auto bytes = types_.bytes(value.type);
                const auto bits = types_.integer_domain_name(value.type, IntegerDomain::Unsigned);
                const auto domain = integer_domain(value.binary, true);
                auto operand = type;
                if (!types_.is_floating(value.type) && domain != IntegerDomain::None) {
                    operand = types_.integer_domain_name(value.type, domain);
                    // C promotes narrow operands to signed int before multiplying.
                    if (value.binary == mir::BinaryOperation::Multiply && bytes < 4)
                        operand = "unsigned int";
                }
                out << "static __attribute__((always_inline, artificial)) inline "
                    << type << ' ' << name << "(volatile void *p, " << type
                    << " rhs, int order, int failure) {\n"
                    << "  union { " << type << " value; " << bits << " bits; } old, next;\n"
                    << "  old.bits = __atomic_load_" << bytes << "(p, 0);\n"
                    << "  do { next.value = (" << operand << ")old.value "
                    << binary_operator(value.binary) << " (" << operand << ")rhs; }\n"
                    << "  while (!__atomic_compare_exchange_" << bytes
                    << "(p, &old.bits, next.bits, 0, order, failure));\n"
                    << "  return old.value;\n}\n";
            }
        }
    }

    void emit_indirect_call_helpers(std::ostringstream& out) const {
        std::set<std::string> emitted;
        for (const auto& function : managed_.functions) {
            for (const auto& call : function.values) {
                if (call.kind != mir::ValueKind::Call || call.callee ||
                    !call.call_signature) continue;
                const auto helper = indirect_call_helper(call);
                if (!emitted.insert(helper).second) continue;
                const auto id = *call.call_signature;
                const auto& signature = *hir_.type(id).function;
                out << "static __attribute__((always_inline, artificial)) inline "
                    << types_.name(signature.result_type) << ' ' << helper << '('
                    << types_.name(id) << " *target";
                for (std::size_t i = 0; i < call.call_arguments.size(); ++i) {
                    out << ", ";
                    if (i < signature.parameters.size()) {
                        const auto& parameter = signature.parameters[i];
                        out << types_.parameter_name(parameter);
                        if (parameter_cell(parameter)) out << " *";
                    } else {
                        out << types_.name(call.call_arguments[i].type);
                    }
                    out << " arg" << i;
                }
                out << ") { " << (types_.is_void(signature.result_type) ? "" : "return ")
                    << "target(";
                for (std::size_t i = 0; i < call.call_arguments.size(); ++i) {
                    out << (i == 0 ? "" : ", ") << "arg" << i;
                }
                out << "); }\n";
            }
        }
        if (!emitted.empty()) out << '\n';
    }

    // C fmin/fmax may choose either equal zero or quiet a signaling NaN.
    // Use them only for unequal numbers, preserving the selected operand otherwise.
    void emit_minmax_helpers(std::ostringstream& out) const {
        std::set<std::string> emitted;
        for (const auto& function : managed_.functions) {
            for (const auto& value : function.values) {
                if (value.kind != mir::ValueKind::Intrinsic ||
                    !floating_minmax(value.intrinsic)) continue;
                const auto name = floating_builtin(value.intrinsic, types_.bits(value.type));
                if (!emitted.insert(name).second) continue;
                const auto type = types_.name(value.type);
                out << "static __attribute__((always_inline, artificial)) inline "
                    << type << " cross_gimple_" << name << '(' << type << " a, "
                    << type << " b) { if (a != a) return b; "
                    << "if (b != b || a == b) return a; return __builtin_"
                    << name << "(a, b); }\n";
            }
        }
    }

    void emit_floating_division_helpers(std::ostringstream& out) const {
        std::vector<hir::TypeId> types;
        for (const auto& function : managed_.functions) {
            for (const auto& value : function.values) {
                if (value.kind != mir::ValueKind::Binary ||
                    (value.binary != mir::BinaryOperation::SignedDivide &&
                     value.binary != mir::BinaryOperation::UnsignedDivide) ||
                    value.operands.empty()) {
                    continue;
                }
                const auto type =
                    function.values.at(value.operands.front().value).type;
                if (!types_.is_floating(type) ||
                    std::find(types.begin(), types.end(), type) !=
                        types.end()) {
                    continue;
                }
                types.push_back(type);
            }
        }
        std::sort(types.begin(), types.end(),
                  [](hir::TypeId left, hir::TypeId right) {
                      return left.value < right.value;
                  });
        for (const auto type : types) {
            out << "static __attribute__((always_inline, artificial)) inline "
                << types_.name(type) << " cross_gimple_fdiv_" << type.value
                << '(' << types_.name(type) << " left, " << types_.name(type)
                << " right) { return left / right; }\n";
        }
        if (!types.empty()) out << '\n';
    }

    const AbiEntry* abi(const hir::Function& function) const {
        const auto* target = target_for_triple(options_.target);
        const auto* result = target ? find_abi(*target, function.abi) : nullptr;
        if (!result) {
            diagnostics_.error(function.location,
                               "GIMPLE serializer has no selected ABI model");
        }
        return result;
    }

    // The calling convention is part of a GCC function type, so a definition
    // repeats its declaration's attribute.
    std::string definition_attributes(const hir::Function& function) const {
        const auto* target = target_for_triple(options_.target);
        const auto* entry = target ? find_abi(*target, function.abi) : nullptr;
        return entry && !entry->gcc_calling_attribute.empty()
                   ? "__attribute__((" + entry->gcc_calling_attribute + ")) "
                   : std::string{};
    }

    std::string function_attributes(const hir::Function& function) const {
        std::vector<std::string> attributes;
        if (const auto* entry = abi(function);
            entry && !entry->gcc_calling_attribute.empty()) {
            attributes.push_back(entry->gcc_calling_attribute);
        }
        if (function.section) {
            attributes.push_back("section(" + c_string(*function.section) +
                                 ')');
        }
        if (function.minimum_alignment > 1) {
            attributes.push_back("aligned(" +
                                 std::to_string(function.minimum_alignment) +
                                 ')');
        }
        if (function.weak) attributes.emplace_back("weak");
        if (function.alias_target) {
            attributes.push_back("alias(" +
                                 c_string(*function.alias_target) + ')');
        }
        if (function.weakref_target) attributes.emplace_back("weak");
        if (function.visibility != hir::SymbolVisibility::Default) {
            attributes.push_back(
                "visibility(" +
                c_string(visibility_name(function.visibility)) + ')');
        }
        constexpr std::string_view markers[] = {
            "always_inline", "cold", "hot",    "noinline",           "noreturn",
            "returns_twice", "used", "retain", "no_stack_protector",
        };
        for (const auto marker : markers) {
            if (has_attribute(function, marker)) {
                attributes.emplace_back(marker);
            }
        }
        // GCC's retain does not keep an unreferenced definition by itself.
        if (function.retain && !function.used) attributes.emplace_back("used");
        for (const auto& name : function.no_sanitize) {
            attributes.push_back("no_sanitize(" + c_string(name) + ')');
        }
        if (attributes.empty()) return {};
        std::string result = " __attribute__((";
        for (std::size_t index = 0; index < attributes.size(); ++index) {
            if (index != 0) result += ", ";
            result += attributes[index];
        }
        return result + "))";
    }

    void emit_function_parameters(std::ostringstream& out,
                                  const hir::Function& function) const {
        for (std::size_t index = 0; index < function.parameters.size();
             ++index) {
            if (index != 0) out << ", ";
            const auto& parameter = function.parameters[index];
            out << types_.parameter_name(parameter);
            if (parameter_cell(parameter)) out << " *";
            out << " arg" << index;
        }
        if (function.variadic) {
            if (!function.parameters.empty()) out << ", ";
            out << "...";
        } else if (function.parameters.empty()) {
            out << "void";
        }
    }

    void emit_function_declarations(std::ostringstream& out) const {
        for (const auto& function : hir_.functions) {
            if (function.ownership == hir::BodyOwnership::Discarded) continue;
            const bool internal_definition =
                function.linkage != Linkage::Global && function.definition &&
                !raw_assembly_.owns(function.id);
            out << (internal_definition ? "static " : "extern ")
                << types_.name(function.result_type) << ' '
                << function_identifier(function.id) << '(';
            emit_function_parameters(out, function);
            out << ") __asm__(" << c_string(function.link_symbol) << ')'
                << function_attributes(function) << ";\n";
        }
        if (!hir_.functions.empty()) out << '\n';
    }

    std::string object_prefix(const data::Object& object,
                              const hir::Object& entity,
                              bool declaration,
                              bool assembly_owned = false) const {
        std::string result;
        if (declaration) {
            result += assembly_owned || entity.linkage == Linkage::Global
                          ? "extern "
                          : "static ";
        } else if (entity.linkage != Linkage::Global) {
            result += "static ";
        }
        if (object.is_thread_local) result += "__thread ";
        if (object.read_only) result += "const ";
        return result;
    }

    std::string object_attributes(const data::Object& object,
                                  const hir::Object& entity) const {
        std::vector<std::string> attributes;
        const auto placed = data::data_base_section(
            entity,
            object.initializer == data::InitializerKind::Zero &&
                !object.read_only && !options_.zero_init_in_data,
            options_.data_sections || object.retain, options_);
        if (entity.section || placed) {
            attributes.push_back(
                "section(" +
                c_string(entity.section ? *entity.section : *placed) + ')');
        } else if (object.initializer == data::InitializerKind::Uninitialized) {
            attributes.emplace_back("section(\".noinit\")");
        }
        attributes.push_back("aligned(" + std::to_string(object.alignment) +
                             ')');
        if (object.used || object.retain) attributes.emplace_back("used");
        if (object.retain) attributes.emplace_back("retain");
        if (entity.weak) attributes.emplace_back("weak");
        if (entity.alias_target) {
            attributes.push_back("alias(" +
                                 c_string(*entity.alias_target) + ')');
        }
        if (entity.weakref_target) attributes.emplace_back("weak");
        if (entity.visibility != hir::SymbolVisibility::Default) {
            attributes.push_back(
                "visibility(" +
                c_string(visibility_name(entity.visibility)) + ')');
        }
        if (object.is_thread_local) {
            const auto model =
                object.tls_model.empty()
                    ? (entity.linkage == Linkage::Global ? "initial-exec"
                                                         : "local-exec")
                    : object.tls_model;
            attributes.push_back("tls_model(" + c_string(model) + ')');
        }
        std::string result = " __attribute__((";
        for (std::size_t index = 0; index < attributes.size(); ++index) {
            if (index != 0) result += ", ";
            result += attributes[index];
        }
        return result + "))";
    }

    std::string object_storage_type(const data::Object& object) const {
        if (object.initializer == data::InitializerKind::Aggregate)
            return "struct cross_image_" + std::to_string(object.source.value);
        return types_.storage_name(object.type);
    }

    void emit_object_declarations(std::ostringstream& out) {
        for (const auto& object : data_.objects) {
            const auto& entity = hir_.object(object.source);
            if (object.initializer == data::InitializerKind::Aggregate) {
                out << object_storage_type(object) << " { "
                    << aggregate_image(object, true) << "} __attribute__((packed));\n";
            }
            out << object_prefix(
                       object, entity, true,
                       raw_assembly_.owns(object.source))
                << object_storage_type(object) << ' '
                << object_identifier(object.source) << " __asm__("
                << c_string(entity.link_symbol) << ')'
                << object_attributes(object, entity) << ";\n";
        }
        if (!data_.objects.empty()) out << '\n';
    }

    std::string floating_initializer(const data::Object& object) {
        const auto& type = hir_.type(object.type);
        std::ostringstream out;
        out << std::hexfloat;
        if (type.kind == hir::Type::Kind::Builtin &&
            (type.builtin == BuiltinType::F32 ||
             (type.builtin == BuiltinType::Fptr && object.size == 4))) {
            out << std::bit_cast<float>(
                       static_cast<std::uint32_t>(object.bits.low))
                << 'f';
            return out.str();
        }
        if (type.kind == hir::Type::Kind::Builtin &&
            (type.builtin == BuiltinType::F64 ||
             (type.builtin == BuiltinType::Fptr && object.size == 8))) {
            out << std::bit_cast<double>(object.bits.low);
            return out.str();
        }
        diagnostics_.error(object.location,
                           "GCC GIMPLE serialization currently supports exact "
                           "f32/f64 static initializers only");
        return "0.0";
    }

    std::string address_initializer(const data::AddressConstant& address,
                                    const SourceLocation& location) {
        std::string target;
        if (address.kind == data::AddressKind::Object && address.object) {
            target = '&' + object_identifier(*address.object);
        } else if (address.kind == data::AddressKind::Function &&
                   address.function) {
            target = '&' + function_identifier(*address.function);
        } else if (address.kind == data::AddressKind::Label) {
            diagnostics_.error(
                location,
                "GCC GIMPLE serialization cannot place a local-label "
                "address in static data");
            return "0";
        } else {
            diagnostics_.error(location,
                               "data IR address constant has no target");
            return "0";
        }
        if (address.addend != 0) {
            const auto addend = static_cast<std::uint64_t>(address.addend);
            target = "((unsigned char *)" + target +
                     (address.addend > 0 ? " + " : " - ") +
                     std::to_string(address.addend < 0 ? 0 - addend : addend) + ')';
        }
        return target;
    }

    // Keep the Data IR byte image in target order. Each relocation occupies
    // an unaligned pointer field; __MEM accesses retain their MIR value type.
    std::string aggregate_image(const data::Object& object, bool declaration) {
        std::ostringstream out;
        std::size_t offset = 0;
        auto bytes_to = [&](std::size_t end) {
            if (offset == end) return;
            if (declaration) {
                out << "unsigned char bytes" << offset << '[' << end - offset << "]; ";
            } else {
                out << '{';
                for (auto i = offset; i < end; ++i) {
                    if (i != offset) out << ", ";
                    out << static_cast<unsigned>(object.bytes[i]);
                }
                out << "}, ";
            }
            offset = end;
        };
        for (const auto& relocation : object.relocations) {
            bytes_to(relocation.offset);
            if (relocation.size * 8 != data_.address_bits) {
                diagnostics_.error(object.location,
                                   "GCC GIMPLE requires a pointer-sized static relocation");
                return {};
            }
            if (declaration) {
                out << "void *address" << offset << "; ";
            } else {
                out << "(void *) " << address_initializer(relocation.address, object.location)
                    << ", ";
            }
            offset += relocation.size;
        }
        bytes_to(object.bytes.size());
        return out.str();
    }

    std::string initializer(const data::Object& object) {
        switch (object.initializer) {
        case data::InitializerKind::Declaration:
        case data::InitializerKind::Uninitialized: return {};
        case data::InitializerKind::Zero: return "{0}";
        case data::InitializerKind::Integer:
            if (object.bits.high != 0) {
                diagnostics_.error(object.location,
                                   "GCC GIMPLE serialization does not yet "
                                   "materialize a nonzero high "
                                   "half of an i128/u128 static initializer");
                return "0";
            }
            return '(' + types_.name(object.type) + ") " +
                   std::to_string(object.bits.low) +
                   (object.bits.low > 0x7fffffffffffffffULL ? "ULL" : "");
        case data::InitializerKind::Floating:
            return floating_initializer(object);
        case data::InitializerKind::Address:
            return '(' + types_.name(object.type) + ") " +
                   address_initializer(*object.address, object.location);
        case data::InitializerKind::Bytes: {
            std::string result = "{";
            for (std::size_t index = 0; index < object.bytes.size(); ++index) {
                if (index != 0) result += ", ";
                result += std::to_string(
                    static_cast<unsigned>(object.bytes[index]));
            }
            return result + '}';
        }
        case data::InitializerKind::Aggregate:
            return "{ " + aggregate_image(object, false) + "}";
        }
        return "{0}";
    }

    void emit_object_definitions(std::ostringstream& out) {
        for (const auto& object : data_.objects) {
            if (raw_assembly_.owns(object.source) ||
                object.initializer == data::InitializerKind::Declaration) {
                continue;
            }
            const auto& entity = hir_.object(object.source);
            out << object_prefix(object, entity, false)
                << object_storage_type(object) << ' '
                << object_identifier(object.source)
                << object_attributes(object, entity);
            const auto value = initializer(object);
            if (!value.empty()) out << " = " << value;
            out << ";\n";
        }
        if (!data_.objects.empty()) out << '\n';
    }

    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    const hir::Module& hir_;
    const data::Module& data_;
    const mir::ManagedModule& managed_;
    const mir::AssemblyBundle& raw_assembly_;
    TypeEmitter types_;
    GimpleStart start_;
};

} // namespace

GimpleTextSerializer::GimpleTextSerializer(const CompilerOptions& options,
                                           Diagnostics& diagnostics,
                                           GimpleStart start)
    : options_(options), diagnostics_(diagnostics), start_(start) {
}

std::string GimpleTextSerializer::serialize(const codegen::ModuleView& module) {
    return ModuleEmitter(options_, diagnostics_, module, start_).run();
}

} // namespace cross::debug
