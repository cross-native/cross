// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/debug_info.hpp"
#include "middle/machine_ir.hpp"
#include "middle/mir_share.hpp"

#include "model/model.hpp"
#include "target/assembly_format.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace cross::native {
namespace {

// DWARF 5 encodings used below.
namespace dw {
constexpr unsigned tag_array_type = 0x01;
constexpr unsigned tag_enumeration_type = 0x04;
constexpr unsigned tag_formal_parameter = 0x05;
constexpr unsigned tag_lexical_block = 0x0b;
constexpr unsigned tag_member = 0x0d;
constexpr unsigned tag_typedef = 0x16;
constexpr unsigned tag_pointer_type = 0x0f;
constexpr unsigned tag_compile_unit = 0x11;
constexpr unsigned tag_structure_type = 0x13;
constexpr unsigned tag_subroutine_type = 0x15;
constexpr unsigned tag_union_type = 0x17;
constexpr unsigned tag_unspecified_parameters = 0x18;
constexpr unsigned tag_inlined_subroutine = 0x1d;
constexpr unsigned tag_subrange_type = 0x21;
constexpr unsigned tag_base_type = 0x24;
constexpr unsigned tag_const_type = 0x26;
constexpr unsigned tag_enumerator = 0x28;
constexpr unsigned tag_subprogram = 0x2e;
constexpr unsigned tag_variable = 0x34;
constexpr unsigned tag_volatile_type = 0x35;
constexpr unsigned tag_restrict_type = 0x37;
constexpr unsigned tag_namespace = 0x39;
constexpr unsigned tag_atomic_type = 0x47;

constexpr unsigned tag_call_site = 0x48;
constexpr unsigned tag_call_site_parameter = 0x49;
constexpr unsigned at_call_all_calls = 0x7a;
constexpr unsigned at_call_pc = 0x81;
constexpr unsigned at_call_tail_call = 0x82;
constexpr unsigned at_call_return_pc = 0x7d;
constexpr unsigned at_call_value = 0x7e;
constexpr unsigned at_call_origin = 0x7f;
constexpr unsigned at_location = 0x02;
constexpr unsigned at_name = 0x03;
constexpr unsigned at_byte_size = 0x0b;
constexpr unsigned at_bit_size = 0x0d;
constexpr unsigned at_stmt_list = 0x10;
constexpr unsigned at_low_pc = 0x11;
constexpr unsigned at_entry_pc = 0x52;
constexpr unsigned at_high_pc = 0x12;
constexpr unsigned at_language = 0x13;
constexpr unsigned at_comp_dir = 0x1b;
constexpr unsigned at_const_value = 0x1c;
constexpr unsigned at_inline = 0x20;
constexpr unsigned at_producer = 0x25;
constexpr unsigned at_abstract_origin = 0x31;
constexpr unsigned at_count = 0x37;
constexpr unsigned at_data_member_location = 0x38;
constexpr unsigned at_decl_file = 0x3a;
constexpr unsigned at_decl_line = 0x3b;
constexpr unsigned at_declaration = 0x3c;
constexpr unsigned at_encoding = 0x3e;
constexpr unsigned at_external = 0x3f;
constexpr unsigned at_frame_base = 0x40;
constexpr unsigned at_type = 0x49;
constexpr unsigned at_ranges = 0x55;
constexpr unsigned at_call_column = 0x57;
constexpr unsigned at_call_file = 0x58;
constexpr unsigned at_call_line = 0x59;
constexpr unsigned at_data_bit_offset = 0x6b;
constexpr unsigned at_endianity = 0x65;
constexpr unsigned at_linkage_name = 0x6e;
constexpr unsigned at_gnu_vector = 0x2107;

constexpr unsigned form_addr = 0x01;
constexpr unsigned form_data2 = 0x05;
constexpr unsigned form_data4 = 0x06;
constexpr unsigned form_block1 = 0x0a;
constexpr unsigned form_data1 = 0x0b;
constexpr unsigned form_sdata = 0x0d;
constexpr unsigned form_strp = 0x0e;
constexpr unsigned form_udata = 0x0f;
constexpr unsigned form_ref4 = 0x13;
constexpr unsigned form_sec_offset = 0x17;
constexpr unsigned form_exprloc = 0x18;
constexpr unsigned at_artificial = 0x34;
constexpr unsigned form_flag_present = 0x19;

constexpr unsigned ate_address = 0x01;
constexpr unsigned ate_boolean = 0x02;
constexpr unsigned ate_float = 0x04;
constexpr unsigned ate_signed = 0x05;
constexpr unsigned ate_signed_char = 0x06;
constexpr unsigned ate_unsigned = 0x07;
constexpr unsigned ate_unsigned_char = 0x08;

constexpr unsigned ut_compile = 0x01;
constexpr unsigned inl_inlined = 0x01;
constexpr unsigned lang_c_plus_plus_14 = 0x21;
constexpr unsigned op_addr = 0x03;
constexpr unsigned op_const4u = 0x0c;
constexpr unsigned op_const8u = 0x0e;
constexpr unsigned op_deref = 0x06;
constexpr unsigned op_constu = 0x10;
constexpr unsigned op_consts = 0x11;
constexpr unsigned op_and = 0x1a;
constexpr unsigned op_minus = 0x1c;
constexpr unsigned op_mul = 0x1e;
constexpr unsigned op_or = 0x21;
constexpr unsigned op_plus = 0x22;
constexpr unsigned op_xor = 0x27;
constexpr unsigned op_shl = 0x24;
constexpr unsigned op_bra = 0x28;
constexpr unsigned op_eq = 0x29;
constexpr unsigned op_skip = 0x2f;
constexpr unsigned op_lit1 = 0x31;
constexpr unsigned op_lit31 = 0x4f;
constexpr unsigned op_regval_type = 0xa5;
constexpr unsigned op_convert = 0xa8;
constexpr unsigned op_reg0 = 0x50;
constexpr unsigned op_breg0 = 0x70;
constexpr unsigned op_deref_size = 0x94;
constexpr unsigned op_piece = 0x93;
constexpr unsigned op_entry_value = 0xa3;
constexpr unsigned op_regx = 0x90;
constexpr unsigned op_fbreg = 0x91;
constexpr unsigned op_bregx = 0x92;
constexpr unsigned op_form_tls_address = 0x9b;
constexpr unsigned op_call_frame_cfa = 0x9c;
constexpr unsigned op_stack_value = 0x9f;
constexpr unsigned lle_end_of_list = 0x00;
constexpr unsigned lle_start_length = 0x08;
constexpr unsigned rle_end_of_list = 0x00;
constexpr unsigned rle_start_length = 0x07;
} // namespace dw

struct Attribute {
    unsigned name{};
    unsigned form{};
    // Directive lines that encode the value; empty for a present flag.
    std::string value;
};

struct Die {
    unsigned tag{};
    std::vector<Attribute> attributes;
    std::vector<Die> children;
    // Defined at the entry when another entry refers to it.
    std::string label{};
};

} // namespace

namespace {

std::string assembly_string(std::string_view text) {
    static constexpr char digits[] = "01234567";
    std::string result = "\"";
    for (const char character : text) {
        const auto byte = static_cast<unsigned char>(character);
        if (character == '"' || character == '\\') {
            result += '\\';
            result += character;
        } else if (byte < 0x20 || byte >= 0x7f) {
            result += '\\';
            result += digits[byte >> 6];
            result += digits[(byte >> 3) & 7];
            result += digits[byte & 7];
        } else {
            result += character;
        }
    }
    return result + '"';
}

// Splits a qualified name at the `::` separators outside generic arguments.
std::vector<std::string> name_components(std::string_view name) {
    std::vector<std::string> result;
    int depth = 0;
    std::size_t begin = 0;
    for (std::size_t index = 0; index < name.size(); ++index) {
        const char character = name[index];
        if (character == '<' || character == '(' || character == '[') ++depth;
        else if (character == '>' || character == ')' || character == ']') --depth;
        else if (depth == 0 && character == ':' && index + 1 < name.size() &&
                 name[index + 1] == ':') {
            result.emplace_back(name.substr(begin, index - begin));
            begin = index + 2;
            ++index;
        }
    }
    result.emplace_back(name.substr(begin));
    return result;
}

// The source name of a function: a generic instance carries the generic's
// name, and a specialized clone the name of the function it copies.
std::string source_name(const hir::Function& function) {
    std::string name = function.definition ? function.definition->name
                                           : function.source_name;
    if (function.definition && function.definition->generic_instance) {
        if (const auto suffix = name.rfind("$G"); suffix != std::string::npos)
            name.resize(suffix);
    }
    return name;
}

std::string udata(std::uint64_t value) {
    return "\t.uleb128 " + std::to_string(value) + '\n';
}

void append_uleb(std::vector<std::uint8_t>& bytes, std::uint64_t value) {
    do {
        const auto byte = static_cast<std::uint8_t>(value & 0x7f);
        value >>= 7;
        bytes.push_back(value != 0 ? static_cast<std::uint8_t>(byte | 0x80) : byte);
    } while (value != 0);
}

void append_sleb(std::vector<std::uint8_t>& bytes, std::int64_t value) {
    for (;;) {
        const auto byte = static_cast<std::uint8_t>(value & 0x7f);
        value >>= 7;
        const bool done = (value == 0 && (byte & 0x40) == 0) ||
                          (value == -1 && (byte & 0x40) != 0);
        bytes.push_back(done ? byte : static_cast<std::uint8_t>(byte | 0x80));
        if (done) return;
    }
}

std::vector<std::uint8_t> register_bytes(unsigned reg) {
    if (reg < 32) return {static_cast<std::uint8_t>(dw::op_reg0 + reg)};
    std::vector<std::uint8_t> bytes{dw::op_regx};
    append_uleb(bytes, reg);
    return bytes;
}

std::vector<std::uint8_t> entry_bytes(unsigned reg) {
    const auto code = register_bytes(reg);
    std::vector<std::uint8_t> bytes{dw::op_entry_value};
    append_uleb(bytes, code.size());
    bytes.insert(bytes.end(), code.begin(), code.end());
    return bytes;
}

std::string expression(const std::vector<std::uint8_t>& bytes) {
    std::string result = udata(bytes.size()) + "\t.byte ";
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        if (index != 0) result += ", ";
        result += std::to_string(bytes[index]);
    }
    return result + '\n';
}

class Writer {
public:
    // `group` keeps the labels of the groups of one object apart.
    Writer(ObjectFormat format, unsigned address_bytes, std::string_view group)
        : format_(format), address_bytes_(address_bytes),
          prefix_(assembly_local_prefix(format) + "cross.debug." +
                  std::string(group)) {}

    [[nodiscard]] std::string label(std::string_view kind) const {
        return prefix_ + std::string(kind);
    }

    [[nodiscard]] std::string section(std::string_view name) const {
        switch (format_) {
        case ObjectFormat::Coff:
            return ".section ." + std::string(name) + ",\"dr\"\n";
        case ObjectFormat::MachO:
            return ".section __DWARF,__" + std::string(name) + ",regular,debug\n";
        default:
            return ".section ." + std::string(name) +
                   (name == "debug_str" ? ",\"MS\",@progbits,1\n"
                                        : ",\"\",@progbits\n");
        }
    }

    // A 4-byte offset of `target` within its debugging section, whose first
    // byte is labeled `start`.
    [[nodiscard]] std::string offset(std::string_view target,
                                     std::string_view start) const {
        switch (format_) {
        case ObjectFormat::Coff:
            return "\t.secrel32 " + std::string(target) + '\n';
        case ObjectFormat::MachO:
            return "\t.4byte " + std::string(target) + '-' + std::string(start) + '\n';
        default:
            return "\t.4byte " + std::string(target) + '\n';
        }
    }

    [[nodiscard]] std::string address(std::string_view value) const {
        return std::string(address_bytes_ == 8 ? "\t.8byte " : "\t.4byte ") +
               std::string(value) + '\n';
    }

    [[nodiscard]] std::string tls_location(const TargetInfo& target,
                                           const std::string& symbol) const {
        const bool wide = address_bytes_ == 8;
        auto result = udata(2 + address_bytes_) + "\t.byte " +
                      std::to_string(wide ? dw::op_const8u : dw::op_const4u) + '\n';
        // The debugger adds the module's TLS block address. The code's
        // choice of TLS access model does not affect this offset.
        result += format_ == ObjectFormat::MachO ? address(symbol) : target.dwarf_dtprel(address_bytes_, symbol);
        return result + "\t.byte " + std::to_string(dw::op_form_tls_address) + '\n';
    }

    [[nodiscard]] unsigned address_bytes() const { return address_bytes_; }

    // The .debug_str offset of `text`.
    [[nodiscard]] std::string string(const std::string& text) {
        auto [found, inserted] = strings_.try_emplace(text, strings_.size());
        if (inserted) string_order_.push_back(&found->first);
        return offset(label("str." + std::to_string(found->second)),
                      label("str"));
    }

    [[nodiscard]] std::string strings() const {
        std::string result = section("debug_str") + label("str") + ":\n";
        for (std::size_t index = 0; index < string_order_.size(); ++index) {
            result += label("str." + std::to_string(index)) + ":\n\t.asciz " +
                      assembly_string(*string_order_[index]) + '\n';
        }
        return result;
    }

    // A reference to the entry labeled `target` in the unit.
    [[nodiscard]] std::string reference(std::string_view target) const {
        return "\t.4byte " + std::string(target) + '-' + label("info") + '\n';
    }

private:
    ObjectFormat format_;
    unsigned address_bytes_;
    std::string prefix_;
    std::map<std::string, std::size_t> strings_;
    std::vector<const std::string*> string_order_;
};

// Entries by the namespace path that contains them, in creation order.
class Scopes {
public:
    void add(const std::vector<std::string>& path, Die die) {
        auto [found, inserted] = entries_.try_emplace(path);
        if (inserted) order_.push_back(path);
        found->second.push_back(std::move(die));
    }

