// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/x86_64/model_instruction.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <charconv>

namespace cross::x86_64 {
namespace {

using encoding::Kind;

template <class T, std::size_t N>
std::optional<T> named(std::string_view text, const std::pair<std::string_view, T> (&names)[N]) {
    const auto found = std::ranges::find(names, text, &std::pair<std::string_view, T>::first);
    return found == std::end(names) ? std::nullopt : std::optional(found->second);
}

std::optional<unsigned> number(std::string_view value, unsigned radix = 10) {
    unsigned result{};
    if (value.empty()) return std::nullopt;
    const auto* end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, result, static_cast<int>(radix));
    if (parsed.ec != std::errc{} || parsed.ptr != end) return std::nullopt;
    return result;
}

constexpr std::pair<std::string_view, Kind> kinds[] = {
    {"gpr8", Kind::R8}, {"gpr16", Kind::R16}, {"gpr32", Kind::R32}, {"gpr64", Kind::R64},
    {"rm8", Kind::Rm8}, {"rm16", Kind::Rm16}, {"rm32", Kind::Rm32}, {"rm64", Kind::Rm64},
    {"mem", Kind::Mem}, {"mem8", Kind::M8}, {"mem16", Kind::M16}, {"mem32", Kind::M32},
    {"mem48", Kind::M48}, {"mem64", Kind::M64}, {"mem80", Kind::M80},
    {"mem128", Kind::M128}, {"mem256", Kind::M256}, {"mem512", Kind::M512},
    {"al", Kind::Al}, {"ax", Kind::Ax}, {"eax", Kind::Eax}, {"rax", Kind::Rax},
    {"cl", Kind::Cl}, {"dx", Kind::Dx}, {"st0", Kind::St0}, {"xmm0", Kind::Xmm0},
    {"i8", Kind::I8}, {"s8", Kind::S8}, {"i16", Kind::I16}, {"i32", Kind::I32},
    {"s32", Kind::S32}, {"i64", Kind::I64}, {"one", Kind::One}, {"three", Kind::Three},
    {"rel8", Kind::Rel8}, {"rel32", Kind::Rel32},
    {"xmm", Kind::Xmm}, {"ymm", Kind::Ymm}, {"zmm", Kind::Zmm},
    {"xm8", Kind::Xm8}, {"xm16", Kind::Xm16}, {"xm32", Kind::Xm32},
    {"xm64", Kind::Xm64}, {"xm128", Kind::Xm128}, {"ym256", Kind::Ym256}, {"zm512", Kind::Zm512},
    {"k", Kind::K}, {"km8", Kind::Km8}, {"km16", Kind::Km16}, {"km32", Kind::Km32},
    {"km64", Kind::Km64}, {"st", Kind::St}, {"mm", Kind::Mm}, {"mm-mem32", Kind::Mmm32},
    {"mm-mem64", Kind::Mmm64}, {"seg", Kind::Seg}, {"control", Kind::Control},
    {"debug", Kind::Debug}, {"moffs", Kind::Moffs}, {"vsibx", Kind::VsibX}, {"vsiby", Kind::VsibY},
    {"r32m16", Kind::R32m16}, {"vsibz", Kind::VsibZ}, {"ym64", Kind::Ym64}, {"ym128", Kind::Ym128},
    {"zm128", Kind::Zm128}, {"zm256", Kind::Zm256},
    {"es", Kind::Es}, {"cs", Kind::Cs}, {"ss", Kind::Ss},
    {"source-index", Kind::SourceIndex}, {"dest-index", Kind::DestIndex},
    {"ds", Kind::Ds}, {"fs", Kind::Fs}, {"gs", Kind::Gs},
};

bool memory_kind(Kind k) {
    return (k >= Kind::Rm8 && k <= Kind::M512) || (k >= Kind::Xm8 && k <= Kind::Zm512) ||
           (k >= Kind::Km8 && k <= Kind::Km64) || k == Kind::M48 || k == Kind::Moffs ||
           (k >= Kind::VsibX && k <= Kind::VsibZ) || (k >= Kind::Ym64 && k <= Kind::Zm256) ||
           k == Kind::Mmm32 || k == Kind::Mmm64 || k == Kind::R32m16;
}

bool register_kind(Kind k) {
    return (k >= Kind::R8 && k <= Kind::R64) || (k >= Kind::Al && k <= Kind::Xmm0) ||
           (k >= Kind::Xmm && k <= Kind::Zmm) || k == Kind::K || k == Kind::St ||
           k == Kind::Mm || k == Kind::Seg || k == Kind::Control || k == Kind::Debug ||
           (k >= Kind::Es && k <= Kind::Gs);
}

bool immediate_kind(Kind k) {
    return (k >= Kind::I8 && k <= Kind::One) || k == Kind::Three;
}

std::string_view word(std::string_view& text) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    std::size_t length = 0;
    while (length < text.size() && !space(text[length])) ++length;
    const auto token = text.substr(0, length);
    text.remove_prefix(length);
    return token;
}

