// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/model.hpp"
#include "model/model_syntax.hpp"

#include "common/diagnostic.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <charconv>
#include <initializer_list>
#include <limits>
#include <span>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace cross {
namespace {

bool identifier(std::string_view text) {
    if (text.empty() || !(std::isalpha(static_cast<unsigned char>(text[0])) != 0 ||
                          text[0] == '_')) {
        return false;
    }
    return std::all_of(text.begin(), text.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
    });
}

// A resource name: letters, digits, '_', '-', and '.'.
bool resource_name(std::string_view text) {
    return !text.empty() && std::isalpha(static_cast<unsigned char>(text[0])) != 0 &&
           std::all_of(text.begin(), text.end(), [](char c) {
               return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' ||
                      c == '-' || c == '.';
           });
}

std::optional<std::int64_t> integer_text(std::string_view text) {
    std::int64_t value{};
    if (text.empty()) return std::nullopt;
    const auto* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end) return std::nullopt;
    return value;
}

std::string trim(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    return std::string(text);
}

// The bits that a value from `minimum` to `maximum` needs: unsigned for a
// range without negative values, else two's complement.
unsigned value_bits(std::int64_t minimum, std::int64_t maximum) {
    if (minimum >= 0) {
        return static_cast<unsigned>(std::bit_width(static_cast<std::uint64_t>(maximum)));
    }
    unsigned bits = 1;
    while (bits < 64 && (minimum < -(std::int64_t{1} << (bits - 1)) ||
                         maximum >= (std::int64_t{1} << (bits - 1)))) {
        ++bits;
    }
    return bits;
}

// Whether the low `width` bits of the values from `minimum` to `maximum`
// tell them apart.
bool fits_field(std::int64_t minimum, std::int64_t maximum, unsigned width) {
    if (width >= 63) return true;
    return static_cast<std::uint64_t>(maximum) - static_cast<std::uint64_t>(minimum) <
           (std::uint64_t{1} << width);
}

std::string_view control_name(InstructionControlEffect control) {
    switch (control) {
    case InstructionControlEffect::UnconditionalBranch: return "jump";
    case InstructionControlEffect::ConditionalBranch: return "branch";
    case InstructionControlEffect::RawReturn: return "exit";
    case InstructionControlEffect::Trap: return "trap";
    case InstructionControlEffect::None: break;
    }
    return {};
}

constexpr std::string_view instruction_properties[] = {
    "forms", "architecture", "mnemonic", "operands", "encoding", "features", "excludes",
    "reads", "writes", "keeps", "distinct", "hazards", "control", "condition", "delay_slot",
    "likely", "privileged", "volatile", "undefines", "hazard_uses", "hazard_writes", "latency",
    "issue", "builtin", "alias", "macro", "expands", "otherwise", "constraints", "operation",
    "requires", "lock", "stack_delta", "x87_stack_delta", "x87_stack_reset",
    "mask", "zeroing", "broadcast", "broadcast_count", "rounding",
    "isa_mode", "extend", "gp64", "delay_slot_size"};

// The comparisons of `condition`, by InstructionBranchCondition.
constexpr std::pair<std::string_view, InstructionBranchCondition> branch_conditions[] = {
    {"equal", InstructionBranchCondition::Equal},
    {"not-equal", InstructionBranchCondition::NotEqual},
    {"less-than-zero", InstructionBranchCondition::LessThanZero},
    {"greater-equal-zero", InstructionBranchCondition::GreaterEqualZero},
    {"less-equal-zero", InstructionBranchCondition::LessEqualZero},
    {"greater-than-zero", InstructionBranchCondition::GreaterThanZero},
    {"less-than", InstructionBranchCondition::LessThan},
    {"greater-equal", InstructionBranchCondition::GreaterEqual},
    {"less-than-unsigned", InstructionBranchCondition::LessThanUnsigned},
    {"greater-equal-unsigned", InstructionBranchCondition::GreaterEqualUnsigned},
    {"fcc-true", InstructionBranchCondition::FccTrue},
    {"fcc-false", InstructionBranchCondition::FccFalse},
    {"fpr-bit-zero", InstructionBranchCondition::FprBitZero},
    {"fpr-bit-nonzero", InstructionBranchCondition::FprBitNonzero},
    {"overflow", InstructionBranchCondition::Overflow},
    {"no-overflow", InstructionBranchCondition::NoOverflow},
    {"gpr-bit-zero", InstructionBranchCondition::GprBitZero},
    {"gpr-bit-nonzero", InstructionBranchCondition::GprBitNonzero},
};

constexpr std::pair<std::string_view, InstructionOperation> instruction_operations[] = {
    {"add", InstructionOperation::Add},
    {"subtract", InstructionOperation::Subtract},
    {"and", InstructionOperation::And},
    {"or", InstructionOperation::Or},
    {"xor", InstructionOperation::Xor},
    {"shift-left", InstructionOperation::ShiftLeft},
    {"shift-right", InstructionOperation::ShiftRight},
    {"shift-right-signed", InstructionOperation::ShiftRightSigned},
};

constexpr std::size_t property_index(std::string_view name) {
    std::size_t index = 0;
    while (index < std::size(instruction_properties) && instruction_properties[index] != name) {
        ++index;
    }
    return index;
}

// Look up names from the model once. Checks in the compiler use constant
// slots in the same table, including checks selected at run time.
struct InstructionProperty {
    consteval InstructionProperty(const char* name) : index(property_index(name)) {
        if (index == std::size(instruction_properties)) throw "unknown instruction property";
    }

    std::string_view name() const { return instruction_properties[index]; }
    std::size_t index;
};

using InstructionProperties = std::initializer_list<InstructionProperty>;

class EntryReader {
public:
    EntryReader(const ModelProperties& properties, ModelProblem& problem) : problem_(problem) {
        for (const auto& [name, property] : properties) {
            const auto index = property_index(name);
            if (index == std::size(instruction_properties)) {
                fail(property.line, "unknown model property '" + name + "'");
            } else {
                properties_[index] = &property;
            }
        }
    }

    bool fail(unsigned line, std::string message) {
        if (problem_.message.empty()) problem_ = {line, std::move(message)};
        return false;
    }

    [[nodiscard]] bool failed() const { return !problem_.message.empty(); }

    const ModelProperty* find(InstructionProperty key) const {
        return properties_[key.index];
    }

    unsigned line(InstructionProperty key) const {
        const auto* property = find(key);
        return property ? property->line : 0;
    }

    const std::string* text(InstructionProperty key) {
        const auto* property = find(key);
        if (!property) return nullptr;
        if (property->value.kind != ModelValue::Kind::Text) {
            fail(property->line, "model property '" + std::string(key.name()) + "' must be text");
            return nullptr;
        }
        return &property->value.text;
    }

    const std::vector<std::string>& list(InstructionProperty key) {
        static const std::vector<std::string> none;
        const auto* property = find(key);
        if (!property) return none;
        if (property->value.kind != ModelValue::Kind::List) {
            fail(property->line, "model property '" + std::string(key.name()) + "' must be a list");
            return none;
        }
        return property->value.list;
    }

    bool boolean(InstructionProperty key) {
        const auto* property = find(key);
        if (!property) return false;
        if (property->value.kind != ModelValue::Kind::Boolean) {
            fail(property->line, "model property '" + std::string(key.name()) + "' must be boolean");
            return false;
        }
        return property->value.boolean;
    }

    std::optional<unsigned> integer(InstructionProperty key, unsigned minimum,
                                    unsigned maximum) {
        const auto* property = find(key);
        if (!property) return std::nullopt;
        if (property->value.kind != ModelValue::Kind::Integer || property->value.negative ||
            property->value.integer < minimum || property->value.integer > maximum) {
            fail(property->line, "model property '" + std::string(key.name()) +
                                     "' must be an integer from " + std::to_string(minimum) +
                                     " to " + std::to_string(maximum));
            return std::nullopt;
        }
        return static_cast<unsigned>(property->value.integer);
    }

private:
    // By index in instruction_properties; the last slot stays empty.
    std::array<const ModelProperty*, std::size(instruction_properties) + 1> properties_{};
    ModelProblem& problem_;
};

// Reads one entry against its architecture's instruction model.
class InstructionMaker {
public:
    InstructionMaker(EntryReader& reader, const TargetInfo& target, ModelInstruction& entry)
        : reader_(reader), target_(target), model_(*target.instruction_model),
          entry_(entry) {}

    bool x86_operands() {
        const auto line = reader_.line("operands");
        const auto& operands = reader_.list("operands");
        entry_.operands.reserve(operands.size());
        for (const auto& item : operands) {
            const auto colon = item.find(':');
            const auto name = item.substr(0, colon);
            if (colon == item.npos || !identifier(name) || find_operand(name)) {
                return fail(line, "expected a unique x86 operand name and type in '" + item + "'");
            }
            const auto type_name = item.substr(colon + 1);
            auto type = x86_64::model_operand(target_, type_name);
            if (!type) return fail(line, "unknown x86-64 operand type '" + type_name + "'");
            const auto& field = type->field;
            ModelOperand operand;
            operand.spelling = item;
            operand.name = name;
            operand.type_name = type_name;
            operand.type.kind = field.allow_register ? OperandKind::Register
                : field.allow_memory ? OperandKind::Memory : field.allow_label ? OperandKind::Label
                : field.allow_immediate ? OperandKind::Immediate : OperandKind::Expression;
            operand.type.register_class = field.register_class;
            operand.type.exposable = operand.type.kind != OperandKind::Expression;
            entry_.operands.push_back(std::move(operand));
            entry_.x86->operands.push_back(std::move(*type));
        }
        return !reader_.failed();
    }

    bool x86_encoding() {
        namespace enc = x86_64::encoding;
        auto& x86 = *entry_.x86;
        const auto encoding = reader_.text("encoding");
        if (!encoding) return false;

        const auto signed_property = [&](InstructionProperty property, int limit) {
            const auto* value = reader_.find(property);
            if (!value) return 0;
            if (value->value.kind != ModelValue::Kind::Integer ||
                value->value.integer > static_cast<unsigned>(limit)) {
                fail(value->line, "'" + std::string(property.name()) + "' is out of range");
                return 0;
            }
            const auto magnitude = static_cast<int>(value->value.integer);
            return value->value.negative ? -magnitude : magnitude;
        };
        const auto operand_property = [&](InstructionProperty property, auto takes) -> std::optional<unsigned> {
            const auto name = reader_.text(property);
            if (!name) return std::nullopt;
            const auto* operand = find_operand(*name);
            if (operand) {
                const auto index = static_cast<unsigned>(operand - entry_.operands.data());
                if (takes(x86.operands[index].field)) return index;
            }
            fail(reader_.line(property), "'" + std::string(property.name()) + "' names an unsuitable operand '" +
                                           *name + "'");
            return std::nullopt;
        };

        if (!features("requires", x86.requires_features)) return false;
        if (reader_.boolean("lock")) x86.locked_mnemonic = "lock " + entry_.mnemonic;
        x86.stack_delta = signed_property("stack_delta", 65535);
        x86.x87_stack_delta = signed_property("x87_stack_delta", 8);
        x86.x87_stack_reset = reader_.boolean("x87_stack_reset");
        x86.mask = operand_property("mask", [](const auto& field) { return field.register_class == "mask"; });
        x86.zeroing = reader_.boolean("zeroing");
        if (x86.mask == 0 || (x86.zeroing && !x86.mask))
            return fail(x86.mask == 0 ? reader_.line("mask") : reader_.line("zeroing"),
                        "EVEX masking needs a mask operand separate from its destination");
        x86.broadcast = operand_property("broadcast", [](const auto& field) { return field.allow_memory; });
        x86.broadcast_count = reader_.integer("broadcast_count", 2, 64).value_or(0);
        if (x86.broadcast.has_value() != (x86.broadcast_count != 0) ||
            (x86.broadcast_count != 0 && !std::has_single_bit(x86.broadcast_count)))
            return fail(reader_.line("broadcast_count"),
                        "a broadcast needs a memory operand and a power-of-two count");
        if (const auto rounding = reader_.text("rounding")) {
            for (const std::string_view mode : {"{rn-sae}", "{rd-sae}", "{ru-sae}", "{rz-sae}", "{sae}"}) {
                if (*rounding == mode.substr(1, mode.size() - 2)) x86.rounding = mode;
            }
            if (x86.rounding.empty()) return fail(reader_.line("rounding"), "unknown EVEX rounding mode");
        }
        if (reader_.failed()) return false;
        // A signature may span several encodings (for example register or
        // sign-extended immediate). Resolve its spelling once all entries exist.
        if (*encoding == "forms") {
            entry_.encoded = true;
            return true;
        }
        enc::Form form;
        unsigned count = 0;
        for (unsigned index = 0; index < x86.operands.size(); ++index) {
            if (index == x86.mask) continue;
            const auto kind = x86.operands[index].kind;
            if (kind == enc::Kind::None || count == form.operands.size())
                return fail(reader_.line("operands"), "x86 encoding needs up to four encodable operands");
            form.operands[count++] = kind;
        }
        const auto line = reader_.line("encoding");
        if (const auto problem = x86_64::model_encoding(target_, *encoding, form)) return fail(line, *problem);
        if ((!x86.locked_mnemonic.empty() && !(form.flags & enc::flag::lock_ok)) ||
            (x86.mask && !(form.flags & enc::flag::mask)) ||
            (x86.zeroing && !(form.flags & enc::flag::zero)) ||
            (x86.broadcast && !(form.flags & (enc::flag::broadcast16 | enc::flag::broadcast32 |
                                              enc::flag::broadcast64))) ||
            (!x86.rounding.empty() && !(form.flags & (x86.rounding == "{sae}" ? enc::flag::sae : enc::flag::rounding))))
            return fail(line, "the x86 encoding does not support a built-in decoration");
        if (!x86.locked_mnemonic.empty() &&
            std::ranges::none_of(x86.operands, [](const auto& operand) {
                return operand.field.allow_memory && !operand.field.allow_register;
            }))
            return fail(reader_.line("lock"), "a locked built-in needs a memory-only operand");
        if (x86.zeroing && !x86.operands.front().field.allow_register)
            return fail(reader_.line("zeroing"), "EVEX zeroing needs a register destination");
        if (std::ranges::any_of(x86.operands, [](const auto& operand) { return operand.field.patchable; }))
            return fail(reader_.line("operands"), "patchable x86 operands need a reference to assembler forms");
        if (x86.broadcast) {
            const auto element = (form.flags & enc::flag::broadcast16) ? 16U
                               : (form.flags & enc::flag::broadcast32) ? 32U : 64U;
            auto& field = x86.operands[*x86.broadcast].field;
            if (field.allow_register || field.memory_bits != element * x86.broadcast_count)
                return fail(reader_.line("broadcast"), "the broadcast must give the encoded memory width");
            field.memory_bits = element;
        }
        x86.encoding = form;
        entry_.encoded = true;
        return true;
    }