    // Moves the entries into `parent`, with a namespace entry for each path
    // below `path`.
    void build(Writer& writer, const std::vector<std::string>& path, Die& parent) {
        if (const auto found = entries_.find(path); found != entries_.end()) {
            for (auto& die : found->second) parent.children.push_back(std::move(die));
        }
        std::vector<std::string> nested;
        for (const auto& scope : order_) {
            if (scope.size() <= path.size() ||
                !std::equal(path.begin(), path.end(), scope.begin()))
                continue;
            const auto& name = scope[path.size()];
            if (std::find(nested.begin(), nested.end(), name) == nested.end())
                nested.push_back(name);
        }
        for (const auto& name : nested) {
            Die die{dw::tag_namespace, {}, {}};
            die.attributes.push_back({dw::at_name, dw::form_strp, writer.string(name)});
            auto inner = path;
            inner.push_back(name);
            build(writer, inner, die);
            parent.children.push_back(std::move(die));
        }
    }

private:
    std::map<std::vector<std::string>, std::vector<Die>> entries_;
    std::vector<std::vector<std::string>> order_;
};

// Type entries, created on first reference.
class Types {
public:
    Types(Writer& writer, Scopes& scopes, const hir::Module& module,
          const TargetInfo& target, std::span<const EnumDecl> enumerations)
        : writer_(writer), scopes_(scopes), module_(module), target_(target),
          enumerations_(enumerations) {}

    // The DW_AT_type attribute for `id`, or nothing for void.
    std::optional<Attribute> attribute(hir::TypeId id) {
        const auto label = qualified(id);
        if (label.empty()) return std::nullopt;
        return Attribute{dw::at_type, dw::form_ref4, writer_.reference(label)};
    }

private:
    std::string next_label() {
        return writer_.label("type." + std::to_string(next_++));
    }

    void add_type(Die& die, hir::TypeId id) {
        if (auto type = attribute(id)) die.attributes.push_back(std::move(*type));
    }

    std::uint64_t size(hir::TypeId id) const {
        return hir::natural_size(module_, id, target_).value_or(0);
    }

    // The label of the entry for `id` with its qualifiers, empty for void.
    std::string qualified(hir::TypeId id) {
        if (const auto found = qualified_.find(id.value); found != qualified_.end())
            return found->second;
        const auto& type = module_.type(id);
        auto label = core(id);
        const std::pair<bool, unsigned> qualifiers[] = {
            {type.is_atomic, dw::tag_atomic_type},
            {type.is_restrict, dw::tag_restrict_type},
            {type.is_volatile, dw::tag_volatile_type},
            {type.is_const, dw::tag_const_type},
        };
        for (const auto& [present, tag] : qualifiers) {
            if (!present) continue;
            Die die{tag, {}, {}, next_label()};
            if (!label.empty())
                die.attributes.push_back({dw::at_type, dw::form_ref4, writer_.reference(label)});
            label = die.label;
            scopes_.add({}, std::move(die));
        }
        qualified_.emplace(id.value, label);
        return label;
    }

    // The label of the entry of the type without qualifiers.
    std::string core(hir::TypeId id) {
        const auto& type = module_.type(id);
        std::string key;
        switch (type.kind) {
        case hir::Type::Kind::Builtin:
            if (type.builtin == BuiltinType::Void && type.nominal_key().empty())
                return {};
            key = "b" + std::to_string(static_cast<unsigned>(type.builtin)) + ':' +
                  type.nominal_name + ':' +
                  std::to_string(reinterpret_cast<std::uintptr_t>(type.nominal_identity.get()));
            if (type.byte_order) key += *type.byte_order == ByteOrder::Big ? ":big" : ":little";
            break;
        case hir::Type::Kind::Pointer:
            key = "p" + std::to_string(type.pointee->value);
            if (type.address_space) key += ':' + std::to_string(type.address_space);
            break;
        case hir::Type::Kind::Array:
        case hir::Type::Kind::Vector:
            key = (type.kind == hir::Type::Kind::Array ? "a" : "v") +
                  std::to_string(type.element->value) + 'x' + std::to_string(type.lanes);
            break;
        case hir::Type::Kind::Record:
            key = "r" + std::to_string(type.record->value);
            break;
        case hir::Type::Kind::Function:
            key = "f" + std::to_string(id.value);
            break;
        }
        if (const auto found = core_.find(key); found != core_.end()) return found->second;
        const auto label = next_label();
        core_.emplace(key, label);
        std::vector<std::string> path;
        Die die{dw::tag_base_type, {}, {}, label};
        switch (type.kind) {
        case hir::Type::Kind::Builtin:
            if (type.nominal_key().empty()) base(die, type.builtin, id);
            else path = enumeration(die, type, id);
            if (const auto order = type.byte_order)
                die.attributes.push_back({dw::at_endianity, dw::form_data1,
                                          *order == ByteOrder::Big ? "\t.byte 1\n" : "\t.byte 2\n"});
            break;
        case hir::Type::Kind::Pointer:
            die.tag = dw::tag_pointer_type;
            die.attributes.push_back({dw::at_byte_size, dw::form_data1,
                                      "\t.byte " + std::to_string(type.address_space
                                          ? size(id) : writer_.address_bytes()) + '\n'});
            add_type(die, *type.pointee);
            break;
        case hir::Type::Kind::Array:
        case hir::Type::Kind::Vector: {
            die.tag = dw::tag_array_type;
            if (type.kind == hir::Type::Kind::Vector)
                die.attributes.push_back({dw::at_gnu_vector, dw::form_flag_present, {}});
            add_type(die, *type.element);
            Die range{dw::tag_subrange_type, {}, {}};
            if (type.lanes != 0 && !type.scalable)
                range.attributes.push_back({dw::at_count, dw::form_udata, udata(type.lanes)});
            die.children.push_back(std::move(range));
            break;
        }
        case hir::Type::Kind::Record:
            path = record(die, *type.record);
            break;
        case hir::Type::Kind::Function: {
            die.tag = dw::tag_subroutine_type;
            const auto& signature = *type.function;
            add_type(die, signature.result_type);
            for (const auto& parameter : signature.parameters) {
                Die item{dw::tag_formal_parameter, {}, {}};
                add_type(item, parameter.type);
                die.children.push_back(std::move(item));
            }
            if (signature.variadic)
                die.children.push_back({dw::tag_unspecified_parameters, {}, {}});
            break;
        }
        }
        scopes_.add(path, std::move(die));
        return label;
    }

    void base(Die& die, BuiltinType builtin, hir::TypeId id) {
        static constexpr std::string_view names[] = {
            "void", "bool", "i8", "u8", "i16", "u16", "i32", "u32",
            "i64", "u64", "i128", "u128", "iptr", "uptr", "f32",
            "f64", "f80", "f128", "fptr", "label",
        };
        unsigned encoding = dw::ate_signed;
        switch (builtin) {
        case BuiltinType::Bool: encoding = dw::ate_boolean; break;
        case BuiltinType::I8: encoding = dw::ate_signed_char; break;
        case BuiltinType::U8: encoding = dw::ate_unsigned_char; break;
        case BuiltinType::U16: case BuiltinType::U32: case BuiltinType::U64:
        case BuiltinType::U128: case BuiltinType::Uptr:
            encoding = dw::ate_unsigned;
            break;
        case BuiltinType::F32: case BuiltinType::F64: case BuiltinType::F80:
        case BuiltinType::F128: case BuiltinType::Fptr:
            encoding = dw::ate_float;
            break;
        case BuiltinType::Label: encoding = dw::ate_address; break;
        default: break;
        }
        die.attributes.push_back({dw::at_name, dw::form_strp,
                                  writer_.string(std::string(names[static_cast<unsigned>(builtin)]))});
        die.attributes.push_back({dw::at_encoding, dw::form_data1,
                                  "\t.byte " + std::to_string(encoding) + '\n'});
        die.attributes.push_back({dw::at_byte_size, dw::form_udata, udata(size(id))});
    }

    std::vector<std::string> enumeration(Die& die, const hir::Type& type,
                                         hir::TypeId id) {
        auto path = name_components(type.nominal_name);
        const auto name = path.back();
        path.pop_back();
        die.tag = dw::tag_enumeration_type;
        die.attributes.push_back({dw::at_name, dw::form_strp, writer_.string(name)});
        die.attributes.push_back({dw::at_byte_size, dw::form_udata, udata(size(id))});
        if (const auto underlying = module_.builtin(type.builtin))
            add_type(die, *underlying);
        const auto found = std::find_if(
            enumerations_.begin(), enumerations_.end(),
            [&](const EnumDecl& candidate) {
                return candidate.nominal_key() == type.nominal_key();
            });
        if (found == enumerations_.end()) return path;
        const bool is_signed = type.builtin == BuiltinType::I8 ||
            type.builtin == BuiltinType::I16 || type.builtin == BuiltinType::I32 ||
            type.builtin == BuiltinType::I64 || type.builtin == BuiltinType::I128 ||
            type.builtin == BuiltinType::Iptr;
        const auto bits = static_cast<unsigned>(size(id) * 8U);
        for (const auto& enumerator : found->enumerators) {
            if (!enumerator.value) continue;
            Die item{dw::tag_enumerator, {}, {}};
            item.attributes.push_back({dw::at_name, dw::form_strp,
                                       writer_.string(enumerator.name)});
            item.attributes.push_back(constant(enumerator.value->value, bits, is_signed));
            die.children.push_back(std::move(item));
        }
        return path;
    }

    // The DW_AT_const_value of a `bits`-wide integer: a signed or unsigned
    // number when it fits in 64 bits, otherwise its bytes in target order.
    Attribute constant(UInt128 value, unsigned bits, bool is_signed) const {
        if (bits < 64) {
            const auto mask = (std::uint64_t{1} << bits) - 1U;
            value.low &= mask;
            if (is_signed && ((value.low >> (bits - 1U)) & 1U) != 0) value.low |= ~mask;
        }
        const auto low = static_cast<std::int64_t>(value.low);
        if (bits <= 64) value.high = is_signed && low < 0 ? ~std::uint64_t{} : 0;
        if (is_signed && value.high == (low < 0 ? ~std::uint64_t{} : std::uint64_t{})) {
            return {dw::at_const_value, dw::form_sdata,
                    "\t.sleb128 " + std::to_string(low) + '\n'};
        }
        if (!is_signed && value.high == 0)
            return {dw::at_const_value, dw::form_udata, udata(value.low)};
        const bool big = target_.data_layout.byte_order == ByteOrder::Big;
        std::string bytes = "\t.byte 16\n\t.byte ";
        for (unsigned index = 0; index < 16; ++index) {
            const auto byte = big ? 15U - index : index;
            const auto limb = byte < 8 ? value.low : value.high;
            if (index != 0) bytes += ", ";
            bytes += std::to_string((limb >> (8U * (byte % 8U))) & 0xffU);
        }
        return {dw::at_const_value, dw::form_block1, bytes + '\n'};
    }

    std::vector<std::string> record(Die& die, hir::RecordId id) {
        const auto& source = module_.record(id);
        auto path = name_components(source.source_name);
        auto name = path.back();
        path.pop_back();
        // An instance of a generic record is named with its arguments.
        if (!name.empty() && source.source_key.arguments)
            name += canonical_nominal_arguments(*source.source_key.arguments, TypeSpelling::Identity);
        die.tag = source.is_union ? dw::tag_union_type : dw::tag_structure_type;
        if (!name.empty())
            die.attributes.push_back({dw::at_name, dw::form_strp, writer_.string(name)});
        if (!source.complete) {
            die.attributes.push_back({dw::at_declaration, dw::form_flag_present, {}});
            return path;
        }
        die.attributes.push_back({dw::at_byte_size, dw::form_udata, udata(source.size)});
        for (const auto& member : source.members) {
            if (member.bit_width == 0) continue;
            Die item{dw::tag_member, {}, {}};
            if (!member.name.empty())
                item.attributes.push_back({dw::at_name, dw::form_strp,
                                           writer_.string(member.name)});
            add_type(item, member.type);
            if (member.bit_width) {
                item.attributes.push_back({dw::at_bit_size, dw::form_udata,
                                           udata(*member.bit_width)});
                item.attributes.push_back({dw::at_data_bit_offset, dw::form_udata,
                                           udata(member.first_bit)});
            } else {
                item.attributes.push_back({dw::at_data_member_location, dw::form_udata,
                                           udata(member.offset)});
            }
            die.children.push_back(std::move(item));
        }
        if (const auto& array = source.flexible) {
            Die item{dw::tag_member, {{dw::at_name, dw::form_strp, writer_.string(array->name)}}, {}};
            add_type(item, array->type);
            item.attributes.push_back({dw::at_data_member_location, dw::form_udata, udata(array->offset)});
            die.children.push_back(std::move(item));
        }
        return path;
    }

    Writer& writer_;
    Scopes& scopes_;
    const hir::Module& module_;
    const TargetInfo& target_;
    std::span<const EnumDecl> enumerations_;
    std::unordered_map<std::uint32_t, std::string> qualified_;
    std::map<std::string, std::string> core_;
    std::size_t next_{};
};

class Abbreviations {
public:
    unsigned code(const Die& die) {
        std::vector<unsigned> key{die.tag, die.children.empty() ? 0U : 1U};
        for (const auto& attribute : die.attributes) {
            key.push_back(attribute.name);
            key.push_back(attribute.form);
        }
        auto [found, inserted] = codes_.try_emplace(
            key, static_cast<unsigned>(order_.size() + 1));
        if (inserted) order_.push_back(key);
        return found->second;
    }