bool encoding_default(std::string_view key, encoding::Form& form) {
    if (key == "gas-fixups" && !form.gas_fixups) form.gas_fixups = true;
    else if (key == "prefix-padding" && !form.prefix_padding) form.prefix_padding = true;
    else return false;
    return true;
}

} // namespace

std::optional<std::string> model_encoding_defaults(std::string_view text, encoding::Form& form) {
    for (auto key = word(text); !key.empty(); key = word(text)) {
        if (!encoding_default(key, form)) return "unknown or repeated default '" + std::string(key) + "'";
    }
    return std::nullopt;
}

std::optional<std::string> model_alternative(const TargetInfo& target, std::string_view row,
                                             const encoding::Form& defaults, NamedEncoding& result) {
    const auto colon = row.find(':');
    if (colon == row.npos) return "expected 'mnemonic operands : encoding'";
    auto operands = row.substr(0, colon);
    result.mnemonic = word(operands);
    if (result.mnemonic.empty() ||
        result.mnemonic.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789._") != std::string::npos)
        return "invalid x86 mnemonic '" + result.mnemonic + "'";
    result.form = defaults;
    unsigned count = 0;
    for (auto type = word(operands); !type.empty(); type = word(operands)) {
        const auto kind = named(type, kinds);
        if (!kind) return "unknown x86 assembler operand '" + std::string(type) + "'";
        if (count == result.form.operands.size()) return "too many x86 assembler operands";
        result.form.operands[count++] = *kind;
    }
    return model_encoding(target, row.substr(colon + 1), result.form);
}

std::optional<ModelOperandForm> model_operand(const TargetInfo& target, std::string_view type) {
    ModelOperandForm result;
    auto& field = result.field;
    if (type.ends_with('*')) {
        field.assembly_indirect = true;
        type.remove_suffix(1);
    }
    const auto at = type.find('@');
    const auto qualifier = at == type.npos ? std::string_view{} : type.substr(at + 1);
    type = type.substr(0, at);
    const auto plus = type.find('+');
    const auto first = type.substr(0, plus);
    auto kind = named(first, kinds);
    if (!kind && first.starts_with("atomic")) {
        kind = named(std::string("mem") + std::string(first.substr(6)), kinds);
        field.allow_atomic_memory = true;
    }
    const auto reg = [&](std::string_view cls, unsigned bits) {
        field.allow_register = true;
        field.register_class = cls;
        field.register_bits = bits;
    };
    if (first.starts_with("reg")) {
        const auto bits = number(first.substr(3));
        if (bits == 64 || bits == 128 || bits == 256 || bits == 512) reg({}, *bits);
    }
    if (kind) {
        switch (*kind) {
        case Kind::Rm8: case Kind::R8: reg("integer", 8); break;
        case Kind::Rm16: case Kind::R16: reg("integer", 16); break;
        case Kind::R32m16: case Kind::Rm32: case Kind::R32: reg("integer", 32); break;
        case Kind::Rm64: case Kind::R64: reg("integer", 64); break;
        case Kind::Xmm: case Kind::Xm8: case Kind::Xm16: case Kind::Xm32:
        case Kind::Xm64: case Kind::Xm128: reg("simd", 128); break;
        case Kind::Ymm: case Kind::Ym64: case Kind::Ym128: case Kind::Ym256: reg("simd", 256); break;
        case Kind::Zmm: case Kind::Zm128: case Kind::Zm256: case Kind::Zm512: reg("simd", 512); break;
        case Kind::K: case Kind::Km8: case Kind::Km16: case Kind::Km32:
        case Kind::Km64: reg("mask", 64); break;
        case Kind::St: reg("x87", 80); break;
        case Kind::Al: case Kind::Ax: case Kind::Eax: case Kind::Rax: case Kind::Cl:
        case Kind::Dx: case Kind::St0: case Kind::Xmm0:
            if (const auto* fixed = find_register(target, first)) {
                reg(fixed->register_class, fixed->bits);
                field.register_storage = fixed->storage;
            }
            break;
        case Kind::Rel8: case Kind::Rel32:
            field.allow_label = true;
            field.label_scope = InstructionLabelScope::SameFunction;
            break;
        default: break;
        }
        switch (*kind) {
        case Kind::Rm8: case Kind::M8: case Kind::Xm8: case Kind::Km8: field.memory_bits = 8; break;
        case Kind::Rm16: case Kind::M16: case Kind::Xm16: case Kind::Km16: case Kind::R32m16: field.memory_bits = 16; break;
        case Kind::Rm32: case Kind::M32: case Kind::Xm32: case Kind::Km32: field.memory_bits = 32; break;
        case Kind::M48: field.memory_bits = 48; break;
        case Kind::Rm64: case Kind::M64: case Kind::Xm64: case Kind::Km64: case Kind::Ym64: field.memory_bits = 64; break;
        case Kind::M80: field.memory_bits = 80; break;
        case Kind::M128: case Kind::Xm128: case Kind::Ym128: case Kind::Zm128: field.memory_bits = 128; break;
        case Kind::M256: case Kind::Ym256: case Kind::Zm256: field.memory_bits = 256; break;
        case Kind::M512: case Kind::Zm512: field.memory_bits = 512; break;
        default: break;
        }
        field.allow_memory = field.memory_bits != 0 || *kind == Kind::Mem ||
            (*kind >= Kind::VsibX && *kind <= Kind::VsibZ);
        result.kind = *kind;
    } else if (!field.allow_register && !first.starts_with("patch64(") && first != "s16") {
        return std::nullopt;
    }

    const auto imm = plus == type.npos ? first : type.substr(plus + 1);
    if (plus != type.npos && !field.allow_register) return std::nullopt;
    if (imm.starts_with("patch64(") && imm.ends_with(')') && !field.allow_register) {
        field.allow_immediate = true;
        field.immediate_bits = 64;
        field.patchable = true;
        field.patch_address = PatchAddressRepresentation::FlatUptr;
        auto types = imm.substr(8, imm.size() - 9);
        while (true) {
            const auto comma = types.find(',');
            const auto name = types.substr(0, comma);
            const auto found = std::ranges::find(target.patch_value_materializers, name,
                                                  &PatchValueMaterializerEntry::type_name);
            if (found == target.patch_value_materializers.end() || found->bits != 64 ||
                std::ranges::find(field.patch_types, name) != field.patch_types.end()) return std::nullopt;
            field.patch_types.push_back(found->type_name);
            if (comma == types.npos) break;
            types.remove_prefix(comma + 1);
        }
        result.kind = Kind::I64;
    } else if (const auto imm_kind = named(imm, kinds); imm_kind && immediate_kind(*imm_kind)) {
        field.allow_immediate = true;
        field.immediate_signed = *imm_kind == Kind::S8 || *imm_kind == Kind::S32;
        switch (*imm_kind) {
        case Kind::S32: case Kind::I32: field.immediate_bits = 32; break;
        case Kind::I16: field.immediate_bits = 16; break;
        case Kind::I64: field.immediate_bits = 64; break;
        case Kind::One: case Kind::Three:
            field.immediate_range = true;
            field.immediate_minimum = field.immediate_maximum = *imm_kind == Kind::One ? 1 : 3;
            [[fallthrough]];
        default: field.immediate_bits = 8; break;
        }
        if (plus != type.npos) result.kind = Kind::None;
    } else if (imm == "s16") {
        field.allow_immediate = true;
        field.immediate_bits = 16;
        field.immediate_signed = true;
        result.kind = Kind::None;
    } else if (plus != type.npos || (!kind && !field.allow_register)) {
        return std::nullopt;
    }
    if (field.assembly_indirect && !field.allow_register) return std::nullopt;
    if (at != type.npos && qualifier.empty()) return std::nullopt;
    if (!qualifier.empty()) {
        if (field.allow_register) {
            const auto* bound = find_register(target, qualifier);
            if (!bound || bound->register_class != field.register_class || !field.register_storage.empty() ||
                std::ranges::none_of(target.registers, [&](const auto& view) {
                    return view.storage == bound->storage && view.bits == field.register_bits;
                })) return std::nullopt;
            field.register_storage = bound->storage;
            // This binding also constrains the encoder where it has a fixed kind.
            const auto fixed = named(bound->name, kinds);
            if (fixed && bound->bits == field.register_bits && register_kind(*fixed) && !field.allow_memory)
                result.kind = *fixed;
            else result.kind = Kind::None;
        } else if (field.allow_memory) {
            using R = InstructionOperandRole;
            constexpr std::pair<std::string_view, R> roles[] = {
                {"in", R::Input}, {"out", R::Output}, {"inout", R::InOut}};
            result.memory_role = named(qualifier, roles);
            if (!result.memory_role) return std::nullopt;
        } else {
            return std::nullopt;
        }
    }
    return result;
}

std::optional<std::string> model_encoding(const TargetInfo& target, std::string_view text,
                                          encoding::Form& form) {
    using namespace encoding;
    constexpr std::pair<std::string_view, Space> spaces[] = {
        {"legacy", Space::Legacy}, {"vex", Space::Vex}, {"evex", Space::Evex}};
    constexpr std::pair<std::string_view, Map> maps[] = {
        {"one", Map::One}, {"0f", Map::M0F}, {"0f38", Map::M0F38}, {"0f3a", Map::M0F3A},
        {"4", Map::M4}, {"5", Map::M5}, {"6", Map::M6}};
    constexpr std::pair<std::string_view, Layout> layouts[] = {
        {"none", Layout::None}, {"o", Layout::O}, {"m", Layout::M}, {"rm", Layout::RM},
        {"mr", Layout::MR}, {"rvm", Layout::RVM}, {"rmv", Layout::RMV}, {"vm", Layout::VM},
        {"mvr", Layout::MVR}, {"rvmr", Layout::RVMR}, {"a", Layout::A}, {"d", Layout::D},
        {"vrm", Layout::VRM}, {"vmr", Layout::VMR}};
    constexpr std::pair<std::string_view, Prefix> prefixes[] = {
        {"66", Prefix::P66}, {"f3", Prefix::PF3}, {"f2", Prefix::PF2}};
    constexpr std::pair<std::string_view, Tuple> tuples[] = {
        {"full", Tuple::Full}, {"half", Tuple::Half}, {"quarter", Tuple::Quarter}, {"full-mem", Tuple::FullMem},
        {"scalar", Tuple::Tuple1Scalar}, {"fixed", Tuple::Tuple1Fixed},
        {"tuple2", Tuple::Tuple2}, {"tuple4", Tuple::Tuple4}, {"tuple8", Tuple::Tuple8},
        {"half-mem", Tuple::HalfMem}, {"quarter-mem", Tuple::QuarterMem},
        {"eighth-mem", Tuple::EighthMem}, {"mem128", Tuple::Mem128}, {"dup", Tuple::Dup}};
    constexpr std::pair<std::string_view, std::uint32_t> flags[] = {
        {"w", flag::w}, {"operand16", flag::operand16}, {"operand32", flag::operand32},
        {"l256", flag::l256}, {"l512", flag::l512}, {"mask", flag::mask}, {"zero", flag::zero},
        {"broadcast16", flag::broadcast16}, {"broadcast32", flag::broadcast32},
        {"broadcast64", flag::broadcast64}, {"rounding", flag::rounding}, {"sae", flag::sae},
        {"element8", flag::element8}, {"element16", flag::element16},
        {"element32", flag::element32}, {"element64", flag::element64},
        {"lock", flag::lock_ok}, {"legacy-mode", flag::legacy_mode},
        {"long-mode", flag::long_mode}, {"address-count", flag::address_count},
        {"att-only", flag::att_only}, {"intel-only", flag::intel_only},
        {"commute", flag::commute}, {"reverse", flag::reverse}, {"reverse-only", flag::rev_only},
        {"default-size", flag::default_size}, {"long-default32", flag::long_default32},
        {"mask-required", flag::mask_required}, {"distinct-vsib", flag::distinct_vsib},
    };

    const auto space_text = word(text);
    const auto map_text = word(text);
    const auto opcode_text = word(text);
    const auto layout_text = word(text);
    const auto space = named(space_text, spaces);
    const auto map = named(map_text, maps);
    const auto opcode = number(opcode_text, 16);
    const auto layout = named(layout_text, layouts);
    if (!space || !map || !opcode || opcode_text.size() != 2 || !layout)
        return "expected 'SPACE MAP OPCODE LAYOUT' with a two-digit hexadecimal opcode";
    form.space = *space;
    form.map = *map;
    form.opcode = static_cast<std::uint8_t>(*opcode);
    form.layout = *layout;
    bool has_condition = false;
    for (auto item = word(text); !item.empty(); item = word(text)) {
        if (const auto bit = named(item, flags); bit && !(form.flags & *bit)) {
            form.flags |= *bit;
        } else if (encoding_default(item, form)) {
            continue;
        } else if (item == "no-rex2" && !form.no_rex2) {
            form.no_rex2 = true;
        } else if (item == "unmasked-zero" && !form.unmasked_zero) {
            form.unmasked_zero = true;
        } else if (item == "positioned-rounding" && !form.positioned_rounding) {
            form.positioned_rounding = true;
        } else if (item == "exclude-eax-pair" && !form.exclude_eax_pair) {
            form.exclude_eax_pair = true;
        } else if (item.starts_with("near=") && !form.near_opcode) {
            const auto bytes = item.substr(5);
            const auto near = number(bytes, 16);
            if (!near || !*near || (bytes.size() != 2 && !(bytes.size() == 4 && bytes.starts_with("0f"))))
                return "near needs a one-byte or 0f-map opcode";
            form.near_opcode = static_cast<std::uint16_t>(*near);
        } else if (item.starts_with("apx=") && form.apx == Apx::None) {
            constexpr std::pair<std::string_view, Apx> promotions[] = {
                {"rex2", Apx::Rex2}, {"promoted", Apx::Promoted}, {"ndd", Apx::Ndd},
                {"conditional", Apx::Conditional}, {"push2", Apx::Push2}, {"pop2", Apx::Pop2}};
            const auto promotion = named(item.substr(4), promotions);
            if (!promotion) return "unknown APX encoding";
            form.apx = *promotion;
        } else if (item.starts_with("cc=") && !has_condition) {
            const auto cc = number(item.substr(3));
            if (!cc || *cc > 15) return "cc must be from 0 through 15";
            form.condition = static_cast<std::uint8_t>(*cc);
            has_condition = true;
        } else if (item == "nf" && !form.apx_nf) {
            form.apx_nf = true;
        } else if (item.starts_with("requires=") && form.required_feature.empty()) {
            const auto features = std::span(target.subtargets->features);
            const auto found = std::ranges::find(features, item.substr(9), &SubtargetFeature::name);
            if (found == features.end()) return "unknown x86 feature '" + std::string(item.substr(9)) + "'";
            form.required_feature = found->name;
        } else if (item == "vector-suffix" && !form.vector_suffix) {
            form.vector_suffix = true;
        } else if (item == "att-default32" && !form.att_default32) {
            form.att_default32 = true;
        } else if (item.starts_with("pp=") && form.prefix == Prefix::None) {
            const auto prefix = named(item.substr(3), prefixes);
            if (!prefix) return "pp must be 66, f2, or f3";
            form.prefix = *prefix;
        } else if (item.starts_with("tuple=") && form.tuple == Tuple::None) {
            const auto tuple = named(item.substr(6), tuples);
            if (!tuple) return "unknown EVEX tuple '" + std::string(item) + "'";
            form.tuple = *tuple;
        } else if (item.starts_with("size=") && !form.size) {
            const auto size = number(item.substr(5));
            if (!size || (*size != 8 && *size != 16 && *size != 32 && *size != 64))
                return "size must be 8, 16, 32, or 64";
            form.size = static_cast<std::uint8_t>(*size);
        } else if (item.starts_with("digit=") && form.digit < 0) {
            const auto digit = number(item.substr(6));
            if (!digit || *digit > 7) return "digit must be from 0 through 7";
            form.digit = static_cast<std::int16_t>(*digit);
        } else if (item.starts_with("modrm=") && form.digit < 0) {
            const auto digit = number(item.substr(6), 16);
            if (!digit || item.size() != 8) return "modrm needs a two-digit hexadecimal byte";
            form.digit = static_cast<std::int16_t>(*digit);
            form.flags |= flag::fixed_modrm;
        } else {
            return "unknown or repeated encoding option '" + std::string(item) + "'";
        }
    }

    const auto has = [&](std::uint32_t bits) { return (form.flags & bits) != 0; };
    if ((form.near_opcode && (*layout != Layout::D || form.operands[0] != Kind::Rel8)) ||
        (form.apx != Apx::None && (!has(flag::long_mode) ||
            (*space != (form.apx == Apx::Rex2 ? Space::Legacy : Space::Evex)))) ||
        ((form.apx == Apx::Push2 || form.apx == Apx::Pop2) &&
         (*layout != Layout::VM || form.operand_count() != 2 ||
          form.operands[0] != Kind::R64 || form.operands[1] != Kind::R64)) ||
        (form.apx == Apx::Ndd && *layout != Layout::VM && *layout != Layout::VMR && *layout != Layout::VRM) ||
        ((form.apx == Apx::Conditional) != has_condition) ||
        (form.apx_nf && form.apx != Apx::Promoted && form.apx != Apx::Ndd) ||
        (*map == Map::M4 && form.apx == Apx::None) ||
        (form.unmasked_zero && !has(flag::zero)) ||
        (form.positioned_rounding && !has(flag::sae | flag::rounding)) ||
        (form.exclude_eax_pair && (*layout != Layout::O || form.size != 32)) ||
        (has(flag::reverse) && *layout != Layout::RM && *layout != Layout::RVM) ||
        (has(flag::commute | flag::reverse | flag::rev_only) && *space != Space::Vex))
        return "incompatible x86 encoding options";
    const auto evex_flags = flag::l512 | flag::mask | flag::zero | flag::broadcast16 |
        flag::broadcast32 | flag::broadcast64 | flag::rounding | flag::sae |
        flag::element8 | flag::element16 | flag::element32 | flag::element64 |
        flag::mask_required | flag::distinct_vsib;
    if ((*space != Space::Evex && (has(evex_flags) || form.tuple != Tuple::None)) ||
        (*space != Space::Legacy && (has(flag::operand16 | flag::operand32 | flag::fixed_modrm |
                                          flag::lock_ok | flag::address_count) || *map == Map::One)) ||
        (*space != Space::Evex && *map >= Map::M4) ||
        (has(flag::mask_required) && !has(flag::mask)) ||
        (*space == Space::Legacy && has(flag::l256)) ||
        (has(flag::l256) && has(flag::l512)) || (has(flag::zero) && !has(flag::mask)) ||
        (has(flag::legacy_mode) && has(flag::long_mode)) ||
        (has(flag::att_only) && has(flag::intel_only)) ||
        std::popcount(form.flags & (flag::broadcast16 | flag::broadcast32 | flag::broadcast64)) > 1 ||
        std::popcount(form.flags & (flag::element8 | flag::element16 |
                                    flag::element32 | flag::element64)) > 1)
        return "incompatible x86 encoding options";

    const auto count = form.operand_count();
    // Fields in the encoder's operand layouts, in model operand order.
    constexpr std::string_view fields[] = {"", "o", "m", "rm", "mr", "rvm", "rmv",
                                            "vm", "mvr", "rvmi", "aa", "d", "vrm", "vmr"};
    const bool opcode_accumulator_first = *layout == Layout::O && count == 2 &&
        (form.operands[0] == Kind::Ax || form.operands[0] == Kind::Eax || form.operands[0] == Kind::Rax);
    const auto roles = opcode_accumulator_first ? "ao" : fields[static_cast<unsigned>(*layout)];
    if (count < roles.size()) return "too few operands for the encoding layout";
    if ((*layout == Layout::M || *layout == Layout::VM) !=
        (form.digit >= 0 && !has(flag::fixed_modrm)))
        return "m and vm require a ModRM digit and other layouts do not take one";
    if (has(flag::fixed_modrm) && *layout != Layout::None)
        return "a fixed ModRM byte requires layout none";
    if (*space == Space::Legacy && roles.find('v') != roles.npos)
        return "a vvvv operand needs VEX or EVEX";
    if (*layout == Layout::RVMR && *space != Space::Vex)
        return "the trailing register field requires VEX";
    if (*layout == Layout::D && (*space != Space::Legacy || *map != Map::One || count != 1 ||
        form.prefix != Prefix::None || has(flag::w | flag::fixed_modrm) ||
        (form.operands[0] == Kind::Rel32 && form.size == 8)))
        return "a relative branch needs one operand and a one-byte legacy opcode";
    if (*layout == Layout::A && (*space != Space::Legacy || count != 2 ||
        ((form.operands[0] == Kind::Moffs) == (form.operands[1] == Kind::Moffs))))
        return "layout a needs an accumulator and an absolute offset";
    if (*layout == Layout::O && (*opcode & 7) != 0)
        return "an opcode with a register field must end in three zero bits";

    unsigned width = *space == Space::Vex ? 3 : *space == Space::Evex ? 4 : *map == Map::One ? 0 :
        *map == Map::M0F ? 1 : 2;
    ++width;  // opcode
    if (roles.find('m') != roles.npos || has(flag::fixed_modrm)) ++width;
    unsigned x87_indexes = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto kind = form.operands[i];
        if (kind >= Kind::VsibX && kind <= Kind::VsibZ &&
            (*space == Space::Legacy || (*space == Space::Vex && kind == Kind::VsibZ)))
            return "a vector memory index requires VEX or EVEX, and a ZMM index requires EVEX";
        if (kind == Kind::St && has(flag::fixed_modrm) && ++x87_indexes > 1)
            return "only one x87 stack index can extend a fixed ModRM byte";
        const bool acc = kind == Kind::Al || kind == Kind::Ax || kind == Kind::Eax || kind == Kind::Rax;
        const auto role = i < roles.size() ? roles[i] : '-';
        bool fits = false;
        switch (role) {
        case 'o': case 'i': case 'r': case 'v': fits = register_kind(kind); break;
        case 'm': fits = kind != Kind::Moffs && (register_kind(kind) || memory_kind(kind)); break;
        case 'a': fits = kind == Kind::Moffs || acc; break;
        case 'd': fits = kind == Kind::Rel8 || kind == Kind::Rel32; break;
        default:
            // Fixed operands can be explicit in the syntax without occupying a field.
            fits = (kind >= Kind::Al && kind <= Kind::Xmm0) ||
                   (kind >= Kind::Es && kind <= Kind::DestIndex) || immediate_kind(kind) || (*layout == Layout::O && i == 1 && acc) ||
                   (has(flag::fixed_modrm) && (kind == Kind::St || kind == Kind::St0));
            break;
        }
        if (!fits) return "operand " + std::to_string(i + 1) + " does not fit its encoding field";
        if (role == 'i' || kind == Kind::I8 || kind == Kind::S8) ++width;
        if (kind == Kind::I16) width += 2;
        if (kind == Kind::I32 || kind == Kind::S32) width += 4;
        if (kind == Kind::I64) {
            if (form.size == 16 || form.size == 32)
                return "use i16 or i32 for an immediate field at that operand size";
            width += 8;
        }
    }
    if (has(flag::distinct_vsib) && (*layout != Layout::RM || count != 2 ||
        form.operands[0] < Kind::Xmm || form.operands[0] > Kind::Zmm ||
        form.operands[1] < Kind::VsibX || form.operands[1] > Kind::VsibZ))
        return "distinct-vsib needs a vector destination and a vector-indexed source";
    if (width > 15) return "the opcode and fields exceed the 15-byte instruction limit";
    return std::nullopt;
}

} // namespace cross::x86_64