    bool compressed_operand(ModelOperand& operand) {
        using namespace mips::compressed;
        constexpr std::pair<std::string_view, Register> registers[] = {
            {"gpr", Register::Gpr}, {"fpr", Register::Fpr}, {"fpr64", Register::Fpr64},
            {"zero", Register::Zero}, {"compact", Register::Compact}, {"store", Register::Store},
            {"sp", Register::Stack}, {"gp", Register::Global}, {"ra", Register::Return},
            {"pc", Register::Pc}, {"split_gpr", Register::Split},
            {"pair_first", Register::PairFirst}, {"pair_second", Register::PairSecond},
            {"move_source", Register::MoveSource}, {"nonzero", Register::Nonzero},
            {"cp0", Register::Cp0}, {"cp1", Register::Cp1}, {"cp2", Register::Cp2},
            {"fcc", Register::Fcc}, {"tied_gpr", Register::TiedGpr},
            {"dspacc", Register::DspAccumulator},
        };
        constexpr std::pair<std::string_view, Field> fields[] = {
            {"u", Field::Unsigned}, {"s", Field::Signed}, {"shift", Field::WordShift},
            {"microshift", Field::MicroShift}, {"microbyte", Field::MicroByte},
            {"microli", Field::MicroLi}, {"microand", Field::MicroAnd},
            {"microadd", Field::MicroAdd}, {"microstack", Field::MicroStack},
            {"branch", Field::Branch}, {"pcaddr", Field::PcAddress},
            {"jump", Field::Jump}, {"exchange", Field::Exchange}, {"pcrel", Field::PcRelative},
            {"save", Field::FrameSave}, {"restore", Field::FrameRestore},
            {"reglist", Field::RegisterList}, {"index", Field::Index},
            {"onebased", Field::OneBased}, {"length", Field::Length},
        };
        Operand codec;
        std::string_view type = operand.type_name;
        const auto reg_width = [](Register reg) {
            switch (reg) {
            case Register::Compact: case Register::Store: case Register::MoveSource:
            case Register::PairFirst: case Register::Fcc: return 3U;
            case Register::DspAccumulator: return 2U;
            case Register::None: case Register::Zero: case Register::Stack: case Register::Global:
            case Register::Return: case Register::Pc: case Register::PairSecond:
            case Register::TiedGpr: return 0U;
            default: return 5U;
            }
        };
        const auto register_type = [&](std::string_view name) {
            const auto found = std::ranges::find(registers, name,
                                                &std::pair<std::string_view, Register>::first);
            return found == std::end(registers) ? Register::None : found->second;
        };
        if (type.starts_with("mem(") && type.ends_with(')')) {
            type = type.substr(4, type.size() - 5);
            const auto comma = type.find(',');
            if (comma == type.npos) return false;
            codec.memory = true;
            codec.reg = register_type(type.substr(0, comma));
            if (codec.reg == Register::None || codec.reg >= Register::PairFirst) return false;
            type.remove_prefix(comma + 1);
        } else {
            codec.reg = register_type(type);
        }
        if (codec.reg != Register::None) {
            operand.type.kind = codec.memory ? OperandKind::Memory : OperandKind::Register;
            operand.type.register_class = codec.reg == Register::Fpr || codec.reg == Register::Fpr64
                ? "floating" : "integer";
            operand.type.maximum = (1U << reg_width(codec.reg)) - 1;
            if (codec.reg == Register::Nonzero) operand.type.minimum = 1;
        }
        if (codec.memory || codec.reg == Register::None) {
            auto width_start = type.find_first_of("0123456789");
            if (width_start == type.npos) return false;
            const auto field = type.substr(0, width_start);
            type.remove_prefix(width_start);
            const auto scale_at = type.find('x');
            const auto width = integer_text(type.substr(0, scale_at));
            const auto scale = scale_at == type.npos ? 1 : integer_text(type.substr(scale_at + 1)).value_or(0);
            if (!width || *width < 0 || *width > 26 ||
                (*width == 0 && (!codec.memory || field != "u" || scale != 1)) ||
                (scale != 1 && scale != 2 && scale != 4 && scale != 8)) return false;
            codec.bits = static_cast<unsigned>(*width);
            codec.scale = static_cast<unsigned>(std::countr_zero(static_cast<unsigned>(scale)));
            const auto found = std::ranges::find(fields, field,
                                                &std::pair<std::string_view, Field>::first);
            if (found == std::end(fields)) return false;
            codec.field = found->second;
            const auto mode = entry_.compressed->mode;
            switch (codec.field) {
            case Field::WordShift: case Field::MicroShift: case Field::MicroAdd:
                if (codec.bits != 3) return false;
                break;
            case Field::MicroAnd: case Field::MicroByte:
                if (codec.bits != 4) return false;
                break;
            case Field::MicroLi: if (codec.bits != 7) return false; break;
            case Field::MicroStack: if (codec.bits != 9 || scale != 4) return false; break;
            case Field::Branch:
                if (scale != 2 || (mode == mips::IsaMode::Mips16
                        ? codec.bits != 8 && codec.bits != 11 && codec.bits != 16
                        : codec.bits != 7 && codec.bits != 10 && codec.bits != 16 &&
                          codec.bits != 21 && codec.bits != 26)) return false;
                break;
            case Field::PcAddress:
                if (mode != mips::IsaMode::Mips16 || (scale != 4 && scale != 8) ||
                    (codec.bits != 5 && codec.bits != 8 && codec.bits != 16)) return false;
                break;
            case Field::Index:
                if (!codec.memory || codec.bits != 5 || scale != 1) return false;
                break;
            case Field::PcRelative:
                if (mode != mips::IsaMode::MicroMips ||
                    ((scale != 4 || (codec.bits != 19 && codec.bits != 23)) &&
                     (scale != 8 || codec.bits != 18))) return false;
                break;
            case Field::Jump: case Field::Exchange:
                if (codec.bits != 26 ||
                    scale != (mode == mips::IsaMode::Mips16 || codec.field == Field::Exchange ? 4 : 2))
                    return false;
                break;
            case Field::FrameSave: case Field::FrameRestore:
                if (mode != mips::IsaMode::Mips16 || (codec.bits != 7 && codec.bits != 18) ||
                    scale != 1 || codec.memory) return false;
                break;
            case Field::RegisterList:
                if (mode != mips::IsaMode::MicroMips || (codec.bits != 2 && codec.bits != 5) ||
                    scale != 1 || codec.memory) return false;
                break;
            default: break;
            }
            const bool symbolic = codec.field == Field::Branch || codec.field == Field::PcAddress ||
                codec.field == Field::Jump || codec.field == Field::Exchange || codec.field == Field::PcRelative;
            if (!codec.memory) operand.type.kind = symbolic ? OperandKind::Label : OperandKind::Immediate;
            auto& maximum = codec.memory ? operand.type.offset_maximum : operand.type.maximum;
            maximum = (1U << codec.bits) - 1;
        }
        entry_.compressed->operands.push_back(codec);
        return true;
    }

    bool operands() {
        const auto line = reader_.line("operands");
        bool optional = false;
        const auto& operands = reader_.list("operands");
        entry_.operands.reserve(operands.size());
        for (const auto& item : operands) {
            ModelOperand operand;
            operand.spelling = item;
            if (!entry_.compressed && item.starts_with('$')) {
                const auto name = item.substr(1);
                const auto* reg = find_register(target_, name);
                const auto number = model_.register_number(name);
                if (!reg || !number) return fail(line, "unknown register '" + item + "'");
                if (optional) {
                    return fail(line, "literal operand '" + item +
                                          "' follows an optional operand");
                }
                operand.type_name = name;
                operand.type.kind = OperandKind::Register;
                operand.type.register_class = reg->register_class;
                operand.literal_number = *number;
                entry_.operands.push_back(std::move(operand));
                continue;
            }
            const auto colon = item.find(':');
            if (colon == std::string::npos) {
                return fail(line, "operand '" + item + "' needs a type, as in 'NAME:TYPE'");
            }
            operand.name = item.substr(0, colon);
            if (!identifier(operand.name)) {
                return fail(line, "invalid operand name '" + operand.name + "'");
            }
            if (find_operand(operand.name)) {
                return fail(line, "duplicate operand '" + operand.name + "'");
            }
            const auto rest = item.substr(colon + 1);
            const auto equals = rest.find('=');
            operand.type_name = rest.substr(0, equals);
            if (entry_.compressed) {
                if (equals != rest.npos || !compressed_operand(operand)) {
                    return fail(line, "invalid compressed MIPS operand type '" + rest + "'");
                }
                entry_.operands.push_back(std::move(operand));
                continue;
            }
            const auto& type = operand_type(operand.type_name);
            if (!type) {
                return fail(line, "unknown " + std::string(target_.architecture) +
                                      " operand type '" + operand.type_name + "'");
            }
            operand.type = *type;
            if (equals != std::string::npos) {
                const auto value = rest.substr(equals + 1);
                if (const auto number = integer_text(value)) {
                    if (type->kind != OperandKind::Immediate || *number < type->minimum ||
                        *number > type->maximum) {
                        return fail(line, "default of operand '" + operand.name +
                                              "' is not a value of type '" +
                                              operand.type_name + "'");
                    }
                    operand.default_value = *number;
                } else if (const auto* other = find_operand(value);
                           other && other->type.kind == type->kind &&
                           other->type.register_class == type->register_class &&
                           type->kind == OperandKind::Register) {
                    operand.default_operand = static_cast<unsigned>(other - entry_.operands.data());
                } else {
                    return fail(line, "default of operand '" + operand.name +
                                          "' must be an integer or an earlier register operand");
                }
                optional = true;
            } else if (optional) {
                return fail(line, "operand '" + operand.name + "' follows an optional operand");
            }
            entry_.operands.push_back(std::move(operand));
        }
        return !reader_.failed();
    }

    // A term of an encoding field or constraint: NAME, NAME.base, or
    // NAME.offset.
    std::optional<ModelTerm> term(std::string_view text, unsigned line, bool negative) {
        const auto dot = text.find('.');
        const auto name = text.substr(0, dot);
        const auto* operand = find_operand(name);
        if (!operand) {
            fail(line, "unknown operand '" + std::string(name) + "'");
            return std::nullopt;
        }
        ModelTerm result{static_cast<unsigned>(operand - entry_.operands.data()), 0, negative};
        if (dot != std::string_view::npos) {
            const auto part = text.substr(dot + 1);
            if (operand->type.kind != OperandKind::Memory || (part != "base" && part != "offset")) {
                fail(line, "operand '" + std::string(name) + "' has no part '" +
                               std::string(part) + "'");
                return std::nullopt;
            }
            result.part = part == "base" ? 1U : 2U;
        } else if (operand->type.kind == OperandKind::Memory) {
            fail(line, "name the base or offset of memory operand '" + std::string(name) +
                           "', as in '" + std::string(name) + ".base'");
            return std::nullopt;
        }
        return result;
    }

    // `EXPR`: terms joined by '+' and '-', and integers.
    bool expression(std::string_view text, unsigned line, std::vector<ModelTerm>& terms,
                    std::int64_t& constant) {
        bool negative = false;
        std::size_t start = 0;
        if (!text.empty() && text.front() == '-') {
            negative = true;
            start = 1;
        }
        while (start <= text.size()) {
            const auto end = text.find_first_of("+-", start);
            const auto piece = text.substr(start, end == std::string_view::npos
                                                      ? std::string_view::npos
                                                      : end - start);
            if (const auto number = integer_text(piece)) {
                constant += negative ? -*number : *number;
            } else if (const auto item = term(piece, line, negative)) {
                terms.push_back(*item);
            } else {
                return false;
            }
            if (end == std::string_view::npos) break;
            negative = text[end] == '-';
            start = end + 1;
        }
        return true;
    }

    // Range of a term's values.
    std::pair<std::int64_t, std::int64_t> term_range(const ModelTerm& item) const {
        const auto& type = entry_.operands[item.operand].type;
        if (item.part == 2) return {type.offset_minimum, type.offset_maximum};
        return {type.minimum, type.maximum};
    }