    [[nodiscard]] std::string table() const {
        std::ostringstream output;
        for (std::size_t index = 0; index < order_.size(); ++index) {
            const auto& key = order_[index];
            output << "\t.uleb128 " << index + 1 << "\n\t.uleb128 " << key[0]
                   << "\n\t.byte " << key[1] << '\n';
            for (std::size_t item = 2; item < key.size(); item += 2) {
                output << "\t.uleb128 " << key[item] << "\n\t.uleb128 "
                       << key[item + 1] << '\n';
            }
            output << "\t.byte 0\n\t.byte 0\n";
        }
        output << "\t.byte 0\n";
        return output.str();
    }

private:
    std::map<std::vector<unsigned>, unsigned> codes_;
    std::vector<std::vector<unsigned>> order_;
};

void write_die(std::ostringstream& output, const Die& die,
               Abbreviations& abbreviations) {
    if (!die.label.empty()) output << die.label << ":\n";
    output << "\t.uleb128 " << abbreviations.code(die) << '\n';
    for (const auto& attribute : die.attributes) output << attribute.value;
    if (die.children.empty()) return;
    for (const auto& child : die.children) write_die(output, child, abbreviations);
    output << "\t.byte 0\n";
}

std::string group_unit(const CompilerOptions& options) {
    for (std::size_t index = 0; index < options.inputs.size(); ++index) {
        if (index < options.input_groups.size() && options.input_groups[index] == options.group)
            return mapped_source_path(options, options.inputs[index]);
    }
    return options.inputs.empty() ? std::string() : mapped_source_path(options, options.inputs.front());
}

} // namespace

DebugInfo::DebugInfo(const CompilerOptions& options, hir::Module& module,
                     const mir::ManagedModule& managed,
                     const Program& program,
                     const Subtarget& subtarget, DebugFiles& files)
    : options_(options), module_(module), managed_(managed),
      program_(program), subtarget_(subtarget),
      format_(subtarget.object_format()),
      name_(group_unit(options)), files_(files) {}

std::size_t DebugInfo::ScopeTree::at(std::size_t instance, SourceLocation location) const {
    if (nodes.empty()) return 0;
    // A row attributed to the for keyword tests or advances the loop
    // after its initializer has run.
    for (const auto& [keyword, test] : nodes[instance].loop_headers) {
        if (location.file == keyword.file && location.offset == keyword.offset) {
            location = test;
            break;
        }
    }
    auto current = instance;
    for (;;) {
        const auto& children = nodes[current].lexical_children;
        const auto child = std::find_if(children.begin(), children.end(), [&](std::size_t id) {
            const auto& scope = nodes[id];
            return scope.begin.file == location.file && scope.begin.offset <= location.offset &&
                   location.offset <= scope.end.offset;
        });
        if (child == children.end()) return current;
        current = *child;
    }
}

void DebugInfo::prepare_scopes(hir::FunctionId function) {
    scopes_ = {};
    scopes_.nodes.emplace_back();
    if (!body_) return;
    scopes_.variables.resize(body_->debug_variables.size());
    using Interval = std::pair<SourceLocation, SourceLocation>;
    const auto declarations = [&](std::size_t instance, hir::FunctionId source,
                                  std::optional<mir::InlineSiteId> site) {
        const auto* definition = module_.function(source).definition;
        if (!definition || !definition->body || (!variables() && !options_.debug_info->types)) return;
        std::vector<Interval> bounds;
        const auto visit = [&](auto&& self, const Statement* statement) -> void {
            if (!statement) return;
            if (statement->scope_end.valid() && statement->location.file == statement->scope_end.file)
                bounds.emplace_back(statement->location, statement->scope_end);
            if (statement->kind == Statement::Kind::For && statement->second)
                scopes_.nodes[instance].loop_headers.emplace_back(statement->location,
                    statement->condition ? statement->condition->location : statement->second->location);
            self(self, statement->first.get());
            self(self, statement->second.get());
            for (const auto& child : statement->statements) self(self, child.get());
        };
        visit(visit, definition->body.get());
        // A declaration introduces its name from that position to the end
        // of its innermost source scope. Successive declarations nest.
        std::vector<SourceLocation> starts;
        for (const auto& variable : body_->debug_variables)
            if (!variable.parameter && !variable.fragment && variable.inline_site == site)
                starts.push_back(variable.location);
        for (const auto& alias : definition->required_types)
            if (options_.debug_info->types && alias.kind != TypeRequirement::Kind::GenericInterface)
                starts.push_back(alias.location);
        std::stable_sort(starts.begin(), starts.end(), [](auto a, auto b) { return a.offset < b.offset; });
        for (const auto begin : starts) {
            const auto block = std::find_if(bounds.rbegin(), bounds.rend(), [&](const Interval& span) {
                return span.first.file == begin.file && span.first.offset <= begin.offset &&
                       begin.offset <= span.second.offset;
            });
            if (block == bounds.rend()) continue;
            const auto parent = scopes_.at(instance, begin);
            if (parent != instance && scopes_.nodes[parent].begin.offset == begin.offset) continue;
            scopes_.nodes[parent].lexical_children.push_back(scopes_.nodes.size());
            scopes_.nodes.push_back({parent, {}, begin, block->second});
        }
        for (const auto& alias : definition->required_types) {
            if (options_.debug_info->types && alias.kind != TypeRequirement::Kind::GenericInterface)
                scopes_.nodes[scopes_.at(instance, alias.location)].aliases.push_back(&alias);
        }
    };
    declarations(0, function, {});
    for (std::uint32_t i = 0; i < body_->inline_sites.size(); ++i) {
        const auto& call = body_->inline_sites[i];
        const auto parent = scopes_.at(call.parent ? scopes_.sites[call.parent->value] : 0, call.location);
        const auto instance = scopes_.nodes.size();
        scopes_.sites.push_back(instance);
        scopes_.nodes.push_back({parent, mir::InlineSiteId{i}});
        declarations(instance, call.callee, mir::InlineSiteId{i});
    }
    for (std::size_t i = 0; i < body_->debug_variables.size(); ++i) {
        const auto& var = body_->debug_variables[i];
        const auto instance = var.inline_site ? scopes_.sites[var.inline_site->value] : 0;
        scopes_.variables[i] = var.parameter ? instance : scopes_.at(instance, var.location);
    }
}

std::vector<std::uint8_t> indirect_cfa_expression(unsigned reg, std::int64_t displacement,
                                                  std::int64_t offset) {
    std::vector<std::uint8_t> bytes{dw::op_bregx};
    append_uleb(bytes, reg);
    append_sleb(bytes, displacement);
    bytes.push_back(dw::op_deref);
    bytes.push_back(dw::op_consts);
    append_sleb(bytes, offset);
    bytes.push_back(dw::op_plus);
    return bytes;
}

void DebugInfo::begin_function(const machine::Function& function) {
    begin_function(function.source, function.debug_fragments);
    for (const auto& [kept, merged] : function.merged_calls) merged_calls_[kept.value].push_back(merged);
    // Other values can follow an argument in its cell of the caller's frame.
    const auto& slots = function.stack_slots;
    refills_arguments_ = std::ranges::any_of(slots, [&](const machine::StackSlot& cell) {
        if (!cell.frame_offset || cell.elided) return false;
        if (!cell.arrives) return cell.kind == machine::StackSlotKind::IncomingArgument && cell.spill_for;
        return std::ranges::any_of(slots, [&](const machine::StackSlot& other) {
            return other.id != cell.id && !other.elided && other.frame_offset == cell.frame_offset;
        });
    });
}

void DebugInfo::begin_function(hir::FunctionId function, std::span<const mir::DebugFragment> fragments) {
    last_row_.reset();
    last_site_.reset();
    prologue_end_ = false;
    homes_.clear();
    parameter_homes_.clear();
    base_.reset();
    located_.clear();
    open_.clear();
    placements_.clear();
    location_label_ = {};
    instruction_since_label_ = true;
    writing_.reset();
    stem_ = hir::label_stem(module_.function(function));
    function_location_ = module_.function(function).location;
    next_label_ = 0;
    instruction_ = 0;
    entry_end_ = {};
    at_entry_ = false;
    refills_arguments_ = false;
    merged_calls_.clear();
    body_ = managed_.find(function);
    machine_fragments_ = fragments;
    has_fragments_ = !fragments.empty() || (body_ &&
        std::ranges::any_of(body_->debug_variables, [](const auto& var) { return var.fragment.has_value(); }));
    open_scopes_.clear();
    prepare_scopes(function);
    parameters_.clear();
    for (const auto& parameter : module_.function(function).parameters) {
        if (const auto place = position(parameter.location)) parameters_.push_back(*place);
    }
}

void DebugInfo::parameter_layouts(
    const std::function<std::optional<CallLayout>(const hir::Function&)>& classify,
    const std::function<std::optional<unsigned>(const std::string&)>& dwarf_reg, bool whole_carriers) {
    if (!variables() || !body_ || format_ == ObjectFormat::MachO) return;
    bool single = false; // A parameter in a register of double format.
    const auto record = [&](hir::FunctionId id) {
        const auto [it, inserted] = interfaces_.try_emplace(id.value);
        if (!inserted) return;
        const auto& entity = module_.function(id);
        if (entity.naked) return;
        const auto layout = classify(entity);
        if (!layout) return;
        const bool pointer_transport = !hir::manual_interface(entity);
        auto& parameters = it->second;
        parameters.resize(entity.parameters.size());
        const bool big = subtarget_.target().data_layout.byte_order == ByteOrder::Big;
        for (const auto& arg : layout->arguments) {
            const auto index = arg.argument_index;
            if (std::ranges::any_of(arg.pieces, [](const auto& piece) {
                    return piece.location.kind == LocationKind::Stack; })) {
                auto& stacked = stack_interfaces_[id.value];
                stacked.resize(entity.parameters.size());
                if (index < stacked.size() && !arg.indirect && entity.parameters[index].mode == ParameterMode::In)
                    for (const auto& piece : arg.pieces) {
                        if (piece.location.kind != LocationKind::Stack || piece.value_bit_offset % 8 || piece.value_bits % 8)
                            continue;
                        // A record has the layout of memory in its carriers.
                        const auto above = big && piece.carrier_bits > piece.value_bits &&
                                module_.type(entity.parameters[index].type).kind != hir::Type::Kind::Record &&
                                (whole_carriers || piece.promotion != AbiExtensionKind::None)
                            ? (piece.carrier_bits - piece.value_bits) / 8 : 0U;
                        stacked[index].push_back({piece.value_bit_offset / 8, piece.value_bits / 8,
                                                  static_cast<std::int64_t>(piece.location.stack_offset + above)});
                    }
            }
            if (index >= parameters.size() || arg.indirect) continue;
            if (entity.parameters[index].mode != ParameterMode::In &&
                (!pointer_transport || returns_parameter_cell(entity, index))) continue;
            for (std::size_t part = 0; part < arg.pieces.size(); ++part) {
                const auto& piece = arg.pieces[part];
                if (piece.location.kind != LocationKind::Register || piece.indirect_value_bits ||
                    piece.value_bit_offset % 8 || piece.value_bits % 8) continue;
                if (const auto reg = dwarf_reg(piece.location.reg)) {
                    // The same representation is needed to describe
                    // the incoming value and to forward it to a callee.
                    if (widened(*reg, piece.value_bits / 8)) {
                        single |= id == body_->source;
                        continue;
                    }
                    parameters[index].push_back({piece.value_bit_offset / 8, piece.value_bits / 8, *reg, part});
                }
            }
        }
    };
    record(body_->source);
    at_entry_ = single || std::ranges::any_of(interfaces_.at(body_->source.value),
                                             [](const auto& pieces) { return !pieces.empty(); });
    for (const auto& value : body_->values)
        if (value.kind == mir::ValueKind::Call && value.callee) record(*value.callee);
    single_values_.assign(body_->debug_variables.size(), {});
    std::vector<bool> seen(single_values_.size());
    for (const auto& binding : body_->debug_bindings) {
        // Missing bindings cannot witness an argument. A single value
        // remains unique across gaps before or after its lifetime.
        if (!binding.value) continue;
        const auto variable = binding.variable.value;
        if (!seen[variable]) single_values_[variable] = binding.value;
        else if (single_values_[variable] != binding.value) single_values_[variable].reset();
        seen[variable] = true;
    }
}

void DebugInfo::call_site(std::ostream& out, std::optional<mir::ValueId> id, bool tail,
                          const LocationState& surviving) {
    if (!variables() || !body_ || format_ == ObjectFormat::MachO) return;
    if (tail) {
        const auto callee = id && id->value < body_->values.size() ? body_->values[id->value].callee : std::nullopt;
        refills_arguments_ |= !callee || !interfaces_.contains(callee->value) || stack_interfaces_.contains(callee->value);
    }
    auto pc = return_label_.empty() ? place_label(out).label : std::exchange(return_label_, {});
    auto& site = calls_.emplace_back(CallSite{{}, std::move(pc), tail, {}});
    if (!id || id->value >= body_->values.size()) return;
    const auto& call = body_->values[id->value];
    if (call.kind != mir::ValueKind::Call || !call.callee) return;
    site.callee = call.callee;
    site.arguments = passed_arguments(call, surviving);
    std::vector<mir::ValueId> merged{*id};
    for (std::size_t i = 0; i < merged.size() && !site.arguments.empty(); ++i) {
        const auto found = merged_calls_.find(merged[i].value);
        if (found == merged_calls_.end()) continue;
        for (const auto other : found->second) {
            if (std::ranges::find(merged, other) != merged.end()) continue;
            merged.push_back(other);
            const auto passed = passed_arguments(body_->values[other.value], surviving);
            std::erase_if(site.arguments, [&](const auto& argument) {
                return std::ranges::find(passed, argument) == passed.end();
            });
        }
    }
}