    bool encoding() {
        const auto line = reader_.line("encoding");
        const auto text = reader_.text("encoding");
        if (!text) return !reader_.failed();
        struct Group {
            unsigned width{};
            bool fixed{};
            std::uint64_t bits{};
            ModelField field;
            bool slice{};
            std::string_view spelling;
        };
        std::vector<Group> groups;
        std::size_t position = 0;
        while (position < text->size()) {
            if ((*text)[position] == ' ') {
                ++position;
                continue;
            }
            const auto end = std::min(text->find(' ', position), text->size());
            const std::string_view item(text->data() + position, end - position);
            position = end;
            Group group;
            group.spelling = item;
            if (item.find_first_not_of("01") == std::string_view::npos) {
                group.fixed = true;
                group.width = static_cast<unsigned>(item.size());
                for (const char c : item) group.bits = (group.bits << 1) | (c == '1' ? 1U : 0U);
                groups.push_back(std::move(group));
                continue;
            }
            if (item.back() == ']') {
                const auto open = item.find('[');
                if (open == std::string_view::npos) {
                    return fail(line, "invalid encoding field '" + std::string(group.spelling) + "'");
                }
                const auto bits = item.substr(open + 1, item.size() - open - 2);
                const auto colon = bits.find(':');
                const auto high = integer_text(bits.substr(0, colon));
                const auto low = colon == std::string_view::npos
                                     ? high
                                     : integer_text(bits.substr(colon + 1));
                if (!high || !low || *low < 0 || *high < *low || *high >= 64) {
                    return fail(line, "invalid bit range in encoding field '" +
                                          std::string(group.spelling) + "'");
                }
                const auto item_term = term(item.substr(0, open), line, false);
                if (!item_term) return false;
                group.field.terms.push_back(*item_term);
                group.field.low = static_cast<unsigned>(*low);
                group.width = static_cast<unsigned>(*high - *low + 1);
                group.slice = true;
                groups.push_back(std::move(group));
                continue;
            }
            const auto colon = item.rfind(':');
            const auto width = colon == std::string_view::npos
                                   ? std::nullopt
                                   : integer_text(item.substr(colon + 1));
            if (!width || *width < 1 || *width > 64) {
                return fail(line, "encoding field '" + std::string(group.spelling) +
                                      "' needs a width, as in 'NAME:5'");
            }
            group.width = static_cast<unsigned>(*width);
            const auto expression_text = item.substr(0, colon);
            if (!find_operand(expression_text.substr(0, expression_text.find('.'))) &&
                identifier(expression_text)) {
                const auto number = model_.register_number(expression_text);
                if (!number || !find_register(target_, expression_text)) {
                    return fail(line, "'" + std::string(expression_text) +
                                          "' is neither an operand nor a register");
                }
                if (*number >= (1U << std::min(group.width, 31U))) {
                    return fail(line, "register '" + std::string(expression_text) +
                                          "' does not fit its " + std::to_string(group.width) +
                                          "-bit field");
                }
                group.field.register_number = *number;
                group.field.register_class =
                    find_register(target_, expression_text)->register_class;
                groups.push_back(std::move(group));
                continue;
            }
            if (!expression(expression_text, line, group.field.terms, group.field.constant)) {
                return false;
            }
            groups.push_back(std::move(group));
        }
        unsigned total = 0;
        for (const auto& group : groups) total += group.width;
        if (entry_.compressed) {
            if (total != 16 && total != 32)
                return fail(line, "a compressed MIPS encoding must have 16 or 32 bits");
            entry_.compressed->size = total / 8;
        } else if (entry_.thumb_bytes) {
            if (total != 16 && total != 32) return fail(line, "a Thumb encoding must have 16 or 32 bits");
            entry_.thumb_bytes = total / 8;
        } else if (total != model_.instruction_bits &&
                   !(total && total == model_.short_instruction_bits)) {
            return fail(line, "the encoding has " + std::to_string(total) + " bits; " +
                                  std::string(target_.architecture) + " instructions have " +
                                  std::to_string(model_.instruction_bits));
        }
        entry_.encoding_bytes = total / 8;
        // Bits from the most significant down.
        unsigned next = total;
        // The slices of each part of each operand, by operand * 3 + part.
        std::vector<std::vector<std::pair<unsigned, unsigned>>> slices(entry_.operands.size() * 3);
        std::vector<bool> placed(entry_.operands.size() * 3);
        for (auto& group : groups) {
            next -= group.width;
            if (group.fixed) {
                entry_.fixed_bits |= group.bits << next;
                continue;
            }
            auto& field = group.field;
            field.shift = next;
            field.width = group.width;
            for (const auto& item : field.terms) placed[item.operand * 3 + item.part] = true;
            if (group.slice) {
                const auto& item = field.terms.front();
                slices[item.operand * 3 + item.part].emplace_back(field.low, field.width);
            } else if (field.terms.size() == 1) {
                // A field of one operand tells its values apart.
                const auto& item = field.terms.front();
                const auto& operand = entry_.operands[item.operand];
                auto [minimum, maximum] = term_range(item);
                if (item.negative) {
                    const auto low = -maximum;
                    maximum = -minimum;
                    minimum = low;
                }
                minimum += field.constant;
                maximum += field.constant;
                if (operand.type.kind != OperandKind::Label &&
                    (!entry_.compressed || field.constant == 0) &&
                    !fits_field(minimum, maximum, field.width)) {
                    return fail(line, "field '" + std::string(group.spelling) + "' cannot hold the values " +
                                          std::to_string(minimum) + " to " +
                                          std::to_string(maximum) + " of operand '" +
                                          operand.name + "'");
                }
            }
            entry_.fields.push_back(field);
        }
        const auto mentions = [](const ModelField& field, std::size_t index, unsigned part) {
            return std::any_of(field.terms.begin(), field.terms.end(), [&](const ModelTerm& item) {
                return item.operand == index && item.part == part;
            });
        };
        for (std::size_t index = 0; index < entry_.operands.size(); ++index) {
            const auto& operand = entry_.operands[index];
            if (operand.name.empty()) continue;
            const auto& type = operand.type;
            const bool memory = type.kind == OperandKind::Memory;
            // An operand of one value needs no field.
            const bool single = memory ? type.offset_minimum == type.offset_maximum
                                       : type.kind != OperandKind::Label &&
                                             type.minimum == type.maximum;
            if (type.encoding != OperandType::Encoding::Field) {
                if (placed[index * 3])
                    return fail(line, "implicit operand '" + operand.name + "' cannot have an encoding field");
                continue;
            }
            const bool fixed_base = memory && ((entry_.compressed && type.maximum == 0) ||
                                                (type.minimum == type.maximum));
            if ((!placed[index * 3 + (memory ? 1 : 0)] && !fixed_base && (memory || !single)) ||
                (memory && !single && !placed[index * 3 + 2])) {
                return fail(line, "the encoding does not place operand '" + operand.name + "'");
            }
            // Slices hold each bit of a part's values once, and no other field
            // holds the part.
            for (unsigned part = 0; part < 3; ++part) {
                auto pieces = slices[index * 3 + part];
                if (pieces.empty() && !entry_.compressed) continue;
                std::sort(pieces.begin(), pieces.end());
                unsigned covered = 0;
                bool tiled = true;
                for (const auto& [low, width] : pieces) {
                    tiled = tiled && low == covered;
                    covered += width;
                }
                const auto bits = part == 2 ? value_bits(type.offset_minimum, type.offset_maximum)
                    : (part == 0) != memory ? value_bits(type.minimum, type.maximum) : 0;
                const auto others = std::count_if(
                    entry_.fields.begin(), entry_.fields.end(),
                    [&](const ModelField& field) { return mentions(field, index, part); });
                if (pieces.empty()) {
                    const auto field = std::ranges::find_if(entry_.fields, [&](const ModelField& f) {
                        return mentions(f, index, part);
                    });
                    if (field == entry_.fields.end() && bits == 0) continue;
                    if (bits != 0 && std::ranges::all_of(entry_.fields, [&](const ModelField& f) {
                            return !mentions(f, index, part) || f.width == bits ||
                                   f.terms.size() > 1 || f.constant != 0;
                        })) continue;
                }
                if (!tiled || covered != bits ||
                    static_cast<std::size_t>(others) != pieces.size()) {
                    return fail(line, "the slices of operand '" + operand.name +
                                          "' do not hold each of its " + std::to_string(bits) +
                                          " bits once");
                }
            }
            // A relocated value needs fields of its own that put its bits
            // where the architecture names.
            if (type.relocated_bits != 0) {
                const unsigned part = memory ? 2U : 0U;
                const auto wanted = type.relocated_slices.empty()
                                        ? std::vector<RelocatedSlice>{{0, type.relocated_bits, 0}}
                                        : type.relocated_slices;
                // Fields of the value alone, one unless they are slices.
                bool own = true;
                std::size_t uses = 0;
                for (const auto& field : entry_.fields) {
                    if (!mentions(field, index, part)) continue;
                    ++uses;
                    if (field.terms.size() != 1 || field.constant != 0 ||
                        field.terms[0].negative) {
                        own = false;
                    }
                }
                own = own && (uses == 1 || !slices[index * 3 + part].empty());
                const auto holds = [&](unsigned bit, unsigned at) {
                    return std::any_of(
                        entry_.fields.begin(), entry_.fields.end(), [&](const ModelField& field) {
                            return mentions(field, index, part) && bit >= field.low &&
                                   bit < field.low + field.width &&
                                   field.shift + (bit - field.low) == at;
                        });
                };
                for (const auto& slice : wanted) {
                    for (unsigned bit = 0; own && bit < slice.width; ++bit) {
                        own = holds(slice.low + bit, slice.shift + bit);
                    }
                }
                if (!own) {
                    const auto range = [](unsigned low, unsigned width) {
                        return std::to_string(low + width - 1) + "-" + std::to_string(low);
                    };
                    if (wanted.size() == 1 && wanted[0].low == 0 &&
                        wanted[0].width == type.relocated_bits) {
                        return fail(line, "operand '" + operand.name +
                                              "' needs a field of its own in bits " +
                                              range(wanted[0].shift, wanted[0].width));
                    }
                    std::string places;
                    for (std::size_t slice = 0; slice < wanted.size(); ++slice) {
                        places += slice == 0 ? "" : slice + 1 == wanted.size() ? " and " : ", ";
                        places += "bits " + range(wanted[slice].low, wanted[slice].width) +
                                  (slice == 0 ? " of its value" : "") + " in bits " +
                                  range(wanted[slice].shift, wanted[slice].width);
                    }
                    return fail(line, "operand '" + operand.name + "' needs fields of its own "
                                          "that hold " + places);
                }
            }
        }
        if (entry_.thumb_bytes) {
            // The first five bits must identify the width for every operand.
            auto bits = entry_.fixed_bits;
            if (total == 16) {
                for (const auto& field : entry_.fields)
                    bits |= ((1U << field.width) - 1U) << field.shift;
            }
            const auto prefix = bits >> (total - 5);
            if ((prefix >= 29) != (total == 32))
                return fail(line, "Thumb prefix does not match the instruction width");
        }
        entry_.encoded = true;
        return true;
    }

    bool check_compressed_encoding() {
        using namespace mips;
        using namespace mips::compressed;
        const auto line = reader_.line("encoding");
        auto& form = *entry_.compressed;
        if (form.extended && (form.mode != IsaMode::Mips16 || form.size != 4 ||
                              (entry_.fixed_bits >> 27) != 0b11110 ||
                              std::ranges::any_of(entry_.fields, [](const ModelField& field) {
                                  return field.shift + field.width > 27;
                              }))) {
            return fail(line, "EXTEND requires a 32-bit MIPS16 encoding with prefix 11110");
        }
        unsigned fixups = 0;
        for (unsigned index = 0; index < form.operands.size(); ++index) {
            auto& operand = form.operands[index];
            const auto f = operand.field;
            if (operand.reg == Register::PairFirst || operand.reg == Register::PairSecond) {
                if (form.operands.size() < 2 || form.operands[0].reg != Register::PairFirst ||
                    form.operands[1].reg != Register::PairSecond ||
                    index != (operand.reg == Register::PairFirst ? 0U : 1U))
                    return fail(line, "a mapped register pair must be the first two operands");
            }
            if (f == Field::FrameSave || f == Field::FrameRestore) {
                if (form.operands.size() != 1 || operand.bits != (form.extended ? 18U : 7U))
                    return fail(line, "invalid MIPS16 frame list encoding");
            }
            if (f == Field::RegisterList) {
                if (form.operands.size() != 2 || index != 0 || !form.operands[1].memory ||
                    operand.bits != (form.size == 4 ? 5U : 2U))
                    return fail(line, "a microMIPS register list must precede one memory operand");
            }

            if ((f == Field::FrameSave || f == Field::FrameRestore || f == Field::RegisterList) &&
                std::ranges::any_of(entry_.fields, [](const ModelField& field) {
                    return field.terms.size() != 1 || field.constant != 0 || field.terms.front().negative;
                })) return fail(line, "register list encodings require individual operand fields");

            // Resolved and ELF fixups insert their bits at ISA-defined positions.
            const auto part = operand.memory ? 2U : 0U;
            const auto at = [&](unsigned bit) -> std::optional<unsigned> {
                for (const auto& field : entry_.fields) {
                    if (field.terms.size() != 1 || field.constant != 0) continue;
                    const auto& term = field.terms.front();
                    if (!term.negative && term.operand == index && term.part == part &&
                        bit >= field.low && bit - field.low < field.width)
                        return field.shift + bit - field.low;
                }
                return {};
            };
            if (f == Field::Branch || f == Field::PcAddress || f == Field::Jump ||
                f == Field::Exchange || f == Field::PcRelative) {
                if (++fixups > 1) return fail(line, "an instruction may have only one relocatable operand");
                for (unsigned bit = 0; bit < operand.bits; ++bit) {
                    auto position = bit;
                    if (form.mode == IsaMode::Mips16) {
                        if ((f == Field::Branch || f == Field::PcAddress) && form.extended) {
                            if (operand.bits != 16) return fail(line, "an extended address needs 16 bits");
                            if (bit >= 5) position = bit + (bit < 11 ? 16 : 5);
                        } else if (f == Field::Jump || f == Field::Exchange) {
                            if (bit >= 16) position = bit < 21 ? bit + 5 : bit - 5;
                        } else if (form.size != 2) {
                            return fail(line, "a MIPS16 address needs a short or EXTEND encoding");
                        }
                    } else if (form.size != (operand.bits <= 10 && f == Field::Branch ? 2U : 4U)) {
                        return fail(line, "the address field does not fit this microMIPS instruction size");
                    }
                    if (at(bit) != position)
                        return fail(line, "address bits do not match the MIPS relocation field");
                }
            }
        }
        return true;
    }

    bool features(InstructionProperty property, std::vector<std::string>& destination) {
        const auto line = reader_.line(property);
        for (const auto& name : reader_.list(property)) {
            const auto& table = target_.subtargets->features;
            if (std::none_of(table.begin(), table.end(),
                             [&](const SubtargetFeature& feature) { return feature.name == name; })) {
                return fail(line, "unknown " + std::string(target_.architecture) + " feature '" +
                                      name + "'");
            }
            if (std::find(destination.begin(), destination.end(), name) != destination.end()) {
                return fail(line, "model property '" + std::string(property.name()) + "' lists '" +
                                      name + "' twice");
            }
            destination.push_back(name);
        }
        return !reader_.failed();
    }

    bool effects(InstructionProperty property, std::vector<ModelEffect>& destination) {
        const auto line = reader_.line(property);
        for (const auto& name : reader_.list(property)) {
            ModelEffect effect;
            effect.name = name;
            const bool base = name.ends_with(".base");
            const auto operand_name = std::string_view(name).substr(0, name.size() - (base ? 5 : 0));
            if (const auto* operand = find_operand(operand_name)) {
                if (base && operand->type.kind != OperandKind::Memory) {
                    return fail(line, "'" + name + "' needs a memory operand");
                }
                if (!base && operand->type.kind != OperandKind::Register) {
                    return fail(line, "operand '" + name + "' is not a register; name 'memory' "
                                          "or another resource");
                }
                effect.kind = ModelEffect::Kind::Operand;
                effect.operand = static_cast<unsigned>(operand - entry_.operands.data());
            } else if (find_register(target_, name)) {
                effect.kind = ModelEffect::Kind::Register;
            } else if (resource_name(name)) {
                effect.kind = ModelEffect::Kind::Resource;
            } else {
                return fail(line, "invalid resource name '" + name + "'");
            }
            if (std::any_of(destination.begin(), destination.end(),
                            [&](const ModelEffect& other) { return other.name == name; })) {
                return fail(line, "model property '" + std::string(property.name()) + "' lists '" +
                                      name + "' twice");
            }
            destination.push_back(std::move(effect));
        }
        return !reader_.failed();
    }

    // `keeps`: register operands that the form writes.
    bool keeps() {
        const auto line = reader_.line("keeps");
        for (const auto& name : reader_.list("keeps")) {
            const auto* operand = find_operand(name);
            const auto index =
                operand ? static_cast<unsigned>(operand - entry_.operands.data()) : 0U;
            if (!operand || operand->type.kind != OperandKind::Register ||
                std::none_of(entry_.writes.begin(), entry_.writes.end(),
                             [&](const ModelEffect& effect) {
                                 return effect.kind == ModelEffect::Kind::Operand &&
                                        effect.operand == index;
                             })) {
                return fail(line, "'keeps' names '" + name +
                                      "', which is not a register operand that the form writes");
            }
            if (std::find(entry_.keeps.begin(), entry_.keeps.end(), index) != entry_.keeps.end()) {
                return fail(line, "model property 'keeps' lists '" + name + "' twice");
            }
            entry_.keeps.push_back(index);
        }
        return !reader_.failed();
    }

    // `undefines`: resources that the form writes, of which only memory has a
    // meaning for the compiler.
    bool undefines() {
        const auto line = reader_.line("undefines");
        for (const auto& item : reader_.list("undefines")) {
            const auto condition = item.find(" if ");
            const auto name = item.substr(0, condition);
            if (std::ranges::none_of(entry_.writes, [&](const ModelEffect& effect) {
                    return effect.kind == ModelEffect::Kind::Resource && effect.name == name;
                })) {
                return fail(line, "'undefines' names '" + name + "', which is not a resource that the form writes");
            }
            OperandCondition when;
            if (condition != std::string::npos &&
                !operand_condition(std::string_view(item).substr(condition + 4), line,
                                   "'undefines' condition", when)) return false;
            if (name != "memory") continue;
            if (entry_.undefines_memory) return fail(line, "model property 'undefines' lists 'memory' twice");
            entry_.undefines_memory = std::move(when);
        }
        return !reader_.failed();
    }

    // `OPERAND=V|V...` of an ` if ` clause.
    bool operand_condition(std::string_view text, unsigned line, const std::string& what,
                           OperandCondition& result) {
        const auto malformed = [&] { return fail(line, what + " must be 'if OPERAND=V|V'"); };
        const auto equals = text.find('=');
        if (equals == std::string_view::npos) return malformed();
        result.operand = immediate_operand(text.substr(0, equals), line);
        if (!result.operand) return false;
        for (auto rest = text.substr(equals + 1);;) {
            const auto bar = rest.find('|');
            const auto value = integer_text(rest.substr(0, bar));
            if (!value || *value < 0) return malformed();
            result.values.push_back(static_cast<std::uint64_t>(*value));
            if (bar == std::string_view::npos) return true;
            rest.remove_prefix(bar + 1);
        }
    }

    bool distinct() {
        const auto* property = reader_.find("distinct");
        if (!property) return true;
        if (property->value.kind == ModelValue::Kind::List && property->value.list.empty()) return true;
        if (property->value.kind != ModelValue::Kind::Groups) {
            return fail(property->line, "distinct must be a list of register operand lists");
        }
        for (const auto& group : property->value.groups) {
            if (group.size() < 2) return fail(property->line, "distinct groups require at least two operands");
            std::vector<unsigned> indices;
            for (const auto& name : group) {
                const auto* operand = find_operand(name);
                if (!operand || (operand->type.kind != OperandKind::Register &&
                                 operand->type.kind != OperandKind::Memory)) {
                    return fail(property->line, "distinct names unknown register operand '" + name + "'");
                }
                const auto index = static_cast<unsigned>(operand - entry_.operands.data());
                if (std::find(indices.begin(), indices.end(), index) != indices.end()) {
                    return fail(property->line, "distinct repeats operand '" + name + "'");
                }
                indices.push_back(index);
            }
            entry_.distinct.push_back(std::move(indices));
        }
        return true;
    }

    bool hazard_facts() {
        // Resource names first, so that the facts can refer to them.
        std::vector<std::tuple<std::string, unsigned, std::optional<unsigned>,
                               std::optional<unsigned>, std::vector<std::uint64_t>, bool, std::string>>
            parsed;
        for (const bool writes : {false, true}) {
            const auto property = writes ? InstructionProperty("hazard_writes")
                                         : InstructionProperty("hazard_uses");
            const auto line = reader_.line(property);
            for (const auto& item : reader_.list(property)) {
                const auto condition = item.find(" if ");
                const std::string_view main(item.data(),
                                            condition == std::string::npos ? item.size() : condition);
                const auto at = main.rfind('@');
                auto timing = main.substr(at + 1);
                std::string stage_name;
                if (const auto colon = timing.find(':'); colon != timing.npos) {
                    stage_name = timing.substr(0, colon);
                    if (!resource_name(stage_name)) return fail(line, "invalid hazard stage name in '" + item + "'");
                    timing.remove_prefix(colon + 1);
                }
                const auto stage = at == main.npos ? std::nullopt : integer_text(timing);
                if (!stage || *stage < 0 || *stage > 255) {
                    return fail(line, "hazard fact '" + item +
                                          "' needs a stage, as in 'resource@4'");
                }
                auto head = main.substr(0, at);
                std::optional<unsigned> operand;
                if (head.ends_with(']')) {
                    const auto open = head.find('[');
                    if (open == std::string_view::npos) {
                        return fail(line, "invalid hazard fact '" + item + "'");
                    }
                    operand = immediate_operand(head.substr(open + 1, head.size() - open - 2), line);
                    if (!operand) return false;
                    head = head.substr(0, open);
                }
                if (!resource_name(head)) return fail(line, "invalid hazard fact '" + item + "'");
                OperandCondition when;
                if (condition != std::string::npos &&
                    !operand_condition(std::string_view(item).substr(condition + 4), line,
                                       "hazard fact condition", when)) return false;
                parsed.emplace_back(std::string(head), static_cast<unsigned>(*stage), operand, when.operand,
                                    std::move(when.values), writes, std::move(stage_name));
            }
        }
        for (const auto& item : parsed) {
            if (std::find(entry_.hazard_resources.begin(), entry_.hazard_resources.end(),
                          std::get<0>(item)) == entry_.hazard_resources.end()) {
                entry_.hazard_resources.push_back(std::get<0>(item));
            }
        }
        for (auto& [resource, stage, operand, when, values, writes, stage_name] : parsed) {
            const auto& stored = *std::find(entry_.hazard_resources.begin(),
                                            entry_.hazard_resources.end(), resource);
            HazardFact fact{stored, stage, operand, when, std::move(values), std::move(stage_name)};
            (writes ? entry_.hazard_writes : entry_.hazard_uses).push_back(std::move(fact));
        }
        return true;
    }

    std::optional<unsigned> immediate_operand(std::string_view name, unsigned line) {
        const auto* operand = find_operand(name);
        if (!operand || operand->type.kind != OperandKind::Immediate) {
            fail(line, "'" + std::string(name) + "' is not an immediate operand");
            return std::nullopt;
        }
        return static_cast<unsigned>(operand - entry_.operands.data());
    }

    bool expansions(InstructionProperty property, std::vector<ModelExpansion>& destination) {
        const auto line = reader_.line(property);
        for (const auto& item : reader_.list(property)) {
            ModelExpansion expansion;
            const auto space = item.find(' ');
            expansion.mnemonic = item.substr(0, space);
            if (expansion.mnemonic.empty()) return fail(line, "empty expansion line");
            if (space != std::string::npos) {
                std::size_t start = space + 1;
                while (start <= item.size()) {
                    const auto comma = item.find(',', start);
                    const auto piece = trim(std::string_view(item).substr(
                        start, comma == std::string::npos ? std::string::npos : comma - start));
                    ModelExpansion::Operand operand;
                    if (piece.starts_with('$')) {
                        const auto name = piece.substr(1);
                        const auto number = model_.register_number(name);
                        if (!number || !find_register(target_, name)) {
                            return fail(line, "unknown register '" + piece + "'");
                        }
                        operand.kind = ModelExpansion::Operand::Kind::Register;
                        operand.register_name = name;
                        operand.register_number = *number;
                    } else {
                        const bool negated = piece.starts_with('-');
                        const auto name = negated ? piece.substr(1) : piece;
                        const auto* source = find_operand(name);
                        if (!source || source->name.empty()) {
                            return fail(line, "unknown operand '" + name + "' in '" + item + "'");
                        }
                        if (negated && source->type.kind != OperandKind::Immediate &&
                            source->type.kind != OperandKind::Expression) {
                            return fail(line, "only an immediate operand can be negated in '" +
                                                  item + "'");
                        }
                        operand.kind = negated ? ModelExpansion::Operand::Kind::Negated
                                               : ModelExpansion::Operand::Kind::Operand;
                        operand.operand = static_cast<unsigned>(source - entry_.operands.data());
                    }
                    expansion.operands.push_back(std::move(operand));
                    if (comma == std::string::npos) break;
                    start = comma + 1;
                }
            }
            destination.push_back(std::move(expansion));
        }
        return !reader_.failed();
    }

    bool constraints() {
        const auto line = reader_.line("constraints");
        for (const auto& item : reader_.list("constraints")) {
            using Comparison = ModelConstraint::Comparison;
            constexpr std::pair<std::string_view, Comparison> comparisons[] = {
                {"<=", Comparison::LessEqual}, {">=", Comparison::GreaterEqual},
                {"==", Comparison::Equal},     {"!=", Comparison::NotEqual},
                {"<", Comparison::Less},       {">", Comparison::Greater},
            };
            ModelConstraint constraint;
            constraint.text = item;
            std::size_t at = std::string::npos;
            std::size_t length = 0;
            for (const auto& [spelling, comparison] : comparisons) {
                at = item.find(spelling);
                if (at != std::string::npos) {
                    constraint.comparison = comparison;
                    length = spelling.size();
                    break;
                }
            }
            if (at == std::string::npos) {
                return fail(line, "constraint '" + item + "' needs a comparison, as in "
                                      "'pos+size <= 32'");
            }
            const auto left = trim(std::string_view(item).substr(0, at));
            const auto right = trim(std::string_view(item).substr(at + length));
            const auto bound = integer_text(right);
            if (!bound) return fail(line, "constraint '" + item + "' must compare with an integer");
            constraint.bound = *bound;
            std::string compact;
            for (const char c : left) {
                if (c != ' ') compact.push_back(c);
            }
            if (!expression(compact, line, constraint.terms, constraint.constant)) return false;
            for (const auto& item_term : constraint.terms) {
                const auto kind = entry_.operands[item_term.operand].type.kind;
                if (kind != OperandKind::Immediate && kind != OperandKind::Register) {
                    return fail(line, "constraint '" + item +
                                          "' names an operand that is neither an immediate "
                                          "nor a register");
                }
            }
            entry_.constraints.push_back(std::move(constraint));
        }
        return !reader_.failed();
    }

private:
    bool fail(unsigned line, std::string message) { return reader_.fail(line, std::move(message)); }

    // The target's operand type `name`, built once per architecture.
    const std::optional<OperandType>& operand_type(const std::string& name) {
        static std::unordered_map<std::string, std::optional<OperandType>> types;
        const auto key = std::string(target_.architecture) + '\n' + name;
        const auto found = types.find(key);
        if (found != types.end()) return found->second;
        return types.emplace(key, model_.operand_type(name)).first->second;
    }

    const ModelOperand* find_operand(std::string_view name) const {
        for (const auto& operand : entry_.operands) {
            if (!operand.name.empty() && operand.name == name) return &operand;
        }
        return nullptr;
    }

    EntryReader& reader_;
    const TargetInfo& target_;
    const InstructionModel& model_;
    ModelInstruction& entry_;
};

std::string operand_signature(const ModelInstruction& entry) {
    std::string result;
    for (const auto& operand : entry.operands) {
        if (!result.empty()) result += ", ";
        result += operand.spelling;
    }
    return result;
}

std::string effect_signature(const ModelInstruction& entry) {
    std::string result;
    const auto add = [&](std::string_view key, const auto& items, const auto& name_of) {
        if (items.empty()) return;
        if (!result.empty()) result += ' ';
        result += key;
        result += '=';
        for (std::size_t index = 0; index < items.size(); ++index) {
            if (index != 0) result += ',';
            result += name_of(items[index]);
        }
    };
    const auto effect_name = [](const ModelEffect& effect) -> const std::string& {
        return effect.name;
    };
    const auto text = [](const std::string& item) -> const std::string& { return item; };
    add("reads", entry.reads, effect_name);
    add("writes", entry.writes, effect_name);
    add("hazards", entry.hazards, text);
    const auto flag = [&](std::string_view item) {
        if (!result.empty()) result += ' ';
        result += item;
    };
    if (entry.control != InstructionControlEffect::None) {
        flag("control=" + std::string(control_name(entry.control)));
    }
    for (const auto& [name, condition] : branch_conditions) {
        if (condition == entry.branch_condition) flag("condition=" + std::string(name));
    }
    if (entry.delay_slot) flag("delay_slot");
    if (entry.likely) flag("likely");
    return result;
}

// The entry an alias re-spells, or the entry.
const ModelInstruction& spelled_entry(const InstructionTable& table,
                                      const ModelInstruction& entry) {
    return entry.is_alias() ? table.entries[entry.alias_entry] : entry;
}

// Whether the operands of `entry` can take the operands of an expansion
// line of `macro`.
bool expansion_matches(const ModelInstruction& macro, const ModelExpansion& line,
                       const ModelInstruction& entry) {
    // A line may leave out the optional operands.
    if (entry.operands.size() < line.operands.size()) return false;
    for (auto index = line.operands.size(); index < entry.operands.size(); ++index) {
        const auto& omitted = entry.operands[index];
        if (!omitted.default_value && !omitted.default_operand) return false;
    }
    for (std::size_t index = 0; index < line.operands.size(); ++index) {
        const auto& field = entry.operands[index];
        const auto& source = line.operands[index];
        using Kind = ModelExpansion::Operand::Kind;
        if (source.kind == Kind::Register) {
            if (field.type.kind != OperandKind::Register) return false;
            if (field.name.empty() && field.literal_number != source.register_number) return false;
            continue;
        }
        const auto& type = macro.operands[source.operand].type;
        if (!field.name.empty() && field.type.kind == OperandKind::Immediate &&
            (type.kind == OperandKind::Immediate || type.kind == OperandKind::Expression)) {
            continue;
        }
        if (source.kind == Kind::Operand && type.kind == OperandKind::Register &&
            field.type.kind == OperandKind::Register && !field.name.empty() &&
            field.type.register_class == type.register_class) {
            continue;
        }
        return false;
    }
    return true;
}

bool names_operand(const std::vector<ModelEffect>& effects, unsigned index) {
    return std::any_of(effects.begin(), effects.end(), [&](const ModelEffect& effect) {
        return effect.kind == ModelEffect::Kind::Operand && effect.operand == index;
    });
}