auto DebugInfo::passed_arguments(const mir::ManagedValue& call, const LocationState& surviving) const
    -> std::vector<std::pair<unsigned, CallValue>> {
    std::vector<std::pair<unsigned, CallValue>> arguments;
    if (!call.callee || !interfaces_.contains(call.callee->value)) return arguments;
    const auto& parameters = interfaces_.at(call.callee->value);
    const auto stored = [&](mir::ValueId source_id) -> DebugLocation {
        const auto& source = body_->values[source_id.value];
        for (const auto& [var, place] : surviving) {
            if (var < single_values_.size() && single_values_[var] == source_id &&
                body_->debug_variables[var].type == source.type &&
                (place.kind == DebugLocation::Kind::Register || place.kind == DebugLocation::Kind::Memory))
                return place;
        }
        return {};
    };
    const auto address_bytes = (module_.address_bits + 7U) / 8U;
    // The supported integer operations commute with truncation. Restrict the
    // tree to a single width and mask the result to that width, even if an
    // unwound register contains unspecified high bits.
    const auto reconstruct = [&](auto&& self, mir::ValueId source_id, hir::TypeId type,
                                 unsigned bytes, unsigned& budget, CallValue& code) -> bool {
        if (!budget) return false;
        --budget;
        const auto& value = body_->values[source_id.value];
        if (value.type != type) return false;
        if (value.kind == mir::ValueKind::ConstantInteger) {
            code.emplace_back(DebugLocation{DebugLocation::Kind::Constant, 0,
                                            static_cast<std::int64_t>(value.integer)});
            return true;
        }
        if (auto place = stored(source_id); place.kind != DebugLocation::Kind::None) {
            place.bytes = bytes;
            code.emplace_back(std::move(place));
            return true;
        }
        if (value.kind != mir::ValueKind::Binary || value.operands.size() != 2) return false;
        std::uint8_t op;
        switch (value.binary) {
        case mir::BinaryOperation::Add: op = dw::op_plus; break;
        case mir::BinaryOperation::Subtract: op = dw::op_minus; break;
        case mir::BinaryOperation::Multiply: op = dw::op_mul; break;
        case mir::BinaryOperation::BitAnd: op = dw::op_and; break;
        case mir::BinaryOperation::BitOr: op = dw::op_or; break;
        case mir::BinaryOperation::BitXor: op = dw::op_xor; break;
        default: return false;
        }
        if (!self(self, value.operands[0], type, bytes, budget, code) ||
            !self(self, value.operands[1], type, bytes, budget, code)) return false;
        code.emplace_back(op);
        return true;
    };
    std::size_t operand = call.call_signature ? 1 : 0;
    for (std::size_t i = 0; i < std::min(parameters.size(), call.call_arguments.size()); ++i) {
        const auto& arg = call.call_arguments[i];
        if (!arg.value) continue;
        const auto first = operand;
        operand += std::max(1U, arg.native_piece_count);
        if (arg.in_memory) continue;
        for (const auto& piece : parameters[i]) {
            auto actual = *arg.value;
            auto offset = piece.offset;
            if (arg.native_piece_count) {
                if (piece.index >= arg.native_piece_count || first + piece.index >= call.operands.size()) continue;
                actual = call.operands[first + piece.index];
                offset = 0;
            }
            const auto& source = body_->values[actual.value];
            const auto bytes = hir::natural_size(module_, source.type, subtarget_.target()).value_or(0);
            if (!piece.bytes || piece.bytes > address_bytes || offset + piece.bytes > bytes ||
                (arg.native_piece_count && piece.bytes != bytes)) continue;
            DebugLocation value;
            const bool whole = !offset && piece.bytes == bytes && bytes <= address_bytes;
            if (whole) value = stored(actual);
            if (source.kind == mir::ValueKind::ConstantInteger || source.kind == mir::ValueKind::ConstantFloating) {
                const auto shift = 8 * (subtarget_.target().data_layout.byte_order == ByteOrder::Big
                    ? bytes - offset - piece.bytes : offset);
                if (shift >= 128 || (shift % 64) + 8 * piece.bytes > 64) continue;
                auto bits = (shift >= 64 ? source.integer_high : source.integer) >> (shift % 64);
                if (piece.bytes < 8) bits &= (std::uint64_t{1} << (8 * piece.bytes)) - 1;
                value = {DebugLocation::Kind::Constant, 0, static_cast<std::int64_t>(bits)};
            } else if (value.kind == DebugLocation::Kind::None && source.kind == mir::ValueKind::Parameter &&
                       !call.inline_site && // as for the variables of an inlined function
                       !source.parameter_address &&
                       !source.parameter_memory && !source.parameter_byte_offset && !source.parameter_fields) {
                const auto& incoming = interfaces_.at(body_->source.value);
                if (source.parameter_index >= incoming.size()) continue;
                for (const auto& from : incoming[source.parameter_index]) {
                    if (from.offset == offset && from.bytes == piece.bytes)
                        value = {DebugLocation::Kind::EntryRegister, from.reg};
                }
            }
            if (value.kind != DebugLocation::Kind::None) {
                value.bytes = piece.bytes;
                CallValue code;
                code.emplace_back(std::move(value));
                arguments.emplace_back(piece.reg, std::move(code));
            } else if (whole && !surviving.empty() && source.kind == mir::ValueKind::Binary) {
                const auto& type = module_.type(source.type);
                if (type.kind != hir::Type::Kind::Builtin) continue;
                // Integer operations on address-sized or smaller values use
                // the same low bits in MIR and on the DWARF expression stack.
                switch (type.builtin) {
                case BuiltinType::I8: case BuiltinType::U8:
                case BuiltinType::I16: case BuiltinType::U16:
                case BuiltinType::I32: case BuiltinType::U32:
                case BuiltinType::I64: case BuiltinType::U64:
                case BuiltinType::Iptr: case BuiltinType::Uptr:
                    break;
                default: continue;
                }
                CallValue code;
                unsigned budget = 15;
                if (!reconstruct(reconstruct, actual, source.type, piece.bytes, budget, code)) continue;
                if (bytes < address_bytes) {
                    code.emplace_back(DebugLocation{DebugLocation::Kind::Constant, 0,
                        static_cast<std::int64_t>((std::uint64_t{1} << (bytes * 8U)) - 1U)});
                    code.emplace_back(static_cast<std::uint8_t>(dw::op_and));
                }
                arguments.emplace_back(piece.reg, std::move(code));
            }
        }
    }
    return arguments;
}

std::optional<DebugInfo::Position> DebugInfo::position(SourceLocation location) {
    const auto place = written_location(location);
    if (!place.valid() || place.line == 0) return std::nullopt;
    const auto path = mapped_source_path(options_, *place.file);
    return Position{files_.number(path),
                    place.line, place.column, location.discriminator, location.moved != 0};
}

DebugFiles::DebugFiles(const CompilerOptions& options, bool multiple_units, bool separate_program)
    : separate_program_(separate_program) {
    for (std::size_t i = 0; i < options.inputs.size(); ++i)
        if (!separate_program || options.group == options.input_groups[i])
            number(mapped_source_path(options, options.inputs[i]));
    multiple_ = multiple_units && !separate_program;
}

unsigned DebugFiles::number(const std::string& path) {
    const auto [found, fresh] = numbers_.try_emplace(path, static_cast<unsigned>(paths_.size()));
    if (fresh) {
        paths_.push_back(path);
        auto& key = keys_.emplace_back();
        if (multiple_) {
            // Assemblers require dense indices. Spell uses of an included
            // path with its key so another unit cannot renumber its rows.
            key = ".Lcross.file.";
            constexpr char digits[] = "0123456789abcdef";
            for (const char character : path) {
                const auto c = static_cast<unsigned char>(character);
                key += digits[c >> 4];
                key += digits[c & 15];
            }
        }
    }
    return found->second;
}

std::string DebugFiles::directive(std::string_view op, unsigned file) const {
    if (!keys_[file].empty()) return keys_[file] + ' ' + std::string(op);
    return std::string(op) + ' ' + std::to_string(file);
}

std::string DebugFiles::directives() const {
    if (!used) return {};
    std::string header = ".file 0 \".\" " + assembly_string(paths_.front()) + '\n';
    for (std::size_t i = 1; i < paths_.size(); ++i) {
        const auto index = std::to_string(i);
        header += ".file " + index + ' ' + assembly_string(paths_[i]) + '\n';
        if (!keys_[i].empty())
            header += ".macro " + keys_[i] + " op line column a b c d e\n"
                      "\\op " + index + " \\line \\column \\a \\b \\c \\d \\e\n.endm\n";
    }
    // A line program starts in file 1. Like GCC, name the only file there too:
    // GNU tools report a table without it as mangled.
    if (paths_.size() == 1) header += ".file 1 " + assembly_string(paths_.front()) + '\n';
    return header;
}

DebugInfo::CodePosition DebugInfo::place_label(std::ostream& output) {
    auto label = assembly_local_prefix(format_) + "cross.debug." + stem_ + '.' +
                 std::to_string(next_label_++);
    output << label << ":\n";
    return {std::move(label), instruction_};
}

void DebugInfo::row(std::ostream& output, SourceLocation location,
                    std::optional<mir::InlineSiteId> site) {
    if (writing_) {
        if (writing_armed_) {
            const auto state = std::move(*writing_);
            writing_.reset();
            apply_locations(output, state);
        } else {
            writing_armed_ = true;
        }
    }
    std::vector<std::size_t> scopes;
    // The position carries its own inline chain, even when a synthesized
    // instruction (such as a folded join address) has no site of its own.
    // Use the instruction site only for code without a source position.
    if (location.valid()) {
        site.reset();
        if (location.inline_origin) site = mir::InlineSiteId{location.inline_origin - 1};
    }
    const auto instance = site && site->value < scopes_.sites.size() ? scopes_.sites[site->value] : 0;
    for (auto node = scopes_.at(instance, location); node; node = scopes_.nodes[node].parent)
        scopes.push_back(node);
    std::reverse(scopes.begin(), scopes.end());
    if (scopes != open_scopes_) {
        std::size_t common = 0;
        while (common < scopes.size() && common < open_scopes_.size() && scopes[common] == open_scopes_[common])
            ++common;
        const auto label = place_label(output);
        for (auto index = common; index < open_scopes_.size(); ++index)
            scopes_.nodes[open_scopes_[index]].ranges.back().end = label;
        for (auto index = common; index < scopes.size(); ++index)
            scopes_.nodes[scopes[index]].ranges.push_back({label, {}});
        open_scopes_ = std::move(scopes);
    }
    if (!lines()) return;
    // Line zero, in the function's file, starts a function or cold part whose
    // first instruction has no position; it also ends an inline scope that
    // changes without one.
    auto current = position(location);
    if (!current && (!last_row_ || last_site_ != site)) {
        const auto start = last_row_ ? last_row_ : position(function_location_);
        current = Position{start ? start->file : 0, 0, 0, 0, false};
    }
    last_site_ = site;
    if (!current || current == last_row_) return;
    // Copies of parameters into their homes stay in the prologue.
    const bool parameter = std::any_of(parameters_.begin(), parameters_.end(),
        [&](const Position& place) {
            return place.file == current->file && place.line == current->line &&
                   place.column == current->column;
        });
    const bool end_prologue = prologue_end_ && current->line && !parameter && !current->moved;
    if (files_.separate_program()) {
        line_rows_.push_back({place_label(output).label, *current, end_prologue});
    } else {
        output << files_.directive(".loc", current->file) << ' ' << current->line << ' '
               << current->column << (end_prologue ? " prologue_end" : "");
        if (current->moved != moved_rows_) output << " is_stmt " << (current->moved ? 0 : 1);
        moved_rows_ = current->moved;
        if (current->discriminator != 0) output << " discriminator " << current->discriminator;
        output << '\n';
    }
    last_row_ = current;
    if (end_prologue) prologue_end_ = false;
    rows_ = true;
}

void DebugInfo::variable_locations(std::ostream& output, const LocationState& state,
                                   const LocationState* writing) {
    if (!variables()) return;
    writing_.reset();
    if (writing && *writing != state) {
        writing_ = *writing;
        writing_armed_ = false;
    }
    apply_locations(output, state);
}

DebugInfo::LocationState DebugInfo::combine_fragments(const LocationState& state) const {
    LocationState result;
    std::map<std::uint32_t, std::vector<std::pair<std::uint64_t, DebugLocation>>> fragments;
    for (const auto& [id, place] : state) {
        const auto fragment = id < body_->debug_variables.size()
            ? body_->debug_variables[id].fragment
            : machine_fragments_[id - body_->debug_variables.size()];
        if (!fragment) {
            result.emplace_back(id, place);
            continue;
        }
        auto piece = place;
        piece.bytes = fragment->bytes;
        fragments[fragment->variable.value].emplace_back(fragment->offset, std::move(piece));
    }
    for (auto& [id, parts] : fragments) {
        const auto size = hir::natural_size(module_, body_->debug_variables[id].type, subtarget_.target());
        if (!size) continue;
        std::sort(parts.begin(), parts.end(), [](const auto& left, const auto& right) {
            if (left.first != right.first) return left.first < right.first;
            return left.second.bytes > right.second.bytes;
        });
        DebugLocation location{DebugLocation::Kind::Composite};
        std::uint64_t cursor = 0;
        for (auto& [offset, piece] : parts) {
            if (offset < cursor || offset > *size || piece.bytes > *size - offset) continue;
            if (offset > cursor) {
                DebugLocation gap;
                gap.bytes = offset - cursor;
                location.pieces.push_back(std::move(gap));
            }
            cursor = offset + piece.bytes;
            location.pieces.push_back(std::move(piece));
        }
        if (location.pieces.empty()) continue;
        if (cursor < *size) {
            DebugLocation gap;
            gap.bytes = *size - cursor;
            location.pieces.push_back(std::move(gap));
        }
        result.emplace_back(id, std::move(location));
    }
    if (!fragments.empty()) {
        std::sort(result.begin(), result.end(), [](const auto& left, const auto& right) {
            return left.first < right.first;
        });
    }
    return result;
}