bool names_resource(const std::vector<ModelEffect>& effects, std::string_view name) {
    return std::any_of(effects.begin(), effects.end(), [&](const ModelEffect& effect) {
        return effect.kind != ModelEffect::Kind::Operand && effect.name == name;
    });
}

// The role of operand `index` in a form of `count` operands: a register
// that it writes is an output, one whose value it also reads or keeps, or
// that an omitted operand reads through its default, is both; a memory
// operand follows the form's effects on memory.
InstructionOperandRole operand_role(const ModelInstruction& entry, unsigned index,
                                    std::size_t count) {
    bool read = false;
    bool written = false;
    if (entry.operands[index].type.kind == OperandKind::Memory) {
        if (entry.x86 && entry.x86->operands[index].memory_role)
            return *entry.x86->operands[index].memory_role;
        read = names_resource(entry.reads, "memory");
        written = names_resource(entry.writes, "memory");
    } else {
        read = names_operand(entry.reads, index) ||
               std::find(entry.keeps.begin(), entry.keeps.end(), index) != entry.keeps.end();
        written = names_operand(entry.writes, index);
        for (auto omitted = count; omitted < entry.operands.size(); ++omitted) {
            if (entry.operands[omitted].default_operand != index) continue;
            read = read || names_operand(entry.reads, static_cast<unsigned>(omitted));
            written = written || names_operand(entry.writes, static_cast<unsigned>(omitted));
        }
    }
    if (read && written) return InstructionOperandRole::InOut;
    return written ? InstructionOperandRole::Output : InstructionOperandRole::Input;
}

// Whether a form keeps a part of operand `index` and reads nothing else of it.
bool keeps_operand(const ModelInstruction& entry, unsigned index) {
    return std::find(entry.keeps.begin(), entry.keeps.end(), index) != entry.keeps.end() &&
        !names_operand(entry.reads, index);
}

// Why an encoded entry gives no built-in form, completing "has no built-in
// form: "; empty when it gives forms.
std::string builtin_unavailability(const TargetInfo& target, const ModelInstruction& entry) {
    if (entry.compressed) return "its encoding requires a compressed MIPS mode";
    if (entry.thumb_bytes) return "its encoding requires Thumb state";
    if (entry.x86) {
        namespace flags = x86_64::encoding::flag;
        if (entry.x86->encoding &&
            (entry.x86->encoding->flags & (flags::legacy_mode | flags::intel_only))) {
            return "its encoding is unavailable in 64-bit AT&T assembly";
        }
        for (const auto& operand : entry.operands) {
            if (!operand.type.exposable)
                return "its operand '" + operand.spelling + "' cannot be a built-in operand";
        }
        using C = InstructionControlEffect;
        const auto& fields = entry.x86->operands;
        const bool label = std::ranges::any_of(fields, [](const auto& f) { return f.field.allow_label; });
        const bool branch = entry.control == C::ConditionalBranch || entry.control == C::UnconditionalBranch;
        if ((label || branch) && !(branch && fields.size() == 1 &&
            (label || (entry.control == C::UnconditionalBranch && fields[0].field.assembly_indirect))))
            return "its built-in control transfer needs one label or indirect jump operand";
        for (const auto& effect : entry.writes) {
            if (effect.kind == ModelEffect::Kind::Operand &&
                entry.operands[effect.operand].type.kind == OperandKind::Memory)
                return "it writes the base of a memory operand";
        }
        return {};
    }
    const bool transfers = entry.control == InstructionControlEffect::UnconditionalBranch ||
                           entry.control == InstructionControlEffect::ConditionalBranch;
    for (const auto& effect : entry.writes) {
        if (effect.kind == ModelEffect::Kind::Operand &&
            entry.operands[effect.operand].type.kind == OperandKind::Memory) {
            return "it writes the base of a memory operand";
        }
    }
    bool label = false;
    for (const auto& operand : entry.operands) {
        if (operand.name.empty()) continue;
        if (!operand.type.exposable && !operand.type.implicit_builtin) {
            return "its operand '" + operand.spelling + "' cannot be a built-in operand";
        }
        if (operand.type.kind == OperandKind::Label && !operand.type.pc_relative_label) {
            if (!transfers) {
                return "its label operand '" + operand.spelling + "' needs a jump or a branch";
            }
            label = true;
        }
    }
    if (!transfers) {
        if (target.architecture != "mips") {
            if (!entry.distinct.empty())
                return "its register operands must be distinct, which managed instruction built-ins do not arrange";
            for (const auto& constraint : entry.constraints) {
                for (const auto& term : constraint.terms) {
                    if (entry.operands[term.operand].type.kind == OperandKind::Register)
                        return "its register operands must satisfy '" + constraint.text +
                               "', which register allocation does not arrange";
                }
            }
        }
        return {};
    }
    // A branch built-in is a comparison and a branch to a label, whatever
    // instruction does them: anything else that the form does is lost.
    if (!label) return "it transfers control to an address in a register";
    // A direct jump that writes a link register keeps the complete form.
    if (entry.control == InstructionControlEffect::UnconditionalBranch &&
        entry.operands.size() == 1 && entry.operands.front().type.entry_target &&
        entry.writes.size() == 1 && find_register(target, entry.writes.front().name) &&
        entry.reads.empty())
        return {};
    if (!entry.writes.empty()) {
        return "it writes '" + entry.writes.front().name + "' as it transfers control";
    }
    if (entry.control == InstructionControlEffect::ConditionalBranch &&
        entry.branch_condition == InstructionBranchCondition::None) {
        return "it branches on a condition that its entry does not state";
    }
    for (const auto& effect : entry.reads) {
        if (effect.kind != ModelEffect::Kind::Operand &&
            !(effect.kind == ModelEffect::Kind::Resource && entry.reads.size() == 1 &&
              (entry.branch_condition == InstructionBranchCondition::FccTrue ||
               entry.branch_condition == InstructionBranchCondition::FccFalse))) {
            return "it reads '" + effect.name + "' as it transfers control";
        }
    }
    return {};
}

// The built-in name of a mnemonic: `$::_` and the mnemonic with `_` for
// each `.`, as `$::_add_s` for `add.s`.
std::string builtin_name(std::string_view mnemonic) {
    std::string result = "$::_";
    for (const char c : mnemonic) result.push_back(c == '.' ? '_' : c);
    return result;
}

// Whether `feature` gives `other` through the prerequisites of the target's
// features.
bool implies(const TargetInfo& target, std::string_view feature, std::string_view other) {
    if (feature == other) return true;
    for (const auto& item : target.subtargets->features) {
        if (item.name != feature) continue;
        return std::any_of(item.prerequisites.begin(), item.prerequisites.end(),
                           [&](std::string_view next) { return implies(target, next, other); });
    }
    return false;
}

// The registry forms named `name` of the encoded entry `entry`, which entry
// `index` spells: one for each feature that has the instruction, each
// register width that its operands take (one width for all of them), and
// each number of its optional operands. Literal registers are no built-in
// operands; the forms print them.
void add_builtin_forms(const TargetInfo& target, std::string_view name,
                       const ModelInstruction& entry, InstructionCostId cost, std::size_t index,
                       InstructionTable& table) {
    std::vector<std::string_view> alternatives;
    for (const auto& feature : entry.features) alternatives.push_back(feature);
    if (alternatives.empty()) alternatives.push_back(target.architecture);
    std::size_t required = 0;
    std::size_t widths = 1;
    for (const auto& operand : entry.operands) {
        if (!operand.default_value && !operand.default_operand) ++required;
        widths = std::max(widths, operand.type.widths.size());
    }
    auto maximum = entry.operands.size();
    while (maximum > required && entry.operands[maximum - 1].type.implicit_builtin) --maximum;
    // Equal-number register fields encode one register. Expose it once.
    std::vector<unsigned> register_source(entry.operands.size());
    for (unsigned slot = 0; slot < register_source.size(); ++slot)
        register_source[slot] = slot;
    if (entry.control == InstructionControlEffect::None) {
        for (const auto& relation : entry.constraints) {
            if (relation.comparison != InstructionConstraint::Comparison::Equal ||
                relation.bound != relation.constant || relation.terms.size() != 2)
                continue;
            const auto& a = relation.terms[0];
            const auto& b = relation.terms[1];
            if (a.negative == b.negative || a.part || b.part ||
                entry.operands[a.operand].type.kind != OperandKind::Register ||
                entry.operands[a.operand].type_name != entry.operands[b.operand].type_name)
                continue;
            auto low = register_source[a.operand];
            auto high = register_source[b.operand];
            if (low > high) std::swap(low, high);
            for (auto& slot : register_source)
                if (slot == high) slot = low;
        }
    }
    for (const auto alternative : alternatives) {
        for (std::size_t width = 0; width < widths; ++width) {
            for (auto count = required; count <= maximum; ++count) {
                InstructionEntry form;
                form.name = name;
                form.assembly_mnemonic = entry.x86
                    ? (entry.x86->locked_mnemonic.empty() ? table.entries[index].mnemonic
                                                         : entry.x86->locked_mnemonic)
                    : entry.mnemonic;
                std::vector<std::string_view> required_features;
                std::vector<std::string_view> forbidden(entry.excludes.begin(),
                                                        entry.excludes.end());
                // The built-in operand of each entry operand.
                std::vector<std::optional<unsigned>> positions(entry.operands.size());
                for (std::size_t slot = 0; slot < count; ++slot) {
                    const auto& operand = entry.operands[slot];
                    const auto& type = operand.type;
                    if (type.implicit_builtin) continue;
                    if (operand.name.empty()) {
                        form.assembly_literals.push_back(
                            {static_cast<unsigned>(form.operands.size()), operand.spelling});
                        continue;
                    }
                    if (register_source[slot] != slot) {
                        const auto first = register_source[slot];
                        const auto position = *positions[first];
                        positions[slot] = position;
                        form.repeated_registers.emplace_back(slot, position);
                        const auto role = operand_role(entry, static_cast<unsigned>(slot), count);
                        auto& original = form.operands[position].role;
                        if (role != original) original = InstructionOperandRole::InOut;
                        continue;
                    }
                    InstructionOperandEntry field;
                    if (entry.x86) {
                        field = entry.x86->operands[slot].field;
                        field.role = operand_role(entry, static_cast<unsigned>(slot), count);
                        field.keeps = keeps_operand(entry, static_cast<unsigned>(slot));
                        positions[slot] = static_cast<unsigned>(form.operands.size());
                        form.operands.push_back(std::move(field));
                        continue;
                    }
                    field.role = operand_role(entry, static_cast<unsigned>(slot), count);
                    field.keeps = keeps_operand(entry, static_cast<unsigned>(slot));
                    field.operand_type = type.id;
                    switch (type.kind) {
                    case OperandKind::Register: {
                        // A register group with a memory width is staged
                        // from a designator by the native backend.
                        if (type.memory_bits) {
                            field.allow_memory = true;
                            field.memory_bits = type.memory_bits;
                            if (field.role != InstructionOperandRole::Output)
                                form.implicit_reads.push_back("memory");
                            if (field.role != InstructionOperandRole::Input)
                                form.implicit_writes.push_back("memory");
                        } else field.allow_register = true;
                        field.register_class = type.register_class;
                        const auto& chosen = type.widths[std::min(width, type.widths.size() - 1)];
                        field.value_bits = chosen.bits;
                        field.lane_bits = chosen.lane_bits;
                        for (const auto& reg : target.registers) {
                            if (reg.register_class != type.register_class) continue;
                            if (!field.register_bits || reg.bits == chosen.bits)
                                field.register_bits = reg.bits;
                            if (reg.reads_zero && field.role == InstructionOperandRole::Input &&
                                std::ranges::any_of(reg.instruction_scalar_modes, [&](auto mode) {
                                    return mode.bits == chosen.bits && !mode.floating;
                                }))
                                field.zero_register = reg.name;
                        }
                        if (!chosen.feature.empty()) required_features.push_back(chosen.feature);
                        break;
                    }
                    case OperandKind::Immediate:
                        field.allow_immediate = true;
                        field.immediate_bits = value_bits(type.minimum, type.maximum);
                        field.immediate_signed = type.minimum < 0;
                        field.immediate_range = true;
                        field.immediate_minimum = type.minimum;
                        field.immediate_maximum = type.maximum;
                        field.assembly_immediate_prefix = type.immediate_prefix;
                        break;
                    case OperandKind::Memory:
                        field.allow_memory = true;
                        field.memory_bits = type.memory_bits;
                        field.memory_offset_minimum = type.offset_minimum;
                        field.memory_offset_maximum = type.offset_maximum;
                        break;
                    case OperandKind::Label:
                        field.allow_label = true;
                        field.symbolic_label = type.pc_relative_label ||
                            (type.entry_target && !entry.writes.empty());
                        field.label_scope = type.entry_target ? InstructionLabelScope::AnyVisible
                                                             : InstructionLabelScope::SameFunction;
                        break;
                    case OperandKind::Expression: break;
                    }
                    required_features.insert(required_features.end(),
                                             type.required_features.begin(),
                                             type.required_features.end());
                    forbidden.insert(forbidden.end(), type.forbidden_features.begin(),
                                     type.forbidden_features.end());
                    positions[slot] = static_cast<unsigned>(form.operands.size());
                    form.operands.push_back(field);
                }
                // Branch alternatives select their encoding after allocation.
                for (const auto& constraint : entry.constraints) {
                    const bool uses_register = std::ranges::any_of(
                        constraint.terms, [&](const ModelTerm& term) {
                            return entry.operands[term.operand].type.kind ==
                                   OperandKind::Register;
                        });
                    if (uses_register && entry.control == InstructionControlEffect::ConditionalBranch)
                        continue;
                    InstructionConstraint relation;
                    relation.constant = constraint.constant;
                    relation.comparison = constraint.comparison;
                    relation.bound = constraint.bound;
                    for (const auto& term : constraint.terms) {
                        if (const auto position = positions[term.operand]) {
                            relation.terms.emplace_back(*position, term.negative);
                        } else {
                            const auto value =
                                entry.operands[term.operand].default_value.value_or(0);
                            relation.constant += term.negative ? -value : value;
                        }
                    }
                    auto& constraints = uses_register ? form.register_constraints : form.constraints;
                    constraints.push_back(std::move(relation));
                }
                if ((entry.branch_condition == InstructionBranchCondition::FccTrue ||
                     entry.branch_condition == InstructionBranchCondition::FccFalse) &&
                    names_resource(entry.reads, "fcsr"))
                    required_features.push_back("hard-float");
                std::vector<std::string_view> unique;
                for (const auto feature : required_features) {
                    if (!implies(target, alternative, feature) &&
                        std::find(unique.begin(), unique.end(), feature) == unique.end()) {
                        unique.push_back(feature);
                    }
                }
                form.feature = alternative;
                if (alternative == target.architecture && !unique.empty()) {
                    form.feature = unique.front();
                    unique.erase(unique.begin());
                }
                form.required_features = std::move(unique);
                if (entry.x86) {
                    const auto& x86 = *entry.x86;
                    form.required_features.assign(x86.requires_features.begin(), x86.requires_features.end());
                    form.stack_delta = x86.stack_delta;
                    form.ordered_stack_delta = x86.x87_stack_delta;
                    form.ordered_stack_reset = x86.x87_stack_reset;
                    form.assembly_mask_operand = x86.mask;
                    form.assembly_zeroing = x86.zeroing;
                    form.assembly_broadcast_operand = x86.broadcast;
                    form.assembly_broadcast_count = x86.broadcast_count;
                    form.assembly_operand_prefix = x86.rounding;
                }
                std::vector<std::string_view> excluded;
                for (const auto feature : forbidden) {
                    if (std::find(excluded.begin(), excluded.end(), feature) == excluded.end()) {
                        excluded.push_back(feature);
                    }
                }
                form.forbidden_features = std::move(excluded);
                for (const auto& effect : entry.reads) {
                    if (effect.kind != ModelEffect::Kind::Operand) {
                        form.implicit_reads.push_back(effect.name);
                    }
                }
                for (const auto& effect : entry.writes) {
                    if (effect.kind != ModelEffect::Kind::Operand) {
                        form.implicit_writes.push_back(effect.name);
                    }
                }
                for (const auto& group : entry.distinct) {
                    std::vector<unsigned> mapped;
                    for (auto operand_index : group) {
                        if (positions[operand_index] &&
                            std::ranges::find(mapped, *positions[operand_index]) == mapped.end())
                            mapped.push_back(*positions[operand_index]);
                    }
                    if (mapped.size() > 1) form.distinct.push_back(std::move(mapped));
                }
                form.control = entry.control;
                form.branch_condition = entry.branch_condition;
                form.operation = entry.operation;
                form.privileged = entry.privileged;
                form.volatile_effect = entry.volatile_effect;
                form.undefines_memory = entry.undefines_memory;
                if (form.undefines_memory && form.undefines_memory->operand) {
                    const auto position = positions[*form.undefines_memory->operand];
                    if (position) form.undefines_memory->operand = position;
                    else form.undefines_memory.reset();
                }
                // Hazard facts name the built-in's operands; a form that
                // leaves out an operand they name has none.
                bool facts = true;
                const auto remap = [&](std::vector<HazardFact> items) {
                    for (auto& fact : items) {
                        for (auto* operand : {&fact.operand, &fact.when_operand}) {
                            if (!*operand) continue;
                            facts = facts && positions[**operand].has_value();
                            if (positions[**operand]) *operand = *positions[**operand];
                        }
                    }
                    return items;
                };
                form.hazard_uses = remap(entry.hazard_uses);
                form.hazard_writes = remap(entry.hazard_writes);
                if (!facts) continue;
                form.delay_slot = entry.delay_slot;
                table.builtins.push_back(std::move(form));
                table.builtin_costs.push_back(cost);
                table.builtin_entries.push_back(index);
            }
        }
    }
}

// Checks one architecture's table as a whole and derives what the target
// takes from it.
bool complete_table(const TargetInfo& target, InstructionTable& table,
                    Diagnostics& diagnostics) {
    const auto& model = *target.instruction_model;
    const auto fail = [&](const std::string& position, std::string message) {
        diagnostics.file_error(position, std::move(message));
        return false;
    };
    table.forms.clear();
    table.x86_encodings.clear();
    table.costs.clear();
    table.cost_listing.clear();
    table.builtins.clear();
    table.builtin_costs.clear();
    table.builtin_entries.clear();
    table.unexposed.clear();
    auto& entries = table.entries;
    std::unordered_map<std::string_view, std::size_t> names;
    for (std::size_t index = 0; index < entries.size(); ++index) {
        if (!names.emplace(entries[index].name, index).second) {
            return fail(entries[index].position(),
                        "duplicate " + table.architecture + " instruction '" +
                            entries[index].name + "'");
        }
    }
    const bool x86 = target.architecture == "x86-64";
    for (auto& entry : entries) {
        if (entry.x86 && entry.x86->encoding) entry.x86->encoding->mnemonic = entry.mnemonic;
        if (!entry.is_alias()) continue;
        const auto found = names.find(entry.alias);
        if (found == names.end()) {
            return fail(entry.position("alias"),
                        "alias of unknown " + table.architecture + " instruction '" + entry.alias +
                            "'");
        }
        if (entries[found->second].is_alias()) {
            return fail(entry.position("alias"), "alias of alias '" + entry.alias + "'");
        }
        if (x86 && (!entries[found->second].x86->encoding ||
                    !entries[found->second].x86->locked_mnemonic.empty())) {
            return fail(entry.position("alias"),
                        "an x86 alias needs a model encoding without a lock prefix and a new mnemonic");
        }
        entry.alias_entry = found->second;
    }
    for (std::size_t index = 0; index < entries.size(); ++index) {
        auto& entry = entries[index];
        if (entry.assembler_family()) {
            for (auto& alt : entry.x86->alternatives) {
                alt.form.mnemonic = alt.mnemonic;
                table.x86_encodings[alt.mnemonic].push_back({&alt.form, &entry});
            }
            continue;
        }
        table.forms[entry.mnemonic].push_back(index);
        const auto& source = spelled_entry(table, entry);
        if (x86 && source.x86->encoding)
            table.x86_encodings[entry.mnemonic].push_back({&*source.x86->encoding, &source});
    }
    if (x86) {
        // Reserve shipped spellings, including suffixed operands and parser aliases.
        std::unordered_set<std::string_view> shipped;
        for (const auto& selected : model.selected) shipped.insert(selected.mnemonic);
        for (const auto& entry : entries) {
            if (!entry.shipped) continue;
            for (const auto& alt : entry.x86->alternatives) shipped.insert(alt.mnemonic);
            if (spelled_entry(table, entry).x86->encoding) shipped.insert(entry.mnemonic);
        }
        const auto spelled = [&](const auto& known, std::string_view name) {
            if (known.contains(name) || x86_64::assembler_alias(name)) return true;
            if (name.size() < 2) return false;
            const auto base = name.substr(0, name.size() - 1);
            if (!known.contains(base)) return false;
            if (x86_64::mnemonic_suffix(name.back())) return true;
            return (name.back() == 'x' || name.back() == 'y' || name.back() == 'z') &&
                std::ranges::any_of(table.x86_forms(base), [](const auto& item) {
                    return item.encoding->vector_suffix;
                });
        };
        for (const auto& entry : entries) {
            const auto check = [&](std::string_view name) {
                return !spelled(shipped, name) || fail(entry.position(), "x86 assembler mnemonic '" +
                    std::string(name) + "' already has shipped encodings");
            };
            if (!entry.shipped) {
                for (const auto& alt : entry.x86->alternatives) {
                    if (!check(alt.mnemonic)) return false;
                }
                if ((entry.x86->encoding || entry.is_alias()) && !check(entry.mnemonic)) return false;
            }
            if (entry.encoded && !entry.x86->encoding && !spelled(table.x86_encodings, entry.mnemonic)) {
                const bool cost_only = entry.no_builtin && entry.operands.empty() &&
                    std::ranges::find(model.selected, entry.mnemonic, &SelectedInstruction::mnemonic) !=
                        model.selected.end();
                if (!cost_only) return fail(entry.position("encoding"), "no x86 assembler forms for '" +
                                            entry.mnemonic + "'");
            }
        }
    }
    // Expansion lines emit encoded forms that take their operands.
    for (auto& entry : entries) {
        for (const bool alternative : {false, true}) {
            auto& lines = alternative ? entry.otherwise : entry.expands;
            for (auto& line : lines) {
                const auto found = table.forms.find(line.mnemonic);
                bool matched = false;
                if (found != table.forms.end()) {
                    for (const auto candidate : found->second) {
                        const auto& form = spelled_entry(table, entries[candidate]);
                        if (!form.encoded || form.compressed || !expansion_matches(entry, line, form)) continue;
                        line.entry = entries[candidate].is_alias()
                                         ? entries[candidate].alias_entry
                                         : candidate;
                        matched = true;
                        break;
                    }
                }
                if (!matched) {
                    return fail(entry.position(alternative ? "otherwise" : "expands"),
                                "no " + table.architecture + " instruction '" + line.mnemonic +
                                    "' takes the operands of an expansion line of '" +
                                    entry.name + "'");
                }
            }
        }
    }
    // Forms that the assembler cannot tell apart.
    for (const auto& [mnemonic, indices] : table.forms) {
        for (std::size_t later = 1; later < indices.size(); ++later) {
            const auto& second = entries[indices[later]];
            const auto& second_form = spelled_entry(table, second);
            for (std::size_t earlier = 0; earlier < later; ++earlier) {
                const auto& first_form = spelled_entry(table, entries[indices[earlier]]);
                // An interface can refer to several assembler encodings.
                if (x86 && (!first_form.x86->encoding || !second_form.x86->encoding)) continue;
                const auto types = [](const ModelInstruction& form) {
                    std::vector<std::string> result;
                    for (const auto& operand : form.operands) result.push_back(operand.type_name);
                    return result;
                };
                const auto sorted = [](std::vector<std::string> items) {
                    std::sort(items.begin(), items.end());
                    return items;
                };
                // Forms that differ in their constraints differ by the
                // values of their operands.
                const auto constraints = [&](const ModelInstruction& form) {
                    std::vector<std::string> result;
                    for (const auto& constraint : form.constraints) {
                        result.push_back(constraint.text);
                    }
                    return sorted(result);
                };
                const auto mode = [](const ModelInstruction& form) {
                    return form.compressed ? form.compressed->mode : mips::IsaMode::Standard;
                };
                if (mode(first_form) == mode(second_form) && first_form.thumb_bytes == second_form.thumb_bytes &&
                    (!first_form.compressed || first_form.compressed->size == second_form.compressed->size) &&
                    types(first_form) == types(second_form) &&
                    (!x86 || (first_form.x86->requires_features == second_form.x86->requires_features &&
                              first_form.x86->encoding->flags == second_form.x86->encoding->flags &&
                              first_form.x86->mask == second_form.x86->mask)) &&
                    sorted(first_form.features) == sorted(second_form.features) &&
                    sorted(first_form.excludes) == sorted(second_form.excludes) &&
                    constraints(first_form) == constraints(second_form)) {
                    return fail(second.position(),
                                "instruction '" + second.name + "' duplicates the form of '" +
                                    std::string(mnemonic) + "' that '" +
                                    entries[indices[earlier]].name + "' defines");
                }
            }
        }
    }
    // The instructions that the backend selects are the shipped ones, as it
    // expects them.
    for (const auto& selected : model.selected) {
        const auto found = table.forms.find(selected.mnemonic);
        if (found == table.forms.end() && selected.forms.empty()) {
            return fail(std::string(target.architecture), "missing selected instruction '" +
                        std::string(selected.mnemonic) + "'");
        }
        if (found != table.forms.end()) {
            for (const auto index : found->second) {
                if (!entries[index].shipped) {
                    return fail(entries[index].position(),
                                "instruction '" + entries[index].name +
                                    "' adds a form to '" + std::string(selected.mnemonic) +
                                    "', which the compiler selects with its shipped forms");
                }
            }
        }
        // The forms the compiler expects as operands and effects; forms with
        // the same operands, such as those of different ISA levels, may
        // differ in their effects.
        std::vector<std::pair<std::string, std::string>> expectations;
        for (const auto expected : selected.forms) {
            const auto bar = expected.find('|');
            expectations.emplace_back(
                trim(expected.substr(0, bar)),
                bar == std::string_view::npos ? std::string{} : trim(expected.substr(bar + 1)));
        }
        if (found != table.forms.end()) {
            for (const auto index : found->second) {
                const auto& form = spelled_entry(table, entries[index]);
                // A macro's instructions have the effects.
                if (!form.encoded || form.compressed) continue;
                const auto operands = operand_signature(form);
                const auto effects = effect_signature(form);
                std::string expected_effects;
                bool selected_operands = false;
                bool matched = false;
                for (const auto& [expected_operands, expected] : expectations) {
                    if (expected_operands != operands) continue;
                    selected_operands = true;
                    matched = matched || expected == effects;
                    if (expected_effects.empty()) expected_effects = expected;
                }
                if (selected_operands && !matched) {
                    return fail(entries[index].position(),
                                "instruction '" + entries[index].name + "' has the effects '" +
                                    effects + "'; the compiler selects it with '" +
                                    expected_effects + "'");
                }
            }
        }
        for (const auto& [operands, effects] : expectations) {
            bool present = false;
            if (found != table.forms.end()) {
                for (const auto index : found->second) {
                    const auto& form = spelled_entry(table, entries[index]);
                    if (!form.compressed && operand_signature(form) == operands &&
                        (!form.encoded || effect_signature(form) == effects)) {
                        present = true;
                    }
                }
            }
            if (!present) {
                return fail(entries.empty() ? std::string(target.architecture)
                                            : entries.front().origin,
                            "the compiler selects " + table.architecture + " instruction '" +
                                std::string(selected.mnemonic) + " " + operands +
                                "', which no instruction entry defines");
            }
        }
    }
    // The costs of a mnemonic come from its first form.
    const auto cost_name = [](const ModelInstruction& entry) -> std::string_view {
        if (entry.x86 && !entry.x86->locked_mnemonic.empty()) return entry.x86->locked_mnemonic;
        return entry.mnemonic;
    };
    std::unordered_map<std::string_view, std::size_t> first_form;
    for (std::size_t index = 0; index < entries.size(); ++index) {
        const auto& entry = entries[index];
        if (entry.is_alias() || entry.compressed || entry.assembler_family()) continue;
        const auto [found, inserted] = first_form.emplace(cost_name(entry), index);
        if (!inserted && (entry.latency || entry.issue)) {
            return fail(entry.position(entry.latency ? "latency" : "issue"),
                        "instruction '" + entry.name + "' states costs, which '" + entry.mnemonic +
                            "' takes from its first form '" + entries[found->second].name + "'");
        }
    }
    std::unordered_map<std::string_view, InstructionCostId> costs;
    const auto add_cost = [&](std::string_view mnemonic) {
        const auto& entry = entries[first_form.at(mnemonic)];
        const InstructionCostId id{static_cast<std::uint16_t>(table.costs.size())};
        table.costs.push_back({mnemonic, entry.latency.value_or(1), entry.issue.value_or(1)});
        costs.emplace(mnemonic, id);
    };
    for (const auto& selected : model.selected) add_cost(selected.mnemonic);
    for (const auto& entry : entries) {
        if (entry.is_alias() || entry.compressed || entry.assembler_family() || costs.contains(cost_name(entry))) continue;
        add_cost(cost_name(entry));
    }
    for (const auto name : model.costed_forms) {
        if (costs.contains(name)) continue;
        const InstructionCostId id{static_cast<std::uint16_t>(table.costs.size())};
        table.costs.push_back({name, 0, 1});
        costs.emplace(name, id);
        if (!x86) table.cost_listing.push_back(id);
    }
    if (table.costs.size() > std::numeric_limits<std::uint16_t>::max()) {
        return fail(entries.back().position(), "too many instructions");
    }
    std::unordered_set<std::string_view> listed;
    for (const auto& entry : entries) {
        if (!x86 && !entry.is_alias() && !entry.compressed && listed.insert(entry.mnemonic).second) {
            table.cost_listing.push_back(costs.at(entry.mnemonic));
        }
    }
    // Every encoded form gives a built-in, named after its mnemonic unless
    // `builtin` names it, where its operands and effects allow one.
    for (std::size_t index = 0; index < entries.size(); ++index) {
        auto& entry = entries[index];
        const auto& form = spelled_entry(table, entry);
        entry.unexposed.clear();
        if (form.compressed || form.thumb_bytes || form.assembler_family()) continue;
        if (entry.no_builtin) {
            entry.builtin = builtin_name(entry.mnemonic);
            entry.unexposed = "has no built-in form: its instruction entry gives none";
            continue;
        }
        if (entry.builtin.empty()) entry.builtin = builtin_name(entry.mnemonic);
        if (!form.encoded) {
            entry.unexposed = "is an assembler macro, not a machine instruction";
            continue;
        }
        if (auto reason = builtin_unavailability(target, form); !reason.empty()) {
            entry.unexposed = "has no built-in form: " + reason;
            continue;
        }
        add_builtin_forms(target, entry.builtin, form, costs.at(cost_name(form)), index, table);
    }
    // Forms of one built-in that take the same operands under the same
    // features would be ambiguous.
    std::unordered_map<std::string_view, std::vector<std::size_t>> by_name;
    for (std::size_t index = 0; index < table.builtins.size(); ++index) {
        by_name[table.builtins[index].name].push_back(index);
    }
    const auto same_forms = [x86](const InstructionEntry& a, const InstructionEntry& b) {
        if (a.feature != b.feature || a.required_features != b.required_features ||
            a.forbidden_features != b.forbidden_features ||
            a.operands.size() != b.operands.size() ||
            a.constraints.size() != b.constraints.size()) {
            return false;
        }
        for (std::size_t slot = 0; slot < a.operands.size(); ++slot) {
            const auto& x = a.operands[slot];
            const auto& y = b.operands[slot];
            if (x86 && (x.register_bits != y.register_bits || x.register_storage != y.register_storage ||
                        x.immediate_bits != y.immediate_bits || x.immediate_signed != y.immediate_signed ||
                        x.allow_atomic_memory != y.allow_atomic_memory)) {
                return false;
            }
            if (x.allow_register != y.allow_register || x.allow_immediate != y.allow_immediate ||
                x.allow_memory != y.allow_memory || x.allow_label != y.allow_label ||
                x.register_class != y.register_class || x.value_bits != y.value_bits ||
                x.memory_bits != y.memory_bits || x.immediate_minimum != y.immediate_minimum ||
                x.immediate_maximum != y.immediate_maximum) {
                return false;
            }
        }
        for (std::size_t index = 0; index < a.constraints.size(); ++index) {
            const auto& x = a.constraints[index];
            const auto& y = b.constraints[index];
            if (x.terms != y.terms || x.constant != y.constant ||
                x.comparison != y.comparison || x.bound != y.bound) {
                return false;
            }
        }
        return true;
    };
    // Branch forms that differ only in the register constraints of their
    // encodings, such as Release 6 BEQC with its operands either way round,
    // compare and branch alike: the first stands for them.
    const auto same_branch = [](const InstructionEntry& a, const InstructionEntry& b) {
        return a.control != InstructionControlEffect::None && a.control == b.control &&
               a.branch_condition == b.branch_condition &&
               a.implicit_reads == b.implicit_reads && a.implicit_writes == b.implicit_writes;
    };
    std::vector<bool> redundant(table.builtins.size());
    for (const auto& [name, indices] : by_name) {
        for (std::size_t later = 1; later < indices.size(); ++later) {
            for (std::size_t earlier = 0; earlier < later; ++earlier) {
                const auto& first = table.builtins[indices[earlier]];
                const auto& second = table.builtins[indices[later]];
                if (x86 && entries[table.builtin_entries[indices[earlier]]].shipped !=
                           entries[table.builtin_entries[indices[later]]].shipped) {
                    const auto& entry = entries[table.builtin_entries[indices[later]]];
                    return fail(entry.position("builtin"), "instruction '" + entry.name +
                                "' adds a form to shipped built-in '" + std::string(name) + "'");
                }
                if (redundant[indices[earlier]] || !same_forms(first, second)) continue;
                if (same_branch(first, second)) {
                    redundant[indices[later]] = true;
                    break;
                }
                const auto& entry = entries[table.builtin_entries[indices[later]]];
                return fail(entry.position("builtin"),
                            "instruction '" + entry.name + "' gives '" + std::string(name) +
                                "' a form that another entry gives it");
            }
        }
    }
    std::size_t kept = 0;
    for (std::size_t index = 0; index < table.builtins.size(); ++index) {
        if (redundant[index]) continue;
        if (kept != index) {
            table.builtins[kept] = std::move(table.builtins[index]);
            table.builtin_costs[kept] = table.builtin_costs[index];
            table.builtin_entries[kept] = table.builtin_entries[index];
        }
        ++kept;
    }
    table.builtins.resize(kept);
    table.builtin_costs.resize(kept);
    table.builtin_entries.resize(kept);
    // The names that no form gives, with the reason of their first entry
    // that participates in built-in lookup.
    std::unordered_set<std::string_view> reported;
    for (const auto& entry : entries) {
        if (entry.no_builtin || entry.unexposed.empty() || by_name.contains(entry.builtin) ||
            !reported.insert(entry.builtin).second) {
            continue;
        }
        table.unexposed.push_back({entry.builtin, entry.unexposed});
    }
    for (const auto& intrinsic : target.intrinsic_forms) {
        if (std::none_of(table.builtins.begin(), table.builtins.end(),
                         [&](const InstructionEntry& form) {
                             return form.name == intrinsic.instruction;
                         })) {
            return fail(entries.front().origin,
                        "'" + std::string(intrinsic.intrinsic) + "' needs the built-in '" +
                            std::string(intrinsic.instruction) +
                            "', which no instruction entry gives");
        }
    }
    // The macros' expansions.
    for (const auto& entry : entries) {
        if (entry.macro.empty()) continue;
        const auto* macro = &*std::find_if(model.macros.begin(), model.macros.end(),
                                           [&](const InstructionMacro& item) {
                                               return item.name == entry.macro;
                                           });
        for (const auto use : macro->uses) {
            const auto found = names.find(use);
            if (found == names.end() || !entries[found->second].encoded) {
                return fail(entry.position("macro"),
                            "macro '" + entry.macro + "' needs the encoded instruction '" +
                                std::string(use) + "'");
            }
        }
    }
    return true;
}

} // namespace