void DebugInfo::apply_locations(std::ostream& output, const LocationState& bindings) {
    const auto combined = has_fragments_ ? combine_fragments(bindings) : LocationState{};
    const auto& state = has_fragments_ ? combined : bindings;
    if (state == located_) return;
    // Changes with no instruction between them share a label.
    if (instruction_since_label_ || location_label_.label.empty()) {
        location_label_ = place_label(output);
        instruction_since_label_ = false;
    }
    const auto close = [&](std::uint32_t variable) {
        const auto found = open_.find(variable);
        if (found == open_.end()) return;
        if (found->second.first.label != location_label_.label) {
            placements_[variable].push_back(
                {{found->second.first, location_label_}, found->second.second});
        }
        open_.erase(found);
    };
    std::size_t old_index = 0;
    std::size_t new_index = 0;
    while (old_index < located_.size() || new_index < state.size()) {
        const auto* old_entry = old_index < located_.size() ? &located_[old_index] : nullptr;
        const auto* new_entry = new_index < state.size() ? &state[new_index] : nullptr;
        if (new_entry && (!old_entry || new_entry->first < old_entry->first)) {
            if (new_entry->second.kind != DebugLocation::Kind::None)
                open_[new_entry->first] = {location_label_, new_entry->second};
            ++new_index;
        } else if (old_entry && (!new_entry || old_entry->first < new_entry->first)) {
            close(old_entry->first);
            ++old_index;
        } else {
            if (old_entry->second != new_entry->second) {
                close(old_entry->first);
                if (new_entry->second.kind != DebugLocation::Kind::None)
                    open_[new_entry->first] = {location_label_, new_entry->second};
            }
            ++old_index;
            ++new_index;
        }
    }
    located_ = state;
}

void DebugInfo::slot_home(std::uint32_t slot, std::string name, unsigned reg,
                          std::int64_t offset, bool in_register, bool indirect, bool shared) {
    homes_[slot] = {std::move(name), reg, offset, in_register, indirect, shared};
}

void DebugInfo::parameter_home(std::uint64_t index, unsigned reg,
                               std::int64_t offset, bool indirect) {
    parameter_homes_[index] = {{}, reg, offset, false, indirect};
}

void DebugInfo::split_function(std::ostream& output, std::string cold_start) {
    // Inlined code, variable placements, and rows start again in the cold
    // part.
    hot_end_ = place_label(output);
    end_line_sequence(hot_end_.label);
    for (const auto node : open_scopes_) scopes_.nodes[node].ranges.back().end = hot_end_;
    open_scopes_.clear();
    for (auto& [variable, open] : open_)
        placements_[variable].push_back({{open.first, hot_end_}, open.second});
    open_.clear();
    located_.clear();
    location_label_ = {};
    instruction_since_label_ = true;
    writing_.reset();
    last_row_.reset();
    last_site_.reset();
    cold_start_ = std::move(cold_start);
}

std::string DebugInfo::end_function(hir::FunctionId function, std::string start,
                                    bool frame) {
    auto end = assembly_local_prefix(format_) + "cross.debug.end." + hir::label_stem(module_.function(function));
    const CodePosition end_position{end, instruction_};
    end_line_sequence(end);
    for (const auto node : open_scopes_) scopes_.nodes[node].ranges.back().end = end_position;
    open_scopes_.clear();
    for (auto& [variable, open] : open_)
        placements_[variable].push_back({{open.first, end_position}, open.second});
    open_.clear();
    located_.clear();
    writing_.reset();
    functions_.push_back({function, std::move(start), end, std::move(hot_end_.label),
                          std::move(cold_start_), frame,
                          std::move(homes_), std::move(parameter_homes_),
                          frame ? base_ : std::nullopt, std::move(scopes_), hot_end_.instruction, instruction_,
                          std::move(placements_), std::exchange(calls_, {}), std::move(entry_end_),
                          std::exchange(refills_arguments_, false)});
    hot_end_ = {};
    cold_start_.clear();
    homes_.clear();
    parameter_homes_.clear();
    placements_.clear();
    return end;
}

void DebugInfo::shared_entry(hir::FunctionId id) {
    const auto f = std::ranges::find(functions_, id, &Function::source);
    if (f == functions_.end()) return;
    std::erase_if(line_sequences_, [&](const auto& seq) { return seq.end == f->end_label; });
    f->end_label.clear();
    f->frame = false;
    f->homes.clear();
    f->parameter_homes.clear();
    f->base.reset();
    for (auto& scope : f->scopes.nodes) scope.ranges.clear();
    f->calls.clear();
    f->placements.clear();
    f->entry_end = {};
}

void DebugInfo::end_line_sequence(const std::string& end) {
    if (line_rows_.empty()) return;
    line_sequences_.push_back({std::move(line_rows_), end});
    line_rows_.clear();
}

// Assemblers collect .loc into a single contribution per object. In a
// multi-CU object write DWARF 5 contributions with section-local sequences.
void DebugInfo::write_line_program(std::ostream& out, const std::string& label,
                                   unsigned address_bytes) const {
    out << "\t.4byte " << label << ".end-" << label << ".begin\n" << label << ".begin:\n"
        << "\t.2byte 5\n\t.byte " << address_bytes << ",0\n"
        << "\t.4byte " << label << ".program-" << label << ".header\n" << label << ".header:\n"
        // Minimum instruction length, max ops, is_stmt, line base/range, opcode base.
        << "\t.byte 1,1,1,-5,14,13\n\t.byte 0,1,1,1,1,0,0,0,1,0,0,1\n"
        // One directory and a file table, both with inline DW_LNCT_path strings.
        << "\t.byte 1,1,8,1\n\t.asciz \".\"\n\t.byte 1,1,8\n"
        << "\t.uleb128 " << std::max<std::size_t>(files_.paths().size(), 2) << '\n';
    for (const auto& path : files_.paths()) out << "\t.asciz " << assembly_string(path) << '\n';
    // The file a line program starts in, as in DebugFiles::directives.
    if (files_.paths().size() == 1) out << "\t.asciz " << assembly_string(files_.paths().front()) << '\n';
    out << label << ".program:\n";
    for (const auto& sequence : line_sequences_) {
        Position state{1, 1, 0, 0, false};
        std::string previous;
        const auto advance = [&](const std::string& next) {
            if (previous.empty()) {
                // DW_LNE_set_address; later rows only need same-section deltas.
                out << "\t.byte 0," << address_bytes + 1 << ",2\n"
                    << (address_bytes == 8 ? "\t.8byte " : "\t.4byte ") << next << '\n';
            } else {
                out << "\t.byte 2\n\t.uleb128 " << next << '-' << previous << '\n';
            }
            previous = next;
        };
        for (const auto& row : sequence.rows) {
            const auto& p = row.position;
            advance(row.label);
            if (state.file != p.file) out << "\t.byte 4\n\t.uleb128 " << p.file << '\n';
            if (state.line != p.line)
                out << "\t.byte 3\n\t.sleb128 " << static_cast<std::int64_t>(p.line) - state.line << '\n';
            if (state.column != p.column) out << "\t.byte 5\n\t.uleb128 " << p.column << '\n';
            if (state.moved != p.moved) out << "\t.byte 6\n"; // DW_LNS_negate_stmt
            if (row.prologue_end) out << "\t.byte 10\n";
            if (p.discriminator) {
                unsigned size = 2; // DW_LNE_set_discriminator and its ULEB operand
                for (auto n = p.discriminator; n >= 128; n >>= 7) ++size;
                out << "\t.byte 0," << size << ",4\n\t.uleb128 " << p.discriminator << '\n';
            }
            out << "\t.byte 1\n"; // DW_LNS_copy
            state = p;
        }
        advance(sequence.end);
        out << "\t.byte 0,1,1\n"; // DW_LNE_end_sequence
    }
    out << label << ".end:\n";
}