std::string ModelInstruction::position(std::string_view property) const {
    for (const auto& [key, at] : property_lines) {
        if (key == property) return origin + ':' + std::to_string(at);
    }
    return origin + ':' + std::to_string(line);
}

std::optional<ModelInstruction> make_instruction(std::string name, unsigned line,
                                                 const std::string& origin,
                                                 const ModelProperties& properties,
                                                 ModelProblem& problem) {
    EntryReader reader(properties, problem);
    if (reader.failed()) return std::nullopt;
    ModelInstruction entry;
    entry.name = std::move(name);
    entry.origin = origin;
    entry.line = line;
    entry.property_lines.reserve(properties.size());
    for (const auto& [property, value] : properties) {
        entry.property_lines.emplace_back(property, value.line);
    }
    const auto architecture = reader.text("architecture");
    if (!architecture) {
        if (!reader.failed()) reader.fail(line, "missing required model property 'architecture'");
        return std::nullopt;
    }
    const auto* target = architecture_target(*architecture);
    if (!target) {
        reader.fail(reader.line("architecture"), "unknown architecture '" + *architecture + "'");
        return std::nullopt;
    }
    if (!target->instruction_model) {
        reader.fail(reader.line("architecture"),
                    "architecture '" + *architecture + "' takes no instruction entries; its "
                    "instruction table is built into the compiler");
        return std::nullopt;
    }
    entry.architecture = *architecture;
    const auto mode = reader.text("isa_mode");
    if (mode && *architecture == "arm" && *mode == "thumb") {
        entry.thumb_bytes = 4;
        for (const auto property : InstructionProperties{"extend", "gp64", "delay_slot_size", "alias", "macro"}) {
            if (reader.find(property))
                reader.fail(reader.line(property), "property unavailable on Thumb forms");
        }
    } else if (mode) {
        using namespace mips;
        if (*architecture != "mips" || (*mode != "mips16" && *mode != "micromips")) {
            reader.fail(reader.line("isa_mode"), *architecture == "arm" ? "expected ARM ISA mode 'thumb'" :
                        "'isa_mode' must be 'mips16' or 'micromips' on a MIPS instruction");
            return std::nullopt;
        }
        entry.compressed.emplace();
        auto& form = *entry.compressed;
        form.mode = *mode == "mips16" ? IsaMode::Mips16 : IsaMode::MicroMips;
        form.extended = reader.boolean("extend");
        form.wide = reader.boolean("gp64");
        if (const auto slot = reader.text("delay_slot_size")) {
            using compressed::Slot;
            if (*slot == "short") form.slot = Slot::Short;
            else if (*slot == "long") form.slot = Slot::Long;
            else if (*slot == "either") form.slot = Slot::Either;
            else reader.fail(reader.line("delay_slot_size"), "expected 'short', 'long', or 'either'");
        }
        for (const auto property : InstructionProperties{
                 "macro", "expands", "otherwise", "operation", "latency", "issue", "delay_slot", "alias"}) {
            if (reader.find(property))
                reader.fail(reader.line(property), "'" + std::string(property.name()) +
                                                     "' is unavailable on compressed MIPS forms");
        }
    } else {
        for (const auto property : InstructionProperties{"extend", "gp64", "delay_slot_size"}) {
            if (reader.find(property))
                reader.fail(reader.line(property), "'" + std::string(property.name()) + "' requires 'isa_mode'");
        }
    }
    if (reader.failed()) return std::nullopt;
    if (entry.architecture == "x86-64") {
        entry.x86.emplace();
        for (const auto property : InstructionProperties{
                 "condition", "delay_slot", "likely", "hazards", "undefines", "hazard_uses", "hazard_writes",
                 "distinct", "constraints", "macro", "expands", "otherwise"}) {
            if (reader.find(property)) {
                reader.fail(reader.line(property), "'" + std::string(property.name()) +
                                                    "' is unavailable for x86-64 instruction entries");
                return std::nullopt;
            }
        }
    } else {
        for (const auto property : InstructionProperties{
                 "requires", "lock", "stack_delta", "x87_stack_delta", "x87_stack_reset",
                 "mask", "zeroing", "broadcast", "broadcast_count", "rounding"}) {
            if (reader.find(property)) {
                reader.fail(reader.line(property), "'" + std::string(property.name()) +
                                                    "' is only for x86-64 instruction entries");
                return std::nullopt;
            }
        }
    }
    if (reader.find("forms")) {
        if (!entry.x86) {
            reader.fail(reader.line("forms"), "'forms' requires the x86-64 architecture");
            return std::nullopt;
        }
        for (const auto& [property, value] : properties) {
            if (property != "architecture" && property != "forms") {
                reader.fail(value.line, "an x86 assembler family does not take '" + property + "'");
                return std::nullopt;
            }
        }
        const auto& rows = reader.list("forms");
        if (rows.empty()) reader.fail(reader.line("forms"), "'forms' needs at least one encoding");
        if (reader.failed()) return std::nullopt;
        auto& alternatives = entry.x86->alternatives;
        alternatives.reserve(rows.size());
        for (const auto& row : rows) {
            if (const auto error = x86_64::model_alternative(*target, row, alternatives.emplace_back())) {
                reader.fail(reader.line("forms"), "'" + row + "': " + *error);
                return std::nullopt;
            }
        }
        return entry;
    }
    const auto* mnemonic = reader.text("mnemonic");
    entry.mnemonic = mnemonic ? *mnemonic : entry.name;
    if (entry.mnemonic.empty() ||
        !std::all_of(entry.mnemonic.begin(), entry.mnemonic.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_';
        })) {
        reader.fail(reader.find("mnemonic") ? reader.line("mnemonic") : line,
                    "instruction mnemonic '" + entry.mnemonic +
                        "' must consist of lower-case letters, digits, '.', and '_'");
        return std::nullopt;
    }
    if (const auto alias = reader.text("alias")) {
        for (const auto& [property, value] : properties) {
            if (property != "architecture" && property != "mnemonic" && property != "alias") {
                reader.fail(value.line, "an alias takes only 'architecture' and 'mnemonic', not '" +
                                            property + "'");
                return std::nullopt;
            }
        }
        entry.alias = *alias;
        return entry;
    }
    InstructionMaker maker(reader, *target, entry);
    if (entry.x86 ? !maker.x86_operands() : !maker.operands()) return std::nullopt;
    const auto& model = *target->instruction_model;
    const bool expansion = reader.find("expands") || reader.find("otherwise");
    if (const auto macro = reader.text("macro")) {
        const auto found = std::find_if(model.macros.begin(), model.macros.end(),
                                        [&](const InstructionMacro& item) { return item.name == *macro; });
        if (found == model.macros.end()) {
            reader.fail(reader.line("macro"), "unknown " + *architecture + " macro '" + *macro + "'");
            return std::nullopt;
        }
        if (entry.operands.size() != found->operands.size() ||
            !std::equal(found->operands.begin(), found->operands.end(), entry.operands.begin(),
                        [](OperandKind kind, const ModelOperand& operand) {
                            return operand.type.kind == kind && !operand.name.empty();
                        })) {
            reader.fail(reader.line("operands"), "the operands do not suit macro '" + *macro + "'");
            return std::nullopt;
        }
        entry.macro = *macro;
    } else if (reader.failed()) {
        return std::nullopt;
    }
    if (expansion) {
        if (!entry.macro.empty()) {
            reader.fail(reader.find("expands") ? reader.line("expands") : reader.line("otherwise"),
                        "an instruction is a macro or an expansion, not both");
            return std::nullopt;
        }
        if (!maker.expansions("expands", entry.expands) ||
            !maker.expansions("otherwise", entry.otherwise)) {
            return std::nullopt;
        }
        const auto uses_scratch = std::any_of(
            entry.otherwise.begin(), entry.otherwise.end(), [&](const ModelExpansion& item) {
                return std::any_of(item.operands.begin(), item.operands.end(),
                                   [&](const ModelExpansion::Operand& operand) {
                                       return operand.kind == ModelExpansion::Operand::Kind::Register &&
                                              operand.register_name == model.macro_register;
                                   });
            });
        const auto expressions = std::count_if(
            entry.operands.begin(), entry.operands.end(),
            [](const ModelOperand& operand) { return operand.type.kind == OperandKind::Expression; });
        if (!entry.otherwise.empty() && (!uses_scratch || expressions != 1)) {
            reader.fail(reader.line("otherwise"),
                        "'otherwise' loads the one 'imm' operand into $" +
                            std::string(model.macro_register) + ", which it must use");
            return std::nullopt;
        }
    }
    const bool encoded = entry.macro.empty() && !expansion;
    if (!encoded) {
        for (const auto property : InstructionProperties{
                 "encoding", "reads", "writes", "keeps", "distinct", "hazards", "control", "condition",
                 "delay_slot", "likely", "privileged", "volatile", "undefines", "hazard_uses", "hazard_writes",
                 "builtin", "constraints", "operation"}) {
            if (reader.find(property)) {
                reader.fail(reader.line(property),
                            "a macro has no '" + std::string(property.name()) +
                                "'; the instructions it expands to have their own");
                return std::nullopt;
            }
        }
    } else {
        if (!reader.find("encoding")) {
            reader.fail(line, "missing required model property 'encoding'");
            return std::nullopt;
        }
        if (entry.x86 ? !maker.x86_encoding() : !maker.encoding()) return std::nullopt;
        if (entry.compressed && !maker.check_compressed_encoding()) return std::nullopt;
        for (const auto& operand : entry.operands) {
            if (!entry.x86 && operand.type.kind == OperandKind::Expression) {
                reader.fail(reader.line("operands"),
                            "operand '" + operand.name + "' of type '" + operand.type_name +
                                "' is only for macros");
                return std::nullopt;
            }
        }
    }
    if (!maker.features("features", entry.features) || !maker.features("excludes", entry.excludes) ||
        !maker.effects("reads", entry.reads) || !maker.effects("writes", entry.writes) ||
        !maker.keeps() || !maker.undefines() || !maker.distinct()) {
        return std::nullopt;
    }
    for (const auto& hazard : reader.list("hazards")) {
        if (std::find(model.hazard_classes.begin(), model.hazard_classes.end(), hazard) ==
            model.hazard_classes.end()) {
            reader.fail(reader.line("hazards"),
                        "unknown " + *architecture + " hazard class '" + hazard + "'");
            return std::nullopt;
        }
        entry.hazards.push_back(hazard);
    }
    if (const auto control = reader.text("control")) {
        if (*control == "jump") entry.control = InstructionControlEffect::UnconditionalBranch;
        else if (*control == "branch") entry.control = InstructionControlEffect::ConditionalBranch;
        else if (*control == "exit") entry.control = InstructionControlEffect::RawReturn;
        else if (*control == "trap") entry.control = InstructionControlEffect::Trap;
        else {
            reader.fail(reader.line("control"),
                        "control must be 'jump', 'branch', 'exit', or 'trap'");
            return std::nullopt;
        }
    }
    if (const auto condition = reader.text("condition")) {
        const auto found = std::find_if(std::begin(branch_conditions), std::end(branch_conditions),
                                        [&](const auto& item) { return item.first == *condition; });
        if (found == std::end(branch_conditions) ||
            entry.control != InstructionControlEffect::ConditionalBranch) {
            reader.fail(reader.line("condition"),
                        "condition must be 'equal', 'not-equal', 'less-than-zero', "
                        "'greater-equal-zero', 'less-equal-zero', 'greater-than-zero', "
                        "'less-than', 'greater-equal', 'less-than-unsigned', or "
                        "'greater-equal-unsigned', 'fcc-true', 'fcc-false', "
                        "'fpr-bit-zero', 'fpr-bit-nonzero', 'overflow', or 'no-overflow', "
                        "on a 'branch'");
            return std::nullopt;
        }
        // A comparison with zero takes one register, an ordering of two
        // registers two, and an equality either.
        const auto registers = std::count_if(
            entry.operands.begin(), entry.operands.end(), [](const ModelOperand& operand) {
                return !operand.name.empty() && operand.type.kind == OperandKind::Register;
            });
        using Condition = InstructionBranchCondition;
        const auto fcc = found->second == Condition::FccTrue ||
                         found->second == Condition::FccFalse;
        const auto fpr = found->second == Condition::FprBitZero ||
                         found->second == Condition::FprBitNonzero;
        const auto gpr_bit = found->second == Condition::GprBitZero ||
                             found->second == Condition::GprBitNonzero;
        const auto floating = std::ranges::count_if(entry.operands, [](const ModelOperand& op) {
            return op.type.register_class == "floating";
        });
        const auto compared = fcc ? registers == 0 && entry.reads.size() == 1 &&
                                        entry.reads.front().kind == ModelEffect::Kind::Resource
                            : fpr ? registers == 1 && floating == 1
                            : gpr_bit ? registers == 1 && floating == 0 &&
                                std::ranges::count_if(entry.operands, [](const ModelOperand& op) {
                                    return op.type.kind == OperandKind::Immediate;
                                }) == 1
                            : found->second == Condition::Overflow ||
                              found->second == Condition::NoOverflow
                                ? registers == 2 && floating == 0
                            : found->second == Condition::Equal ||
                                      found->second == Condition::NotEqual
                                  ? registers == 1 || registers == 2
                              : found->second == Condition::LessThan ||
                                      found->second == Condition::GreaterEqual ||
                                      found->second == Condition::LessThanUnsigned ||
                                      found->second == Condition::GreaterEqualUnsigned
                                  ? registers == 2
                                  : registers == 1;
        if (!compared) {
            reader.fail(reader.line("condition"),
                        "condition '" + *condition + "' does not compare the form's " +
                            std::to_string(registers) + " register operands");
            return std::nullopt;
        }
        entry.branch_condition = found->second;
    }
    entry.delay_slot = reader.boolean("delay_slot");
    entry.likely = reader.boolean("likely");
    entry.privileged = reader.boolean("privileged");
    entry.volatile_effect = reader.boolean("volatile");
    if (entry.delay_slot && entry.control == InstructionControlEffect::None) {
        reader.fail(reader.line("delay_slot"), "a delay slot follows only a control transfer");
    }
    if (entry.likely && entry.control != InstructionControlEffect::ConditionalBranch) {
        reader.fail(reader.line("likely"), "only a 'branch' can be likely");
    }
    if (reader.failed() || !maker.hazard_facts() || !maker.constraints()) return std::nullopt;
    using Encoding = OperandType::Encoding;
    using Register = mips::compressed::Register;
    for (unsigned index = 0; index < entry.operands.size(); ++index) {
        const auto& type = entry.operands[index].type;
        if (entry.compressed ? entry.compressed->operands[index].reg != Register::TiedGpr
                             : type.encoding != Encoding::Tied) continue;
        const bool tied = std::ranges::any_of(entry.constraints, [&](const ModelConstraint& relation) {
            if (relation.comparison != ModelConstraint::Comparison::Equal ||
                relation.constant != relation.bound || relation.terms.size() != 2) return false;
            const auto& a = relation.terms[0];
            const auto& b = relation.terms[1];
            if (a.negative == b.negative || (a.operand != index && b.operand != index)) return false;
            const auto other = a.operand == index ? b.operand : a.operand;
            if (entry.compressed) {
                const auto reg = entry.compressed->operands[other].reg;
                return reg == Register::Gpr || reg == Register::Nonzero;
            }
            const auto& source = entry.operands[other].type;
            return source.kind == OperandKind::Register && source.encoding == Encoding::Field &&
                   source.register_class == type.register_class;
        });
        if (!tied) {
            reader.fail(reader.line("operands"), "a tied GPR needs an equality constraint with a GPR");
            return std::nullopt;
        }
    }
    if (const auto operation = reader.text("operation")) {
        const auto found = std::ranges::find(instruction_operations, *operation,
                                            &std::pair<std::string_view, InstructionOperation>::first);
        if (found == std::end(instruction_operations)) {
            reader.fail(reader.line("operation"), "unknown instruction operation '" + *operation + "'");
            return std::nullopt;
        }
        const auto reg = [](const ModelOperand& operand) {
            return operand.type.kind == OperandKind::Register &&
                operand.type.register_class == "integer" && !operand.name.empty() &&
                !operand.default_operand && !operand.default_value;
        };
        const auto ro = [&](unsigned index) {
            return operand_role(entry, index, entry.operands.size());
        };
        if (target->architecture != "mips" || entry.control != InstructionControlEffect::None ||
            entry.volatile_effect || entry.privileged || !entry.hazard_uses.empty() ||
            !entry.hazard_writes.empty() || !entry.hazards.empty() ||
            entry.operands.size() != 3 || !reg(entry.operands[0]) || !reg(entry.operands[1]) ||
            (!reg(entry.operands[2]) && entry.operands[2].type.kind != OperandKind::Immediate) ||
            entry.operands[2].default_value || entry.operands[2].default_operand ||
            entry.operands[2].name.empty() ||
            ro(0) != InstructionOperandRole::Output ||
            ro(1) != InstructionOperandRole::Input || ro(2) != InstructionOperandRole::Input ||
            entry.writes.size() != 1 || !names_operand(entry.reads, 1) ||
            (reg(entry.operands[2]) && !names_operand(entry.reads, 2)) ||
            std::ranges::any_of(entry.reads, [](const ModelEffect& effect) {
                return effect.kind != ModelEffect::Kind::Operand;
            })) {
            reader.fail(reader.line("operation"),
                        "an operation requires one integer register output and two inputs, "
                        "with an optional immediate in the last operand and no other effects");
            return std::nullopt;
        }
        for (const auto& operand : std::span(entry.operands).subspan(1)) {
            if (reg(operand) && !std::ranges::equal(operand.type.widths, entry.operands[0].type.widths,
                    {}, &OperandWidth::bits, &OperandWidth::bits)) {
                reader.fail(reader.line("operation"), "operation register operands must have the same widths");
                return std::nullopt;
            }
        }
        entry.operation = found->second;
    }
    entry.latency = reader.integer("latency", 0, 65535);
    entry.issue = reader.integer("issue", 1, 65535);
    if (const auto* property = reader.find("builtin");
        property && property->value.kind == ModelValue::Kind::Boolean) {
        if (property->value.boolean) {
            reader.fail(property->line, "model property 'builtin' must be text or false");
            return std::nullopt;
        }
        entry.no_builtin = true;
    } else if (const auto builtin = reader.text("builtin")) {
        if (!identifier(*builtin)) {
            reader.fail(reader.line("builtin"), "invalid built-in name '" + *builtin + "'");
            return std::nullopt;
        }
        if (const auto reason = builtin_unavailability(*target, entry); !reason.empty()) {
            reader.fail(reader.line("builtin"),
                        "instruction '" + entry.name + "' cannot be a built-in: " + reason);
            return std::nullopt;
        }
        entry.builtin = "$::_" + *builtin;
    }
    if (reader.failed()) return std::nullopt;
    return entry;
}

const InstructionTable* ModelRegistry::instruction_table(std::string_view architecture) const {
    for (const auto& table : instruction_tables_) {
        if (table.architecture == architecture) return &table;
    }
    return nullptr;
}

std::span<const InstructionCostEntry> ModelRegistry::instruction_costs(
    const TargetInfo& target) const {
    if (const auto* table = instruction_table(target.architecture)) return table->costs;
    return target.instruction_costs;
}

bool ModelRegistry::complete_instructions(
    Diagnostics& diagnostics, std::optional<std::string_view> architecture) {
    if (instructions_pending_) {
        for (auto& table : instruction_tables_) {
            if (!complete_table(*architecture_target(table.architecture), table, diagnostics)) {
                return false;
            }
        }
        instructions_pending_ = false;
    }
    // A target whose table comes from models needs one.
    for (const auto* target : all_targets()) {
        if ((!architecture || target->architecture == *architecture) &&
            target->instruction_model && !instruction_table(target->architecture)) {
            diagnostics.command_error("no model gives architecture '" +
                                      std::string(target->architecture) + "' instructions");
            return false;
        }
    }
    // The instructions that cpu entries describe, by name.
    std::unordered_map<std::string_view, std::unordered_map<std::string_view, InstructionCostId>>
        indices;
    const auto resolve_blocks = [&](CpuEntry& cpu) {
        auto& index = indices[cpu.architecture];
        if (index.empty()) {
            const auto costs = instruction_costs(*architecture_target(cpu.architecture));
            for (std::size_t position = 0; position < costs.size(); ++position) {
                index.emplace(costs[position].name,
                              InstructionCostId{static_cast<std::uint16_t>(position)});
            }
        }
        const auto origin = cpu.source.substr(0, cpu.source.rfind(':'));
        for (auto& block : cpu.instructions) {
            const auto found = index.find(block.name);
            if (found == index.end()) {
                diagnostics.file_error(origin + ':' + std::to_string(block.line),
                                       "unknown " + cpu.architecture + " instruction '" +
                                           block.name + "'");
                return false;
            }
            block.instruction = found->second;
        }
        return true;
    };
    for (auto& active : cpus_) {
        for (auto* cpu = &active; cpu; cpu = cpu->previous.get()) {
            if (!resolve_blocks(*cpu)) return false;
        }
    }
    return true;
}

void ModelRegistry::install_instruction_tables() {
    instruction_tables_installed_ = !instruction_tables_.empty();
    for (auto& table : instruction_tables_) {
        const TargetInfo* first = nullptr;
        for (const auto* target : all_targets()) {
            if (target->architecture != table.architecture) continue;
            // The targets that take models' tables are not const objects.
            auto& installed = const_cast<TargetInfo&>(*target);
            // Prepared forms are complete. Transfer their nested vectors
            // once, even when two targets share the architecture (MIPS).
            if (!table.prepared) installed.instructions = table.builtins;
            else if (first) installed.instructions = first->instructions;
            else {
                installed.instructions = std::move(table.builtins);
                first = target;
            }
            installed.instruction_costs = table.costs;
            installed.form_instructions = table.builtin_costs;
            installed.cost_listing = table.cost_listing;
            installed.unexposed_instructions = table.unexposed;
        }
    }
}

} // namespace cross