std::string DebugInfo::finish(std::string assembly) {
    if (!active()) return assembly;
    const auto& entry = *options_.debug_info;
    Writer writer(format_, (module_.address_bits + 7U) / 8U,
                  options_.section_group ? std::to_string(options_.section_group) + "." : "");
    Scopes scopes;
    Types types(writer, scopes, module_, subtarget_.target(), program_.enumerations);
    const bool line_table = rows_ || (lines() && files_.separate_program());
    // A split function's code is its hot part and its cold part.
    const auto code_ranges = [](const Function& function) {
        if (function.end_label.empty()) return std::vector<Range>{};
        if (function.cold_start.empty())
            return std::vector<Range>{{{function.start}, {function.end_label, function.end_instruction}}};
        return std::vector<Range>{{{function.start}, {function.hot_end, function.split_instruction}},
                                  {{function.cold_start, function.split_instruction},
                                   {function.end_label, function.end_instruction}}};
    };

    Die unit{dw::tag_compile_unit, {}, {}};
    unit.attributes.push_back({dw::at_producer, dw::form_strp,
                               writer.string(std::string(toolchain_version()))});
    unit.attributes.push_back({dw::at_language, dw::form_data2,
                               "\t.2byte " + std::to_string(dw::lang_c_plus_plus_14) + '\n'});
    unit.attributes.push_back({dw::at_name, dw::form_strp, writer.string(name_)});
    unit.attributes.push_back({dw::at_comp_dir, dw::form_strp, writer.string(".")});
    if (line_table) {
        unit.attributes.push_back({dw::at_stmt_list, dw::form_sec_offset,
                                   writer.offset(writer.label("line"), writer.label("line"))});
    }
    if (!functions_.empty()) {
        unit.attributes.push_back({dw::at_low_pc, dw::form_addr, writer.address("0")});
        unit.attributes.push_back({dw::at_ranges, dw::form_sec_offset,
                                   writer.offset(writer.label("ranges"),
                                                 writer.label("rnglists"))});
    }

    const auto add_type = [&](Die& die, hir::TypeId type) {
        if (!entry.types) return;
        if (auto attribute = types.attribute(type)) die.attributes.push_back(std::move(*attribute));
    };
    const auto add_declaration = [&](Die& die, SourceLocation location) {
        if (!line_table) return;
        if (const auto place = position(location)) {
            die.attributes.push_back({dw::at_decl_file, dw::form_udata, "\t" + files_.directive(".uleb128", place->file) + '\n'});
            die.attributes.push_back({dw::at_decl_line, dw::form_udata, udata(place->line)});
        }
    };
    // A home based on the register the CFA is a fixed distance from is
    // described from the frame base, the CFA. An object aligned beyond the
    // stack lives at its home's address rounded up to `rounded`.
    const auto home_bytes = [&](const Function& function, const Home& home, unsigned rounded) {
        if (home.reg >= 32) return std::vector<std::uint8_t>{};
        const std::int64_t bias = rounded && !home.in_register && !home.indirect
            ? static_cast<std::int64_t>(rounded) - 1 : 0;
        std::vector<std::uint8_t> bytes;
        if (home.in_register) {
            bytes.push_back(static_cast<std::uint8_t>(dw::op_reg0 + home.reg));
        } else if (function.base && function.base->first == home.reg) {
            bytes.push_back(static_cast<std::uint8_t>(dw::op_fbreg));
            append_sleb(bytes, home.offset + bias - function.base->second);
        } else {
            bytes.push_back(static_cast<std::uint8_t>(dw::op_breg0 + home.reg));
            append_sleb(bytes, home.offset + bias);
        }
        if (home.indirect) bytes.push_back(static_cast<std::uint8_t>(dw::op_deref));
        if (bias) {
            bytes.push_back(static_cast<std::uint8_t>(dw::op_consts));
            append_sleb(bytes, -static_cast<std::int64_t>(rounded));
            bytes.push_back(static_cast<std::uint8_t>(dw::op_and));
        }
        return bytes;
    };
    const auto add_location = [&](Die& die, const Function& function, const Home& home, unsigned rounded = 0) {
        const auto bytes = home_bytes(function, home, rounded);
        if (!bytes.empty()) die.attributes.push_back({dw::at_location, dw::form_exprloc, expression(bytes)});
    };
    // DW_OP_regval_type and DW_OP_convert refer to base types by
    // unit offset, encoded as a ULEB. Make these the first children
    // so the offsets fit in a byte, independent of strings and scopes.
    std::uint8_t wide_float{}, wide_bits{}, single{};
    const auto narrow_float = [&](unsigned reg) -> std::vector<std::uint8_t> {
        if (reg >= 128) return {};
        if (!wide_float) {
            // DWARF32 v5 header and the root abbreviation number.
            unsigned offset = 12 + 1;
            for (const auto& attr : unit.attributes) {
                switch (attr.form) {
                case dw::form_strp: case dw::form_sec_offset: offset += 4; break;
                case dw::form_data2: offset += 2; break;
                case dw::form_addr: offset += writer.address_bytes(); break;
                default: return {};
                }
            }
            if (offset + 6 >= 128) return {};
            const auto base = [&](unsigned encoding, unsigned size) {
                unit.children.push_back({dw::tag_base_type, {
                    {dw::at_encoding, dw::form_data1, "\t.byte " + std::to_string(encoding) + '\n'},
                    {dw::at_byte_size, dw::form_data1, "\t.byte " + std::to_string(size) + '\n'}}, {}});
                const auto at = offset;
                offset += 3; // Abbreviation, encoding and byte size.
                return static_cast<std::uint8_t>(at);
            };
            wide_float = base(dw::ate_float, 8);
            wide_bits = base(dw::ate_unsigned, 8);
            single = base(dw::ate_float, 4);
        }
        // GDB's floating conversion loses the sign of zero. Compare
        // the register bits with 1 << 63 and produce 1 << 31 directly
        // in that case. The branch skips a conversion and a jump, the
        // jump skips the three operations producing negative zero.
        const auto r = static_cast<std::uint8_t>(reg);
        const bool big = subtarget_.target().data_layout.byte_order == ByteOrder::Big;
        const std::uint8_t branch = big ? 8 : 0, skip = big ? 3 : 0;
        return {dw::op_regval_type, r, wide_bits, dw::op_lit1, dw::op_convert, wide_bits,
                dw::op_constu, 63, dw::op_convert, wide_bits, dw::op_shl, dw::op_eq,
                dw::op_bra, static_cast<std::uint8_t>(8 - branch), branch,
                dw::op_regval_type, r, wide_float, dw::op_convert, single,
                dw::op_skip, static_cast<std::uint8_t>(3 - skip), skip,
                dw::op_lit1, dw::op_lit31, dw::op_shl, dw::op_stack_value};
    };
    const auto location_bytes = [&](auto&& self, const Function& function, const DebugLocation& location,
                                    std::uint64_t value_size)
        -> std::vector<std::uint8_t> {
        std::vector<std::uint8_t> bytes;
        switch (location.kind) {
        case DebugLocation::Kind::None:
            break;
        case DebugLocation::Kind::Composite:
            for (const auto& piece : location.pieces) {
                const auto code = self(self, function, piece, piece.bytes);
                bytes.insert(bytes.end(), code.begin(), code.end());
                bytes.push_back(static_cast<std::uint8_t>(dw::op_piece));
                append_uleb(bytes, piece.bytes);
            }
            break;
        case DebugLocation::Kind::EntryRegister: {
            // The expression stack holds values up to an address's size, and
            // an entry value is the register as it is, not converted.
            if (value_size > writer.address_bytes() || widened(location.reg, value_size)) break;
            bytes = entry_bytes(location.reg);
            bytes.push_back(dw::op_stack_value);
            break;
        }
        case DebugLocation::Kind::Register:
            if (widened(location.reg, value_size)) return narrow_float(location.reg);
            return register_bytes(location.reg);
        case DebugLocation::Kind::Argument:
            // The frame base is the CFA.
            bytes.push_back(static_cast<std::uint8_t>(dw::op_fbreg));
            append_sleb(bytes, location.offset);
            break;
        case DebugLocation::Kind::LocalSlot: {
            const auto found = function.homes.find(location.reg);
            const auto* body = managed_.find(function.source);
            if (found != function.homes.end() && body && location.reg < body->slots.size())
                return home_bytes(function, found->second, body->slots[location.reg].rounded_alignment);
            break;
        }
        case DebugLocation::Kind::Memory: {
            auto offset = location.offset;
            if (subtarget_.target().data_layout.byte_order == ByteOrder::Big && value_size &&
                location.storage_bytes > value_size)
                offset += static_cast<std::int64_t>(location.storage_bytes - value_size);
            if (function.base && function.base->first == location.reg) {
                bytes.push_back(static_cast<std::uint8_t>(dw::op_fbreg));
                append_sleb(bytes, offset - function.base->second);
            } else if (location.reg < 32) {
                bytes.push_back(static_cast<std::uint8_t>(dw::op_breg0 + location.reg));
                append_sleb(bytes, offset);
            } else {
                bytes.push_back(static_cast<std::uint8_t>(dw::op_bregx));
                append_uleb(bytes, location.reg);
                append_sleb(bytes, offset);
            }
            break;
        }
        case DebugLocation::Kind::Constant:
            if (location.is_signed) {
                bytes.push_back(static_cast<std::uint8_t>(dw::op_consts));
                append_sleb(bytes, location.offset);
            } else {
                bytes.push_back(static_cast<std::uint8_t>(dw::op_constu));
                append_uleb(bytes, static_cast<std::uint64_t>(location.offset));
            }
            bytes.push_back(static_cast<std::uint8_t>(dw::op_stack_value));
            break;
        }
        return bytes;
    };
    // The object whose address `location` holds.
    const auto pointee_bytes = [&](const Function& function, DebugLocation location) {
        if (location.kind == DebugLocation::Kind::Register) {
            location.kind = DebugLocation::Kind::Memory;
            return location_bytes(location_bytes, function, location, 0);
        }
        if (location.kind != DebugLocation::Kind::Memory) return std::vector<std::uint8_t>{};
        auto bytes = location_bytes(location_bytes, function, location, writer.address_bytes());
        bytes.push_back(static_cast<std::uint8_t>(dw::op_deref));
        return bytes;
    };
    // Takes the pieces of `place` that nothing holds from `whole`.
    const auto completed = [](const DebugLocation& place, const DebugLocation& whole) {
        using Kind = DebugLocation::Kind;
        if (place.kind != Kind::Composite || (whole.kind != Kind::Composite && whole.kind != Kind::Argument)) return place;
        DebugLocation result{Kind::Composite};
        std::uint64_t begin = 0;
        for (const auto& piece : place.pieces) {
            const auto end = begin + piece.bytes;
            std::vector<DebugLocation> found;
            std::uint64_t cursor = 0;
            if (piece.kind == Kind::None && whole.kind == Kind::Argument) {
                found.push_back({Kind::Argument, 0, whole.offset + static_cast<std::int64_t>(begin)});
                found.back().bytes = piece.bytes;
            } else if (piece.kind == Kind::None) {
                for (const auto& part : whole.pieces) {
                    if (cursor >= begin && cursor + part.bytes <= end) found.push_back(part);
                    cursor += part.bytes;
                }
            }
            cursor = 0;
            for (const auto& part : found) cursor += part.bytes;
            if (found.empty() || cursor != piece.bytes) result.pieces.push_back(piece);
            else result.pieces.insert(result.pieces.end(), found.begin(), found.end());
            begin = end;
        }
        return result;
    };
    // Until the first instruction has run, the registers of an entry value
    // still hold it. A debugger can stop there, at the start of a leaf.
    const auto arrived = [](DebugLocation place) {
        const auto arrive = [](DebugLocation& part) {
            if (part.kind == DebugLocation::Kind::EntryRegister) part.kind = DebugLocation::Kind::Register;
        };
        arrive(place);
        for (auto& piece : place.pieces) arrive(piece);
        return place;
    };
    // GDB looks for an entry value inside an inlined function in the wrong
    // caller, where another value can be in the register.
    const auto without_entries = [](DebugLocation place) {
        const auto drop = [](DebugLocation& part) {
            if (part.kind == DebugLocation::Kind::EntryRegister) part.kind = DebugLocation::Kind::None;
        };
        drop(place);
        for (auto& piece : place.pieces) drop(piece);
        return place;
    };
    // A variable whose place changes has a list in .debug_loclists.
    std::vector<std::pair<std::string, std::vector<std::pair<Range, std::vector<std::uint8_t>>>>>
        location_lists;
    const auto add_placements = [&](Die& die, const Function& function, std::uint32_t variable,
                                    const std::vector<Range>* scope = nullptr,
                                    const DebugLocation* fallback = nullptr, bool physical_entry = false,
                                    bool inlined = false) {
        const auto found = function.placements.find(variable);
        std::vector<std::pair<Range, std::vector<std::uint8_t>>> entries;
        const auto& body = *managed_.find(function.source);
        const auto& declared = body.debug_variables[variable];
        const auto size = hir::natural_size(module_, declared.type, subtarget_.target()).value_or(0);
        // A record in the caller's storage is bound to its address: the
        // result, without a home, or an argument read through its pointer.
        const bool addressed = mir::read_through_pointer(body, declared, module_) ||
            (mir::built_in_result(body, declared) && !function.homes.contains(declared.slot->value));
        std::optional<DebugLocation> usable;
        if (inlined && fallback) {
            usable = without_entries(*fallback);
            fallback = usable->kind == DebugLocation::Kind::None ? nullptr : &*usable;
        }
        const auto place = [&](const Range& range, const DebugLocation& held) {
            const auto location = inlined ? without_entries(held) : held;
            auto bytes = addressed ? pointee_bytes(function, location)
                                   : location_bytes(location_bytes, function,
                                                    fallback ? completed(location, *fallback) : location, size);
            if (bytes.empty()) return;
            if (!scope) {
                entries.emplace_back(range, std::move(bytes));
                return;
            }
            auto at = std::lower_bound(scope->begin(), scope->end(), range.begin.instruction,
                [](const Range& part, std::size_t instruction) { return part.end.instruction <= instruction; });
            for (; at != scope->end() && at->begin.instruction < range.end.instruction; ++at) {
                const auto& begin = at->begin.instruction > range.begin.instruction ? at->begin : range.begin;
                const auto& end = at->end.instruction < range.end.instruction ? at->end : range.end;
                if (begin.instruction < end.instruction)
                    entries.emplace_back(Range{begin, end}, bytes);
            }
        };
        if (found != function.placements.end()) for (const auto& [range, location] : found->second) {
            auto rest = range;
            const auto direct = arrived(location);
            const auto& entered = function.entry_end;
            if (direct != location && !entered.label.empty() && range.begin.instruction < entered.instruction) {
                rest.begin = entered;
                place({range.begin, range.end.instruction < entered.instruction ? range.end : entered}, direct);
            }
            if (rest.begin.instruction < rest.end.instruction) place(rest, location);
        }
        if (fallback) {
            const auto bytes = location_bytes(location_bytes, function, *fallback, size);
            if (entries.empty() && !physical_entry) {
                die.attributes.push_back({dw::at_location, dw::form_exprloc, expression(bytes)});
                return true;
            }
            // Fill gaps independently in each section and lexical range.
            std::vector<std::pair<Range, std::vector<std::uint8_t>>> complete;
            auto at = entries.begin();
            for (const auto& range : *scope) {
                auto cursor = range.begin;
                while (at != entries.end() && at->first.begin.instruction < range.end.instruction) {
                    if (cursor.instruction < at->first.begin.instruction)
                        complete.emplace_back(Range{cursor, at->first.begin}, bytes);
                    cursor = at->first.end;
                    complete.push_back(std::move(*at++));
                }
                if (cursor.instruction < range.end.instruction)
                    complete.emplace_back(Range{cursor, range.end}, bytes);
            }
            if (physical_entry)
                complete.insert(complete.begin(), {Range{{function.start}, function.entry_end},
                    location_bytes(location_bytes, function, arrived(*fallback), size)});
            entries = std::move(complete);
        }
        if (entries.empty()) return false;
        auto label = writer.label("loc." + std::to_string(location_lists.size()));
        die.attributes.push_back({dw::at_location, dw::form_sec_offset,
                                  writer.offset(label, writer.label("loclists"))});
        location_lists.emplace_back(std::move(label), std::move(entries));
        return true;
    };
    // An unmodified by-value parameter can always use its incoming
    // pieces, including where no selected instruction reads it.
    const auto in_place = [&](const Function& function, std::size_t index) {
        const auto* body = managed_.find(function.source);
        return body && index < body->parameters.size() &&
            body->values[body->parameters[index].value].parameter_stack_address;
    };
    const auto parameter_entry = [&](const Function& function, unsigned index) -> std::optional<DebugLocation> {
        const auto it = interfaces_.find(function.source.value);
        if (it == interfaces_.end() || index >= it->second.size()) return {};
        struct Part {
            std::uint64_t offset, bytes;
            DebugLocation place;
        };
        std::vector<StackPiece> stacked;
        if (const auto found = stack_interfaces_.find(function.source.value);
            found != stack_interfaces_.end() && function.frame && !function.refills_arguments)
            stacked = found->second[index];
        // A record that is read where it arrived is there in one piece.
        if (in_place(function, index))
            return stacked.empty() ? std::nullopt : std::optional(DebugLocation{DebugLocation::Kind::Argument, 0,
                stacked.front().place - static_cast<std::int64_t>(stacked.front().offset)});
        std::vector<Part> pieces;
        for (const auto& part : it->second[index])
            pieces.push_back({part.offset, part.bytes, {DebugLocation::Kind::EntryRegister, part.reg}});
        for (const auto& part : stacked)
            pieces.push_back({part.offset, part.bytes, {DebugLocation::Kind::Argument, 0, part.place}});
        std::ranges::stable_sort(pieces, {}, &Part::offset);
        const auto& parameter = module_.function(function.source).parameters[index];
        const auto size = parameter.mode == ParameterMode::In
            ? hir::natural_size(module_, parameter.type, subtarget_.target()).value_or(0)
            : writer.address_bytes();
        if (pieces.empty() || !size) return {};
        DebugLocation composite{DebugLocation::Kind::Composite};
        std::uint64_t cursor = 0;
        for (const auto& part : pieces) {
            if (part.offset != cursor || !part.bytes || cursor + part.bytes > size) return {};
            auto piece = part.place;
            if (part.bytes == size) return piece;
            piece.bytes = part.bytes;
            composite.pieces.push_back(std::move(piece));
            cursor += part.bytes;
        }
        return cursor == size ? std::optional{std::move(composite)} : std::nullopt;
    };
    const auto add_home = [&](Die& die, const Function& function, const mir::ManagedSlot& slot,
                              std::optional<std::uint32_t> variable = {}, const std::vector<Range>* scope = nullptr) {
        const auto found = function.homes.find(slot.id.value);
        if (found == function.homes.end() && slot.result && variable)
            (void)add_placements(die, function, *variable, scope);
        if (found == function.homes.end() || found->second.name != slot.name) return;
        if (!found->second.shared) add_location(die, function, found->second, slot.rounded_alignment);
        else if (variable) (void)add_placements(die, function, *variable, scope);
    };
    // A C++ debugger names a function by demangling its linkage name, so a
    // definition carries one only when the mangling says debuggers demangle
    // its names and one of its rules named the definition.
    const auto* mangling = model_registry().find_mangling(options_.mangling);
    const auto add_identity = [&](Die& die, const hir::Function& entity,
                                  const std::string& name, bool definition = true) {
        const bool demangled = mangling && mangling->debug_linkage_names &&
            (entity.linkage == Linkage::Global || mangling->local);
        if (entity.link_symbol != name && (!definition || demangled)) {
            die.attributes.push_back({dw::at_linkage_name, dw::form_strp,
                                      writer.string(entity.link_symbol)});
        }
        die.attributes.push_back({dw::at_name, dw::form_strp, writer.string(name)});
        if (mir::shared_operation(entity))
            die.attributes.push_back({dw::at_artificial, dw::form_flag_present, {}});
        add_declaration(die, entity.location);
        add_type(die, entity.result_type);
        if (entity.linkage == Linkage::Global) {
            die.attributes.push_back({dw::at_external, dw::form_flag_present, {}});
        }
    };
    // Code bounds: one range as an address and a length, several as a list
    // in .debug_rnglists.
    std::vector<std::pair<std::string, std::vector<Range>>> range_lists;
    const auto add_ranges = [&](Die& die, const std::vector<Range>& ranges) {
        if (ranges.size() == 1) {
            const auto& range = ranges.front();
            die.attributes.push_back({dw::at_low_pc, dw::form_addr, writer.address(range.begin.label)});
            die.attributes.push_back({dw::at_high_pc, dw::form_data4,
                                      "\t.4byte " + range.end.label + '-' + range.begin.label + '\n'});
            return;
        }
        auto label = writer.label("ranges." + std::to_string(range_lists.size()));
        die.attributes.push_back({dw::at_ranges, dw::form_sec_offset,
                                  writer.offset(label, writer.label("rnglists"))});
        range_lists.emplace_back(std::move(label), ranges);
    };
    // The abstract instance of each inlined function, which its inlined
    // copies name as their origin.
    std::unordered_map<std::uint32_t, std::string> abstracts;
    std::unordered_map<std::uint32_t, std::map<std::uint32_t, const mir::DebugVariable*>> inline_locals;
    if (entry.variables) {
        for (const auto& body : managed_.functions) {
            for (const auto& variable : body.debug_variables) {
                if (!variable.inline_site || variable.parameter || variable.fragment) continue;
                const auto callee = body.inline_sites[variable.inline_site->value].callee;
                inline_locals[callee.value].try_emplace(variable.origin, &variable);
            }
        }
    }
    // GDB inherits unmatched children of an abstract instance. Give the
    // abstract declarations the same lexical parents as the concrete ones.
    using SourcePoint = std::pair<const SourceFile*, std::size_t>;
    struct AbstractScopes {
        std::map<SourcePoint, std::size_t> at;
        std::vector<std::size_t> parents{0};
        std::map<std::uint32_t, std::size_t> locals;
    };
    std::unordered_map<std::uint32_t, AbstractScopes> abstract_scopes;
    std::set<std::uint32_t> needed_abstracts;
    using BlockOrigin = std::pair<hir::FunctionId, std::size_t>;
    std::unordered_map<const Scope*, BlockOrigin> block_origins;
    for (const auto& function : functions_) {
        const auto* body = managed_.find(function.source);
        if (!body) continue;
        const auto& tree = function.scopes;
        for (std::size_t id = 1; id < tree.nodes.size(); ++id) {
            const auto& node = tree.nodes[id];
            if (node.site) {
                const auto callee = body->inline_sites[node.site->value].callee;
                if (!node.ranges.empty()) needed_abstracts.insert(callee.value);
                block_origins.emplace(&node, BlockOrigin{callee, 0});
            } else if (const auto parent = block_origins.find(&tree.nodes[node.parent]); parent != block_origins.end()) {
                const auto [callee, enclosing] = parent->second;
                auto& blocks = abstract_scopes[callee.value];
                auto [at, inserted] = blocks.at.try_emplace({node.begin.file, node.begin.offset}, blocks.parents.size());
                if (inserted) blocks.parents.push_back(enclosing);
                block_origins.emplace(&node, BlockOrigin{callee, at->second});
            }
        }
        for (std::size_t id = 0; id < body->debug_variables.size(); ++id) {
            const auto& local = body->debug_variables[id];
            if (!local.inline_site || local.parameter || local.fragment) continue;
            const auto [callee, block] = block_origins.at(&tree.nodes[tree.variables[id]]);
            abstract_scopes[callee.value].locals.try_emplace(local.origin, block);
        }
    }
    const auto abstract_block = [&](hir::FunctionId callee, std::size_t block) {
        return writer.label("abstract." + std::to_string(callee.value) + ".block." + std::to_string(block));
    };
    const auto abstract_variable = [&](hir::FunctionId callee, std::uint32_t index) {
        return writer.label("abstract." + std::to_string(callee.value) + ".var." + std::to_string(index));
    };
    const auto describe_variable = [&](Die& die, const std::string& name,
                                       SourceLocation location, hir::TypeId type) {
        die.attributes.push_back({dw::at_name, dw::form_strp, writer.string(name)});
        add_declaration(die, location);
        add_type(die, type);
    };
    const auto abstract = [&](hir::FunctionId callee) {
        if (const auto found = abstracts.find(callee.value); found != abstracts.end())
            return found->second;
        const auto& entity = module_.function(callee);
        auto path = name_components(source_name(entity));
        const auto name = path.back();
        path.pop_back();
        Die die{dw::tag_subprogram, {}, {},
                writer.label("abstract." + std::to_string(callee.value))};
        add_identity(die, entity, name);
        die.attributes.push_back({dw::at_inline, dw::form_data1,
                                  "\t.byte " + std::to_string(dw::inl_inlined) + '\n'});
        if (entry.variables) {
            for (std::uint32_t index = 0; index < entity.parameters.size(); ++index) {
                const auto& parameter = entity.parameters[index];
                Die item{dw::tag_formal_parameter, {}, {}, abstract_variable(callee, index)};
                describe_variable(item, parameter.name, parameter.location, parameter.type);
                die.children.push_back(std::move(item));
            }
            if (const auto found = inline_locals.find(callee.value); found != inline_locals.end()) {
                auto& layout = abstract_scopes[callee.value];
                std::vector<Die> blocks(layout.parents.size());
                for (std::size_t id = 1; id < blocks.size(); ++id)
                    blocks[id] = {dw::tag_lexical_block, {}, {}, abstract_block(callee, id)};
                for (const auto& [index, variable] : found->second) {
                    Die item{dw::tag_variable, {}, {}, abstract_variable(callee, index)};
                    describe_variable(item, variable->name, variable->location, variable->type);
                    const auto block = layout.locals[index];
                    (block ? blocks[block] : die).children.push_back(std::move(item));
                }
                for (auto id = blocks.size(); id-- > 1;) {
                    const auto parent = layout.parents[id];
                    (parent ? blocks[parent] : die).children.push_back(std::move(blocks[id]));
                }
            }
        }
        abstracts.emplace(callee.value, die.label);
        auto label = die.label;
        scopes.add(path, std::move(die));
        return label;
    };
    // Out-of-line bodies can precede their callers.
    for (const auto id : needed_abstracts) (void)abstract(hir::FunctionId{id});
    const auto add_origin = [&](Die& die, const std::string& label) {
        die.attributes.push_back({dw::at_abstract_origin, dw::form_ref4, writer.reference(label)});
    };
    const auto alias_die = [&](const TypeRequirement& alias, const std::string& name) {
        Die die{dw::tag_typedef, {}, {}};
        describe_variable(die, name, alias.location, module_.intern_type(alias.type));
        return die;
    };
    // Keep each concrete scope in one text section, including its children.
    // A split function can have one concrete instance in each part.
    const auto add_scopes = [&](Die& die, const Function& function, const mir::ManagedFunction& body) {
        const auto& tree = function.scopes;
        const auto used = mir::accessed_slots(body);
        const auto traced = mir::traced_variables(body, module_, options_);
        for (bool cold : {false, true}) {
            if (cold && function.cold_start.empty()) break;
            std::vector<std::optional<Die>> nodes(tree.nodes.size());
            std::vector<std::vector<Range>> parts(tree.nodes.size());
            for (std::size_t id = 1; id < tree.nodes.size(); ++id) {
                const auto& node = tree.nodes[id];
                auto& ranges = parts[id];
                for (const auto& range : node.ranges)
                    if (function.cold_start.empty() || (range.begin.instruction >= function.split_instruction) == cold)
                        ranges.push_back(range);
                if (ranges.empty() && (node.site || !node.ranges.empty() || cold)) continue;
                if (node.parent && !nodes[node.parent]) continue;
                Die item{node.site ? dw::tag_inlined_subroutine : dw::tag_lexical_block, {}, {}};
                if (node.site) {
                    const auto& call = body.inline_sites[node.site->value];
                    item.attributes.push_back({dw::at_abstract_origin, dw::form_ref4,
                                               writer.reference(abstract(call.callee))});
                    add_ranges(item, ranges);
                    if (const auto place = position(call.location)) {
                        item.attributes.push_back({dw::at_call_file, dw::form_udata,
                            "\t" + files_.directive(".uleb128", place->file) + '\n'});
                        item.attributes.push_back({dw::at_call_line, dw::form_udata, udata(place->line)});
                        item.attributes.push_back({dw::at_call_column, dw::form_udata, udata(place->column)});
                    }
                } else {
                    if (const auto at = block_origins.find(&node); at != block_origins.end()) {
                        const auto [callee, block] = at->second;
                        if (inline_locals.contains(callee.value))
                            add_origin(item, abstract_block(callee, block));
                    } else if (abstracts.contains(function.source.value) && inline_locals.contains(function.source.value)) {
                        const auto& layout = abstract_scopes.at(function.source.value);
                        const auto block = layout.at.find({node.begin.file, node.begin.offset});
                        if (block != layout.at.end())
                            add_origin(item, abstract_block(function.source, block->second));
                    }
                    add_ranges(item, ranges);
                }
                for (const auto* alias : node.aliases) item.children.push_back(alias_die(*alias, alias->name));
                nodes[id] = std::move(item);
            }
            if (entry.variables) for (std::uint32_t index = 0; index < body.debug_variables.size(); ++index) {
                const auto& var = body.debug_variables[index];
                if (var.fragment || var.output_channel || (var.parameter && !var.inline_site)) continue;
                const auto node = tree.variables[index];
                if (node ? !nodes[node] : cold) continue;
                Die child{var.parameter ? dw::tag_formal_parameter : dw::tag_variable, {}, {}};
                if (var.inline_site) {
                    const auto callee = body.inline_sites[var.inline_site->value].callee;
                    child.attributes.push_back({dw::at_abstract_origin, dw::form_ref4,
                                                writer.reference(abstract_variable(callee, var.origin))});
                } else if (abstracts.contains(function.source.value) &&
                           inline_locals[function.source.value].contains(index)) {
                    add_origin(child, abstract_variable(function.source, index));
                } else {
                    describe_variable(child, var.name, var.location, var.type);
                }
                const auto* ranges = node ? &parts[node] : nullptr;
                if (var.constant_storage) {
                    const auto& object = module_.object(*var.constant_storage);
                    const auto address = assembly_symbol(format_, object.link_symbol);
                    child.attributes.push_back({dw::at_location, dw::form_exprloc,
                        udata(1 + writer.address_bytes()) + "\t.byte " +
                            std::to_string(dw::op_addr) + '\n' + writer.address(address)});
                } else if (traced[index]) {
                    (void)add_placements(child, function, index, ranges, nullptr, false, var.inline_site.has_value());
                } else if (var.slot && used[var.slot->value]) {
                    // Forwarding can leave only a later lane update in a
                    // vector's slot. Its initial value lives in the register
                    // or spill that supplied that update.
                    const auto& slot = body.slots[var.slot->value];
                    if (module_.type(var.type).kind != hir::Type::Kind::Vector ||
                        slot.address_taken || slot.is_volatile ||
                        !add_placements(child, function, index, ranges, nullptr, false, var.inline_site.has_value()))
                        add_home(child, function, slot, index, ranges);
                } else if (var.argument) {
                    auto variable = index;
                    std::optional<DebugLocation> fallback;
                    if (var.argument->kind == mir::DebugArgument::Kind::Constant) {
                        const auto bytes = hir::natural_size(module_, var.type, subtarget_.target()).value_or(0);
                        if (bytes && bytes <= 8)
                            fallback = DebugLocation{DebugLocation::Kind::Constant, 0,
                                static_cast<std::int64_t>(var.argument->value)};
                    } else {
                        const auto parameter = static_cast<unsigned>(var.argument->value);
                        fallback = parameter_entry(function, parameter);
                        // Reuse the caller's direct locations when it still
                        // holds the actual argument throughout this copy.
                        for (std::uint32_t id = 0; id < body.debug_variables.size(); ++id) {
                            const auto& owner = body.debug_variables[id];
                            if (!owner.inline_site && owner.parameter == parameter && !owner.slot &&
                                function.placements.contains(id)) {
                                variable = id;
                                break;
                            }
                        }
                    }
                    (void)add_placements(child, function, variable, ranges, fallback ? &*fallback : nullptr, false, true);
                } else (void)add_placements(child, function, index, ranges, nullptr, false, var.inline_site.has_value());
                (node ? *nodes[node] : die).children.push_back(std::move(child));
            }
            for (auto id = nodes.size(); id-- > 1;) {
                if (!nodes[id]) continue;
                const auto parent = tree.nodes[id].parent;
                (parent ? *nodes[parent] : die).children.push_back(std::move(*nodes[id]));
            }
        }
    };

    std::set<std::uint32_t> call_origins;
    for (const auto& function : functions_)
        for (const auto& site : function.calls) if (site.callee) call_origins.insert(site.callee->value);
    const auto subprogram_label = [&](hir::FunctionId id) {
        return writer.label("subprogram." + std::to_string(id.value));
    };
    auto external_declarations = call_origins;
    for (const auto& function : functions_) external_declarations.erase(function.source.value);
    for (const auto id : external_declarations) {
        const auto& callee = module_.function(hir::FunctionId{id});
        auto path = name_components(source_name(callee));
        const auto name = path.back();
        path.pop_back();
        Die declaration{dw::tag_subprogram, {}, {}, subprogram_label(callee.id)};
        add_identity(declaration, callee, name, false);
        // An external call target has no address in this unit. Give the
        // debugger the symbol even when the source name spells it verbatim.
        if (callee.link_symbol == name)
            declaration.attributes.push_back({dw::at_linkage_name, dw::form_strp,
                                              writer.string(callee.link_symbol)});
        declaration.attributes.push_back({dw::at_declaration, dw::form_flag_present, {}});
        scopes.add(path, std::move(declaration));
    }

    for (const auto& function : functions_) {
        const auto& entity = module_.function(function.source);
        auto path = name_components(source_name(entity));
        const auto name = path.back();
        path.pop_back();
        Die die{dw::tag_subprogram, {}, {}};
        // An interior entry has a PC, but the containing subprogram
        // owns the range and the line rows. Avoid partially overlapping
        // sibling ranges, which debuggers cannot disambiguate.
        const auto describe_code = [&](Die& node) {
            if (function.end_label.empty())
                node.attributes.push_back({dw::at_entry_pc, dw::form_addr, writer.address(function.start)});
            else add_ranges(node, code_ranges(function));
        };
        if (const auto it = managed_.merged_functions.find(function.source.value);
            it != managed_.merged_functions.end()) {
            for (const auto id : it->second) {
                const auto& alias = module_.function(id);
                auto names = name_components(source_name(alias));
                Die entry_die{dw::tag_subprogram, {}, {}};
                describe_code(entry_die);
                add_identity(entry_die, alias, names.back());
                if (entry.variables) {
                    for (const auto& p : alias.parameters) {
                        Die item{dw::tag_formal_parameter, {}, {}};
                        describe_variable(item, p.name, p.location, p.type);
                        entry_die.children.push_back(std::move(item));
                    }
                }
                names.pop_back();
                scopes.add(names, std::move(entry_die));
            }
        }
        if (call_origins.contains(function.source.value)) die.label = subprogram_label(function.source);
        describe_code(die);
        if (function.frame) {
            die.attributes.push_back({dw::at_frame_base, dw::form_exprloc,
                                      expression({static_cast<std::uint8_t>(dw::op_call_frame_cfa)})});
        }
        const auto origin = abstracts.find(function.source.value);
        if (origin != abstracts.end()) add_origin(die, origin->second);
        else add_identity(die, entity, name);
        const auto* body = managed_.find(function.source);
        if (entry.variables) {
            // Parameters, then the locals with source names. A variable whose
            // slot MIR no longer accesses, or that has no home, has no
            // location; one whose cell was promoted is where its values are.
            const auto used = body ? mir::accessed_slots(*body) : std::vector<bool>{};
            const auto traced = body ? mir::traced_variables(*body, module_, options_) : std::vector<bool>{};
            const auto* variables = body ? &body->debug_variables : nullptr;
            std::vector<std::optional<std::uint32_t>> parameter_variables(entity.parameters.size());
            for (std::uint32_t index = 0; variables && index < variables->size(); ++index) {
                const auto& var = (*variables)[index];
                const auto parameter = var.parameter;
                if (!var.inline_site && parameter && *parameter < parameter_variables.size() &&
                    !(var.output_channel && returns_parameter_cell(entity, *parameter)))
                    parameter_variables[*parameter] = index;
            }
            const auto held_slot = [&](const mir::DebugVariable& variable) -> const mir::ManagedSlot* {
                if (!variable.slot || variable.slot->value >= body->slots.size() ||
                    !used[variable.slot->value])
                    return nullptr;
                return &body->slots[variable.slot->value];
            };
            for (std::size_t index = 0; index < entity.parameters.size(); ++index) {
                const auto& parameter = entity.parameters[index];
                const auto variable = parameter_variables[index];
                const auto* var = variable ? &(*variables)[*variable] : nullptr;
                Die item{dw::tag_formal_parameter, {}, {}};
                if (origin != abstracts.end()) {
                    add_origin(item, abstract_variable(function.source, static_cast<std::uint32_t>(index)));
                    if (var && var->output_channel) add_type(item, var->type);
                } else {
                    describe_variable(item, parameter.name, parameter.location,
                                      var && var->output_channel ? var->type : parameter.type);
                }
                // A parameter cell holds the current value; an `in` value
                // without one keeps the value's own home.
                const mir::ManagedSlot* cell{};
                if (var) {
                    cell = held_slot(*var);
                } else {
                    for (std::size_t slot = 0; body && !cell && slot < body->slots.size(); ++slot) {
                        if (body->slots[slot].source_parameter == index && used[slot])
                            cell = &body->slots[slot];
                    }
                }
                const bool captured = body && index < body->parameters.size() &&
                    body->values[body->parameters[index].value].parameter_fields;
                if (cell && variable && traced[*variable]) {
                    (void)add_placements(item, function, *variable);
                } else if (cell && !captured) {
                    add_home(item, function, *cell, variable);
                } else if (const auto found = function.parameter_homes.find(index);
                           !captured && parameter.mode == ParameterMode::In &&
                           found != function.parameter_homes.end()) {
                    add_location(item, function, found->second);
                } else if (var) {
                    // A scalarized record only has reads of its original value.
                    // A cell that is gone tells nothing about assignments.
                    const bool assigned = std::ranges::any_of(body->debug_bindings, [&](const mir::DebugBinding& binding) {
                        const auto& part = body->debug_variables[binding.variable.value].fragment;
                        if ((part ? part->variable : binding.variable).value != *variable) return false;
                        const auto* value = binding.value ? &body->values[binding.value->value] : nullptr;
                        return !value || value->kind != mir::ValueKind::Parameter || value->parameter_index != index;
                    });
                    const bool there = in_place(function, index);
                    const auto fallback = captured || there || (!var->slot && !assigned)
                        ? parameter_entry(function, static_cast<unsigned>(index)) : std::nullopt;
                    auto ranges = code_ranges(function);
                    const bool physical_entry = fallback && !there && !function.entry_end.label.empty();
                    if (physical_entry) ranges.front().begin = function.entry_end;
                    (void)add_placements(item, function, *variable, &ranges, fallback ? &*fallback : nullptr,
                                         physical_entry);
                }
                die.children.push_back(std::move(item));
            }
            if (!variables || variables->empty()) {
                for (std::uint32_t slot = 0; body && slot < body->slots.size(); ++slot) {
                    const auto& local = body->slots[slot];
                    if (local.source_parameter || local.name.empty() ||
                        local.name.front() == '$')
                        continue;
                    Die item{dw::tag_variable, {}, {}};
                    item.attributes.push_back({dw::at_name, dw::form_strp,
                                               writer.string(local.name)});
                    add_declaration(item, local.location);
                    add_type(item, local.type);
                    if (used[slot]) add_home(item, function, local);
                    die.children.push_back(std::move(item));
                }
            }
        }
        if (body) {
            for (const auto* alias : function.scopes.nodes[0].aliases)
                die.children.push_back(alias_die(*alias, alias->name));
            add_scopes(die, function, *body);
        }
        if (!function.calls.empty()) die.attributes.push_back({dw::at_call_all_calls, dw::form_flag_present, {}});
        for (const auto& site : function.calls) {
            Die call{dw::tag_call_site, {}, {}};
            if (site.callee)
                call.attributes.push_back({dw::at_call_origin, dw::form_ref4, writer.reference(subprogram_label(*site.callee))});
            if (site.tail) call.attributes.push_back({dw::at_call_tail_call, dw::form_flag_present, {}});
            call.attributes.push_back({site.tail ? dw::at_call_pc : dw::at_call_return_pc, dw::form_addr, writer.address(site.pc)});
            for (const auto& [reg, code] : site.arguments) {
                Die arg{dw::tag_call_site_parameter, {}, {}};
                arg.attributes.push_back({dw::at_location, dw::form_exprloc, expression(register_bytes(reg))});
                std::vector<std::uint8_t> bytes;
                for (const auto& part : code) {
                    if (const auto op = std::get_if<std::uint8_t>(&part)) {
                        bytes.push_back(*op);
                        continue;
                    }
                    const auto& value = std::get<DebugLocation>(part);
                    if (value.kind == DebugLocation::Kind::Register) {
                        bytes.push_back(dw::op_bregx);
                        append_uleb(bytes, value.reg);
                        append_sleb(bytes, 0);
                    } else {
                        auto leaf = location_bytes(location_bytes, function, value, value.bytes);
                        if (leaf.empty()) {
                            bytes.clear();
                            break;
                        }
                        if (value.kind == DebugLocation::Kind::Memory) {
                            leaf.push_back(dw::op_deref_size);
                            leaf.push_back(static_cast<std::uint8_t>(value.bytes));
                        } else {
                            // DW_AT_call_value is a value expression.
                            leaf.pop_back();
                        }
                        bytes.insert(bytes.end(), leaf.begin(), leaf.end());
                    }
                }
                if (bytes.empty()) continue;
                arg.attributes.push_back({dw::at_call_value, dw::form_exprloc, expression(bytes)});
                call.children.push_back(std::move(arg));
            }
            die.children.push_back(std::move(call));
        }
        scopes.add(path, std::move(die));
    }

    if (entry.types) {
        std::set<std::string> names;
        for (const auto& alias : program_.required_types) {
            if (alias.kind == TypeRequirement::Kind::GenericInterface || alias.name.empty() ||
                !names.insert(alias.name).second) continue;
            auto path = name_components(alias.name);
            const auto name = path.back();
            path.pop_back();
            scopes.add(path, alias_die(alias, name));
        }
    }
    if (entry.variables) {
        for (const auto& object : module_.objects) {
            if (!object.definition || (object.is_thread_local && format_ == ObjectFormat::Coff) ||
                object.alias_target || object.weakref_target)
                continue;
            auto path = name_components(object.source_name);
            const auto name = path.back();
            path.pop_back();
            Die die{dw::tag_variable, {}, {}};
            die.attributes.push_back({dw::at_name, dw::form_strp, writer.string(name)});
            add_declaration(die, object.location);
            add_type(die, object.type);
            if (object.linkage == Linkage::Global)
                die.attributes.push_back({dw::at_external, dw::form_flag_present, {}});
            // A discarded object has no storage: its value is optimized out.
            if (object.discarded || (object.is_thread_local && !subtarget_.target().dwarf_dtprel)) {
                scopes.add(path, std::move(die));
                continue;
            }
            const auto address = object.fixed_address
                ? std::to_string(*object.fixed_address)
                : assembly_symbol(format_, object.link_symbol);
            die.attributes.push_back({dw::at_location, dw::form_exprloc,
                                      object.is_thread_local
                                          ? writer.tls_location(subtarget_.target(), address)
                                          : udata(1 + writer.address_bytes()) + "\t.byte " +
                                          std::to_string(dw::op_addr) + '\n' +
                                          writer.address(address)});
            scopes.add(path, std::move(die));
        }
    }
    scopes.build(writer, {}, unit);

    Abbreviations abbreviations;
    std::ostringstream info;
    write_die(info, unit, abbreviations);

    std::ostringstream sections;
    const auto abbrev = writer.label("abbrev");
    sections << writer.section("debug_abbrev") << abbrev << ":\n"
             << abbreviations.table();
    const auto info_start = writer.label("info");
    const auto info_begin = writer.label("info.begin");
    const auto info_end = writer.label("info.end");
    sections << writer.section("debug_info") << info_start << ":\n"
             << "\t.4byte " << info_end << '-' << info_begin << '\n'
             << info_begin << ":\n\t.2byte 5\n\t.byte " << dw::ut_compile
             << "\n\t.byte " << writer.address_bytes() << '\n'
             << writer.offset(abbrev, abbrev) << info.str() << info_end << ":\n";
    if (!functions_.empty()) {
        const auto start = writer.label("rnglists");
        const auto begin = writer.label("rnglists.begin");
        const auto end = writer.label("rnglists.end");
        sections << writer.section("debug_rnglists") << start << ":\n"
                 << "\t.4byte " << end << '-' << begin << '\n' << begin
                 << ":\n\t.2byte 5\n\t.byte " << writer.address_bytes()
                 << "\n\t.byte 0\n\t.4byte 0\n" << writer.label("ranges") << ":\n";
        const auto list = [&](const std::vector<Range>& ranges) {
            for (const auto& range : ranges) {
                sections << "\t.byte " << dw::rle_start_length << '\n'
                         << writer.address(range.begin.label) << "\t.uleb128 "
                         << range.end.label << '-' << range.begin.label << '\n';
            }
            sections << "\t.byte " << dw::rle_end_of_list << '\n';
        };
        std::vector<Range> code;
        for (const auto& function : functions_) {
            const auto ranges = code_ranges(function);
            code.insert(code.end(), ranges.begin(), ranges.end());
        }
        list(code);
        for (const auto& [label, ranges] : range_lists) {
            sections << label << ":\n";
            list(ranges);
        }
        sections << end << ":\n";
    }
    if (!location_lists.empty()) {
        const auto start = writer.label("loclists");
        const auto begin = writer.label("loclists.begin");
        const auto end = writer.label("loclists.end");
        sections << writer.section("debug_loclists") << start << ":\n"
                 << "\t.4byte " << end << '-' << begin << '\n' << begin
                 << ":\n\t.2byte 5\n\t.byte " << writer.address_bytes()
                 << "\n\t.byte 0\n\t.4byte 0\n";
        for (const auto& [label, entries] : location_lists) {
            sections << label << ":\n";
            for (const auto& [range, bytes] : entries) {
                sections << "\t.byte " << dw::lle_start_length << '\n'
                         << writer.address(range.begin.label) << "\t.uleb128 "
                         << range.end.label << '-' << range.begin.label << '\n';
                sections << expression(bytes);
            }
            sections << "\t.byte " << dw::lle_end_of_list << '\n';
        }
        sections << end << ":\n";
    }
    sections << writer.strings();
    if (line_table) {
        sections << writer.section("debug_line") << writer.label("line") << ":\n";
        if (files_.separate_program()) write_line_program(sections, writer.label("line"), writer.address_bytes());
    }

    std::string header;
    if (line_table && !files_.separate_program()) files_.used = true;
    if (frames() && !entry.eh_frame) {
        const bool unwind_tables =
            (options_.unwind_tables || options_.asynchronous_unwind_tables) &&
            !options_.unwind_records && assembly_uses_dwarf_cfi(format_);
        header += unwind_tables ? ".cfi_sections .eh_frame, .debug_frame\n"
                                : ".cfi_sections .debug_frame\n";
    }
    return header + assembly + sections.str();
}

} // namespace cross::native
