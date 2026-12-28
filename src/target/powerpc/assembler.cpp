// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/assembler.hpp"

#include "assembler/assembler.hpp"
#include "model/model.hpp"
#include "target/powerpc/elf.hpp"
#include "target/powerpc/instructions.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace cross::powerpc {
namespace {

using assembler::Assembler;
using assembler::Cursor;
using assembler::ExpressionId;
using assembler::FixupKind;
using assembler::Statement;
namespace elf = assembler::elf;

// ---------------------------------------------------------------------------
// Registers and condition bits

std::string lower(std::string_view text) {
    std::string result(text);
    for (auto& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return result;
}

std::optional<unsigned> decimal(std::string_view text) {
    unsigned value{};
    const auto* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != end) return std::nullopt;
    return value;
}

// The number of a register of `bank` ("r", "f", or "cr"), spelled as a
// number or by name with an optional percent sign.
std::optional<unsigned> register_operand(std::string_view text, std::string_view bank) {
    auto name = lower(text);
    if (name.starts_with('%')) name.erase(0, 1);
    if (name == "sp" && bank == "r") return 1;
    std::string_view digits = name;
    if (digits.starts_with(bank)) digits.remove_prefix(bank.size());
    const auto number = decimal(digits);
    return number && *number < (bank == "cr" ? 8U : 32U) ? number : std::nullopt;
}

// A bit of the condition register: sums and products of numbers, condition
// fields, which stand for their number, and lt, gt, eq, so, and un, which
// stand for a bit within a field, as in `4*cr1+eq`.
std::optional<unsigned> condition_bit(std::string_view text) {
    std::uint64_t sum = 0, product = 1;
    std::size_t at = 0;
    for (;;) {
        while (at < text.size() && text[at] == ' ') ++at;
        const auto begin = at;
        while (at < text.size() && text[at] != '+' && text[at] != '*' && text[at] != ' ') ++at;
        const auto factor = lower(text.substr(begin, at - begin));
        while (at < text.size() && text[at] == ' ') ++at;
        std::optional<unsigned> value = decimal(factor);
        if (!value && (factor.starts_with("cr") || factor.starts_with("%cr"))) value = register_operand(factor, "cr");
        for (const auto& [name, bit] : {std::pair{"lt", 0U}, {"gt", 1U}, {"eq", 2U}, {"so", 3U}, {"un", 3U}})
            if (factor == name) value = bit;
        if (!value) return std::nullopt;
        product *= *value;
        if (product > 31) return std::nullopt;
        if (at < text.size() && text[at] == '*') { ++at; continue; }
        sum += product;
        product = 1;
        if (at == text.size()) return sum < 32 ? std::optional{static_cast<unsigned>(sum)} : std::nullopt;
        if (text[at++] != '+') return std::nullopt;
    }
}

// ---------------------------------------------------------------------------
// Relocation operators and fields

// The operators after '@', numbered as expression specifiers.
enum class Operator : std::uint8_t {
    None, L, H, Ha, Sda21, SdaRel, Tls, TpRel, TpLo, TpHi, TpHa, GotTpRel, DtpRel,
    Got, GotLo, GotHi, GotHa, Plt, Local, Rel, RelLo, RelHi, RelHa,
};
constexpr std::pair<std::string_view, Operator> operators[]{
    {"l", Operator::L}, {"h", Operator::H}, {"ha", Operator::Ha}, {"sda21", Operator::Sda21}, {"sdarel", Operator::SdaRel},
    {"tls", Operator::Tls}, {"tprel", Operator::TpRel}, {"got", Operator::Got}, {"dtprel", Operator::DtpRel},
    {"plt", Operator::Plt}, {"local", Operator::Local}};

std::optional<Operator> find_operator(std::string_view name) {
    const auto spelling = lower(name);
    for (const auto& [text, op] : operators)
        if (text == spelling) return op;
    return std::nullopt;
}

// Fields that a fixup fills. Halves are the second halfword of the
// instruction; the hinted branches also set the bit that reverses the
// processor's static prediction, which depends on the branch's direction.
enum class Field : std::uint8_t {
    Signed, SignedHigh, Unsigned, Word, Branch26, Branch16, Branch16Taken, Branch16NotTaken, Absolute26, Absolute16,
};

constexpr FixupKind fixup_kind(Operator op, Field field) {
    return {static_cast<std::uint16_t>(FixupKind::target_base + static_cast<unsigned>(op) * 16U +
                                       static_cast<unsigned>(field))};
}
constexpr std::pair<Operator, Field> decode(FixupKind kind) {
    const auto value = kind.value - FixupKind::target_base;
    return {static_cast<Operator>(value / 16), static_cast<Field>(value % 16)};
}
constexpr bool half(Field field) { return field <= Field::Unsigned; }
constexpr bool relative(Field field) { return field >= Field::Branch26 && field <= Field::Branch16NotTaken; }

// The halfword that an operator takes of a value.
constexpr std::int64_t part(Operator op, std::int64_t value) {
    if (op == Operator::L) return value & 0xffff;
    if (op == Operator::H) return (value >> 16) & 0xffff;
    if (op == Operator::Ha) return ((value + 0x8000) >> 16) & 0xffff;
    return value;
}

// ---------------------------------------------------------------------------
// Operands

struct Item {
    std::size_t begin{};
    std::size_t end{};
};

bool blank(char c) { return c == ' ' || c == '\t'; }

// The items between the commas outside parentheses and quotes.
std::vector<Item> split_items(std::string_view text, std::size_t begin) {
    std::vector<Item> result;
    std::size_t start = begin;
    int depth = 0;
    bool quoted = false, any = false;
    const auto add = [&](std::size_t to) {
        auto from = start;
        while (from < to && blank(text[from])) ++from;
        while (to > from && blank(text[to - 1])) --to;
        result.push_back({from, to});
    };
    for (auto index = begin; index < text.size(); ++index) {
        const char c = text[index];
        any |= !blank(c);
        if (c == '"') quoted = !quoted;
        else if (quoted) continue;
        else if (c == '(') ++depth;
        else if (c == ')') --depth;
        else if (c == ',' && depth == 0) {
            add(index);
            start = index + 1;
        }
    }
    if (any) add(text.size());
    return result;
}

struct PendingFixup {
    FixupKind kind{};
    ExpressionId expression{};
    SourceLocation location;
};

// An operand's field value: a register's number, an immediate, or a target
// in words, for memory with its base; and a value that a fixup adds.
struct OperandValue {
    std::int64_t value{};
    std::int64_t base{};
    std::optional<PendingFixup> fixup;
    SourceLocation location;
};

// A form of a mnemonic: the entry as spelled, the entry that encodes it, and
// whether the CPU has it.
struct Form {
    const ModelInstruction* entry{};
    bool available{};
};

OperandTypeId type_id(const ModelOperand& operand) { return static_cast<OperandTypeId>(operand.type.id); }

// The outcome of parsing operands for a form: they parsed; their text has a
// shape that the form does not take; it has a value that does not fit; or a
// syntax error, which was reported, ends the statement.
enum class Outcome : std::uint8_t { Parsed, Mismatch, Misfit, Abort };

// ---------------------------------------------------------------------------
// Mnemonics that rules build

// A conditional branch: what BO holds, the bit within a condition field that
// it tests or none, and the instruction it extends.
struct ConditionalBranch {
    unsigned option{};
    std::optional<unsigned> bit;
    // The first operand names the condition bit instead of a field.
    bool names_bit{};
    std::string entry;
    bool to_register{};
};

std::optional<ConditionalBranch> conditional_branch(std::string_view name) {
    struct Stem { std::string_view text; unsigned option; int bit; };
    // The longest stems first. A bit of -1 names no condition, -2 an
    // operand.
    static constexpr Stem stems[]{
        {"dnzt", 8, -2}, {"dnzf", 0, -2}, {"dnz", 16, -1}, {"dzt", 10, -2}, {"dzf", 2, -2}, {"dz", 18, -1},
        {"lt", 12, 0}, {"gt", 12, 1}, {"eq", 12, 2}, {"so", 12, 3}, {"un", 12, 3}, {"ge", 4, 0}, {"nl", 4, 0},
        {"le", 4, 1}, {"ng", 4, 1}, {"ne", 4, 2}, {"ns", 4, 3}, {"nu", 4, 3}, {"t", 12, -2}, {"f", 4, -2}};
    if (!name.starts_with('b')) return std::nullopt;
    name.remove_prefix(1);
    for (const auto& stem : stems) {
        if (!name.starts_with(stem.text)) continue;
        const auto rest = name.substr(stem.text.size());
        for (const auto& [suffix, entry] :
             {std::pair{"", "bc"}, {"l", "bcl"}, {"a", "bca"}, {"la", "bcla"}, {"lr", "bclr"}, {"lrl", "bclrl"},
              {"ctr", "bcctr"}, {"ctrl", "bcctrl"}}) {
            if (rest != suffix) continue;
            // BCCTR cannot also decrement the register it reads.
            if (rest.starts_with("ctr") && stem.option != 12 && stem.option != 4) return std::nullopt;
            return ConditionalBranch{stem.option, stem.bit >= 0 ? std::optional{static_cast<unsigned>(stem.bit)} : std::nullopt,
                                     stem.bit == -2, entry, rest.starts_with("lr") || rest.starts_with("ctr")};
        }
    }
    return std::nullopt;
}

// A conditional trap, such as twlti: the condition and the instruction.
std::optional<std::pair<unsigned, std::string>> conditional_trap(std::string_view name) {
    if (!name.starts_with("tw")) return std::nullopt;
    name.remove_prefix(2);
    const bool immediate = name.ends_with('i');
    if (immediate) name.remove_suffix(1);
    for (const auto& [text, condition] :
         {std::pair{"lt", 16U}, {"le", 20U}, {"eq", 4U}, {"ge", 12U}, {"gt", 8U}, {"nl", 12U}, {"ne", 24U}, {"ng", 20U},
          {"llt", 2U}, {"lle", 6U}, {"lge", 5U}, {"lgt", 1U}, {"lnl", 5U}, {"lng", 6U}, {"u", 31U}})
        if (name == text) return std::pair{condition, std::string(immediate ? "twi" : "tw")};
    return std::nullopt;
}

class PowerPcTarget final : public assembler::Target {
public:
    explicit PowerPcTarget(const Subtarget& subtarget) : subtarget_(subtarget) {}

    [[nodiscard]] assembler::ObjectInfo object() const override { return {false, true, em_ppc, true}; }
    [[nodiscard]] std::uint32_t elf_flags() const override { return 0; }
    [[nodiscard]] assembler::FrameFacts frame_facts() const override {
        // The CFA is r1 at entry, and the return address is in LR.
        assembler::FrameFacts facts;
        facts.code_alignment = 4;
        facts.data_alignment = -4;
        facts.return_address = 65;
        facts.initial_instructions = {0x0c, 1, 0};
        facts.eh_pointer_encoding = 0x1b; // pcrel sdata4
        return facts;
    }
    unsigned line_instruction_size() const override { return 4; }
    [[nodiscard]] unsigned word_size() const override { return 2; }
    [[nodiscard]] std::optional<unsigned> dwarf_register(std::string_view name) const override {
        auto text = lower(name);
        if (text.starts_with('%')) text.erase(0, 1);
        if (text == "lr") return 65;
        if (text == "ctr") return 66;
        if (text == "xer") return 76;
        if (text.starts_with("cr")) {
            const auto number = register_operand(text, "cr");
            return number ? std::optional{68 + *number} : std::nullopt;
        }
        if (text.starts_with('f')) {
            const auto number = register_operand(text, "f");
            return number ? std::optional{32 + *number} : std::nullopt;
        }
        return register_operand(text, "r");
    }
    [[nodiscard]] assembler::FixupInfo fixup_info(FixupKind kind) const override {
        const auto [op, field] = decode(kind);
        assembler::FixupInfo info{half(field) ? 2U : 4U, relative(field)};
        if (half(field) && op <= Operator::Ha)
            info.difference = fixup_kind(static_cast<Operator>(static_cast<unsigned>(Operator::Rel) +
                                                              static_cast<unsigned>(op)), field);
        return info;
    }
    [[nodiscard]] std::optional<std::uint8_t> specifier(std::string_view name) const override {
        const auto op = find_operator(name);
        return op ? std::optional{static_cast<std::uint8_t>(*op)} : std::nullopt;
    }
    [[nodiscard]] std::uint32_t section_type(std::string_view name, std::uint32_t type) const override {
        return name == ".sbss" || name.starts_with(".sbss.") || name == ".sbss2" || name.starts_with(".sbss2.")
            ? elf::sht_nobits : type;
    }
    [[nodiscard]] std::uint64_t section_flags(std::string_view name, std::uint64_t flags) const override {
        if (flags != 0) return flags;
        const auto is = [&](std::string_view base) {
            return name.starts_with(base) && (name.size() == base.size() || name[base.size()] == '.');
        };
        if (is(".sdata") || is(".sbss")) return elf::shf_alloc | elf::shf_write;
        if (is(".sdata2") || is(".sbss2")) return elf::shf_alloc;
        return flags;
    }
    void code_padding(std::span<std::uint8_t> bytes, std::uint8_t) const override {
        const auto zeros = bytes.size() % 4;
        std::ranges::fill(bytes, std::uint8_t{0});
        for (auto at = zeros; at < bytes.size(); at += 4) bytes[at] = 0x60; // ori 0,0,0
    }

    void instruction(Assembler& as, Statement& statement) override;
    bool directive(Assembler& as, Statement& statement) override;
    void finish(Assembler& as) override {
        for (std::uint32_t index = 0; index < as.sections().size(); ++index) {
            auto& section = as.section({index});
            if ((section.flags & elf::shf_execinstr) != 0) section.alignment = std::max<std::uint64_t>(section.alignment, 4);
        }
    }
    bool apply_fixup(Assembler& as, const assembler::Fixup& fixup, std::int64_t value, std::span<std::uint8_t> bytes,
                     bool relocated) const override;
    std::optional<assembler::RelocationChoice> relocation(
        Assembler& as, const assembler::Fixup& fixup, const assembler::Value& value, const assembler::Symbol& symbol,
        const assembler::Section* symbol_section) const override;

private:
    // Without `report`, parsing only probes a form.
    Outcome parse_operands(Assembler& as, const Cursor& cursor, const std::vector<Item>& items,
                           const ModelInstruction& entry, std::vector<OperandValue>& values, std::size_t first,
                           bool report);
    Outcome parse_operand(Assembler& as, const Cursor& cursor, Item item, const ModelInstruction& entry,
                          std::size_t index, OperandValue& value, bool report);
    Outcome parse_value(Assembler& as, const Cursor& cursor, Item item, OperandValue& value, std::int64_t low,
                        std::int64_t high, Field field, bool report);
    Outcome parse_target(Assembler& as, const Cursor& cursor, Item item, OperandValue& value, Field field, bool report);
    void emit(Assembler& as, const ModelInstruction& entry, const std::vector<OperandValue>& values);

    void load_forms(const std::string& spelling) const {
        if (forms_.contains(spelling)) return;
        const auto& table = *model_registry().instruction_table(subtarget_.target().architecture);
        const auto has = [&](std::string_view feature) {
            if (machine_ != Machine::Default) {
                if (feature == "hard-float") return true;
                if (feature == "fp-graphics") return machine_ != Machine::Ppc;
                if (feature == "paired") return machine_ == Machine::Gekko;
            }
            return subtarget_.has_feature(feature);
        };
        const auto group = table.forms.find(spelling);
        if (group == table.forms.end()) return;
        const auto& [mnemonic, indices] = *group;
        auto& forms = forms_[std::string(mnemonic)];
        for (const auto index : indices) {
            const auto& spelled = table.entry(index);
            const auto& entry = table.entry(spelled.is_alias() ? spelled.alias_entry : index);
            forms.push_back({&entry, (entry.features.empty() || std::ranges::any_of(entry.features, has)) &&
                                         std::ranges::none_of(entry.excludes, has)});
        }
    }

    const ModelInstruction& entry(const std::string& name) const {
        load_forms(name);
        return *forms_.at(name).front().entry;
    }

    const Subtarget& subtarget_;
    // The assembler accepts the GNU machine names used by the compiler.
    enum class Machine { Default, Ppc, Ppc750, Gekko };
    Machine machine_ = Machine::Default;
    std::vector<Machine> machines_;
    mutable std::unordered_map<std::string, std::vector<Form>> forms_;
    // How far the last parse got before its text did not suit the form.
    std::size_t failure_{};
};

// The operator that the expression parser took from a symbol.
Operator specifier_of(const Assembler& as, ExpressionId id) {
    using Kind = assembler::Expression::Kind;
    const auto& expression = as.expression(id);
    if (expression.kind == Kind::Symbol) return static_cast<Operator>(expression.specifier);
    if (expression.kind != Kind::Unary && expression.kind != Kind::Binary) return Operator::None;
    const auto left = specifier_of(as, expression.left);
    return left != Operator::None || expression.kind == Kind::Unary ? left : specifier_of(as, expression.right);
}

// An integer or a relocatable value with an optional operator after it.
Outcome PowerPcTarget::parse_value(Assembler& as, const Cursor& cursor, Item item, OperandValue& value,
                                   std::int64_t low, std::int64_t high, Field field, bool report) {
    auto at = cursor;
    at.set_position(item.begin);
    const auto expression = as.parse_expression(at);
    if (!expression) return Outcome::Abort;
    at.skip_space();
    // An operator applies to the whole expression, also as in `symbol@l+4`.
    auto op = specifier_of(as, *expression);
    while (at.position() < item.end && at.text()[at.position()] == '@') {
        at.set_position(at.position() + 1);
        const auto spelling = at.location();
        const auto name = at.identifier();
        const auto found = name ? find_operator(*name) : std::nullopt;
        if (!found) {
            as.error(spelling, "unknown relocation operator '@" + std::string(name.value_or("")) + "'");
            return Outcome::Abort;
        }
        if (op == Operator::None) op = *found;
        else if (op == Operator::TpRel && *found == Operator::L) op = Operator::TpLo;
        else if (op == Operator::TpRel && *found == Operator::H) op = Operator::TpHi;
        else if (op == Operator::TpRel && *found == Operator::Ha) op = Operator::TpHa;
        else if (op == Operator::Got && *found == Operator::L) op = Operator::GotLo;
        else if (op == Operator::Got && *found == Operator::H) op = Operator::GotHi;
        else if (op == Operator::Got && *found == Operator::Ha) op = Operator::GotHa;
        else if (op == Operator::Got && *found == Operator::TpRel) op = Operator::GotTpRel;
        else {
            as.error(spelling, "invalid combination of relocation operators");
            return Outcome::Abort;
        }
        at.skip_space();
    }
    if (at.position() < item.end) {
        as.error(at.location(), "unexpected text in an operand");
        return Outcome::Abort;
    }
    if (op == Operator::Tls) {
        as.error(value.location, "@tls belongs on the thread pointer operand of add");
        return Outcome::Abort;
    }
    if (const auto known = as.absolute_now(*expression)) {
        if (op >= Operator::TpRel) {
            as.error(value.location, "relocation operator needs a symbol");
            return Outcome::Abort;
        }
        if (op == Operator::Sda21 || op == Operator::SdaRel) {
            as.error(value.location, "a small-data operator needs a symbol");
            return Outcome::Abort;
        }
        auto number = part(op, *known);
        // A signed field takes the operators' halves as they are.
        if (op != Operator::None && low < 0 && number > high) number -= 0x10000;
        if (number < low || number > high) {
            if (report)
                as.error(value.location, "immediate " + std::to_string(number) + " is out of range [" + std::to_string(low) +
                                             ", " + std::to_string(high) + "]");
            return Outcome::Misfit;
        }
        value.value = number;
        return Outcome::Parsed;
    }
    value.fixup = PendingFixup{fixup_kind(op, op == Operator::Sda21 ? Field::Word : field), *expression, value.location};
    return Outcome::Parsed;
}

Outcome PowerPcTarget::parse_target(Assembler& as, const Cursor& cursor, Item item, OperandValue& value, Field field,
                                    bool report) {
    auto at = cursor;
    at.set_position(item.begin);
    const auto expression = as.parse_expression(at);
    if (!expression) return Outcome::Abort;
    at.skip_space();
    if (at.position() < item.end) {
        as.error(at.location(), "unexpected text in a branch target");
        return Outcome::Abort;
    }
    const auto known = as.constant_now(*expression);
    if (known && field != Field::Branch16Taken && field != Field::Branch16NotTaken) {
        const auto limit = std::int64_t{1} << (field == Field::Branch26 || field == Field::Absolute26 ? 25 : 15);
        if (*known % 4 != 0 || *known < -limit || *known >= limit) {
            if (report) as.error(value.location, "branch target " + std::to_string(*known) + " does not fit the instruction");
            return Outcome::Misfit;
        }
        value.value = *known / 4;
        return Outcome::Parsed;
    }
    value.fixup = PendingFixup{fixup_kind(Operator::None, field), *expression, value.location};
    return Outcome::Parsed;
}

Outcome PowerPcTarget::parse_operand(Assembler& as, const Cursor& cursor, Item item, const ModelInstruction& entry,
                                     std::size_t index, OperandValue& value, bool report) {
    using Id = OperandTypeId;
    const auto& operand = entry.operands[index];
    const auto text = cursor.text().substr(item.begin, item.end - item.begin);
    auto at = cursor;
    at.set_position(item.begin);
    value = {};
    value.location = at.location();
    const auto mismatch = [&](std::string_view expected) {
        failure_ = item.begin;
        if (report) as.error(value.location, "'" + entry.mnemonic + "' needs " + std::string(expected) + " as operand " +
                                                 std::to_string(index + 1));
        return Outcome::Mismatch;
    };
    const auto reg = [&](std::string_view bank, std::string_view expected) {
        const auto number = register_operand(text, bank);
        if (!number) return mismatch(expected);
        value.value = *number;
        return Outcome::Parsed;
    };
    const auto& type = operand.type;
    switch (type_id(operand)) {
    case Id::Gpr:
        if (entry.mnemonic == "add" && index == 2 && lower(text).ends_with("@tls")) {
            const auto expression = as.parse_expression(at);
            if (!expression) return Outcome::Abort;
            if (at.position() != item.end || specifier_of(as, *expression) != Operator::Tls)
                return mismatch("a thread-local symbol with @tls");
            value.value = 2;
            value.fixup = PendingFixup{fixup_kind(Operator::Tls, Field::Word), *expression, value.location};
            return Outcome::Parsed;
        }
        [[fallthrough]];
    case Id::Base: return reg("r", "a general register");
    case Id::Fpr:
    case Id::Paired: return reg("f", "a floating-point register");
    case Id::ConditionField: return reg("cr", "a condition register field");
    case Id::ConditionBit: {
        const auto bit = condition_bit(text);
        if (!bit) return mismatch("a condition register bit");
        value.value = *bit;
        return Outcome::Parsed;
    }
    case Id::Immediate:
    case Id::ByteCount:
    case Id::Signed16:
    case Id::SignedHigh16:
    case Id::Unsigned16: {
        // A named register is no number.
        if (text.starts_with('%')) return mismatch("an immediate");
        const bool high = type_id(operand) == Id::SignedHigh16;
        const auto field = type_id(operand) == Id::Unsigned16 ? Field::Unsigned : high ? Field::SignedHigh : Field::Signed;
        const auto outcome = parse_value(as, cursor, item, value, high ? -32768 : type.minimum, type.maximum, field, report);
        if (high) value.value &= 0xffff;
        if (value.fixup && type.relocated_bits == 0) {
            as.error(value.location, "operand " + std::to_string(index + 1) + " of '" + entry.mnemonic +
                                         "' needs a value that is known now");
            return Outcome::Abort;
        }
        return outcome;
    }
    case Id::Memory16:
    case Id::Memory16Update:
    case Id::Memory12:
    case Id::Memory12Update: {
        if (!text.ends_with(')')) return mismatch("a memory operand 'offset(base)'");
        auto open = text.size() - 1;
        for (int depth = 0;; --open) {
            depth += text[open] == ')' ? 1 : text[open] == '(' ? -1 : 0;
            if (depth == 0 || open == 0) break;
        }
        auto base = text.substr(open + 1, text.size() - open - 2);
        while (!base.empty() && blank(base.front())) base.remove_prefix(1);
        while (!base.empty() && blank(base.back())) base.remove_suffix(1);
        const auto number = register_operand(base, "r");
        if (text[open] != '(' || !number) return mismatch("a memory operand 'offset(base)'");
        const bool update = type_id(operand) == Id::Memory16Update || type_id(operand) == Id::Memory12Update;
        if (update && *number == 0) {
            if (report) as.error(value.location, "'" + entry.mnemonic + "' cannot update r0");
            return Outcome::Misfit;
        }
        value.base = *number;
        auto end = item.begin + open;
        while (end > item.begin && blank(cursor.text()[end - 1])) --end;
        if (end == item.begin) return mismatch("a memory operand 'offset(base)'");
        const auto outcome = parse_value(as, cursor, {item.begin, end}, value, type.offset_minimum, type.offset_maximum,
                                         Field::Signed, report);
        if (value.fixup && type.relocated_bits == 0) {
            as.error(value.location, "the offset of '" + entry.mnemonic + "' needs a value that is known now");
            return Outcome::Abort;
        }
        return outcome;
    }
    case Id::Branch26: return parse_target(as, cursor, item, value, Field::Branch26, report);
    case Id::Branch16: return parse_target(as, cursor, item, value, Field::Branch16, report);
    case Id::Absolute26: return parse_target(as, cursor, item, value, Field::Absolute26, report);
    case Id::Absolute16: return parse_target(as, cursor, item, value, Field::Absolute16, report);
    }
    return mismatch("another operand");
}

Outcome PowerPcTarget::parse_operands(Assembler& as, const Cursor& cursor, const std::vector<Item>& items,
                                      const ModelInstruction& entry, std::vector<OperandValue>& values,
                                      std::size_t first, bool report) {
    values.resize(entry.operands.size());
    const auto needed = static_cast<std::size_t>(std::count_if(
        entry.operands.begin() + static_cast<std::ptrdiff_t>(first), entry.operands.end(),
        [](const ModelOperand& operand) { return !operand.default_value && !operand.default_operand; }));
    if (items.size() < needed || items.size() > entry.operands.size() - first) {
        failure_ = 0;
        if (report)
            as.error(cursor.location(), "'" + entry.mnemonic + "' takes " + std::to_string(entry.operands.size() - first) +
                                            (entry.operands.size() - first == 1 ? " operand" : " operands"));
        return Outcome::Mismatch;
    }
    for (std::size_t index = first; index < entry.operands.size(); ++index) {
        const auto& operand = entry.operands[index];
        if (index - first >= items.size()) {
            values[index] = operand.default_operand ? values[*operand.default_operand] : OperandValue{};
            if (operand.default_value) values[index].value = *operand.default_value;
            continue;
        }
        const auto outcome = parse_operand(as, cursor, items[index - first], entry, index, values[index], report);
        if (outcome != Outcome::Parsed) return outcome;
    }
    return Outcome::Parsed;
}

void PowerPcTarget::emit(Assembler& as, const ModelInstruction& entry, const std::vector<OperandValue>& values) {
    for (const auto& constraint : entry.constraints) {
        std::int64_t sum = constraint.constant;
        for (const auto& term : constraint.terms) sum += term.negative ? -values[term.operand].value : values[term.operand].value;
        if (!constraint.holds(sum)) {
            as.error(values[constraint.terms.back().operand].location,
                     "the operands of '" + entry.mnemonic + "' must satisfy " + constraint.text);
            return;
        }
    }
    // A displacement operand carries its base separately from its value.
    if (values.size() == 2 && type_id(entry.operands[0]) == OperandTypeId::Gpr &&
        type_id(entry.operands[1]) == OperandTypeId::Memory16Update && values[0].value == values[1].base &&
        std::ranges::any_of(entry.writes, [](const ModelEffect& effect) {
            return effect.kind == ModelEffect::Kind::Operand && effect.operand == 0;
        })) {
        as.error(values[1].location, "'" + entry.mnemonic + "' cannot load into its update register");
        return;
    }
    // LMW ends at r31. LSWI loads one register per four bytes, wrapping
    // around to r0 and including the last partial register.
    if ((entry.mnemonic == "lmw" && values.size() == 2 && values[1].base >= values[0].value) ||
        (entry.mnemonic == "lswi" && values.size() == 3 &&
         (values[1].value - values[0].value + 32) % 32 < (values[2].value + 3) / 4)) {
        as.error(values[1].location, "'" + entry.mnemonic + "' loads its base register");
        return;
    }
    if (entry.mnemonic.starts_with("bc") && values.size() >= 2 &&
        type_id(entry.operands[1]) == OperandTypeId::ConditionBit) {
        const auto option = values[0].value;
        // An ignored test leaves its sense bit reserved. An unconditional
        // branch also leaves the prediction bit reserved.
        if (option > 20 || (option & 6) == 6) {
            as.error(values[0].location, "invalid branch option for '" + entry.mnemonic + "'");
            return;
        }
        if (entry.mnemonic.starts_with("bcctr") && !(option & 4)) {
            as.error(values[0].location, "'" + entry.mnemonic + "' cannot decrement the count register");
            return;
        }
    }
    auto word = static_cast<std::uint32_t>(entry.fixed_bits);
    std::optional<PendingFixup> fixup;
    for (const auto& field : entry.fields) {
        std::int64_t value = field.register_number ? *field.register_number : field.constant;
        for (const auto& term : field.terms) {
            const auto& operand = values[term.operand];
            if (operand.fixup && term.part != 1) fixup = operand.fixup;
            const auto number = term.part == 1 ? operand.base : operand.value;
            value += term.negative ? -number : number;
        }
        const auto mask = field.width >= 32 ? ~0U : (1U << field.width) - 1U;
        word |= (static_cast<std::uint32_t>(static_cast<std::uint64_t>(value) >> field.low) & mask) << field.shift;
    }
    auto& section = as.section(as.current_section());
    section.alignment = std::max<std::uint64_t>(section.alignment, 4);
    as.begin_instruction();
    if (fixup && half(decode(fixup->kind).second)) {
        as.emit_integer(word >> 16, 2);
        as.add_fixup(fixup->kind, fixup->expression, fixup->location);
        as.emit_integer(word & 0xffffU, 2);
        return;
    }
    if (fixup) as.add_fixup(fixup->kind, fixup->expression, fixup->location);
    as.emit_integer(word, 4);
}

void PowerPcTarget::instruction(Assembler& as, Statement& statement) {
    auto name = lower(statement.name);
    auto cursor = statement.operands;
    // The likely direction of a branch follows its name without a space.
    char hint = 0;
    if (const auto rest = cursor.rest(); name.starts_with('b') && (rest.starts_with('+') || rest.starts_with('-')) &&
        !blank(cursor.text()[cursor.position() - 1])) {
        hint = rest.front();
        cursor.set_position(cursor.position() + 1);
    }
    const auto items = split_items(cursor.text(), cursor.position());
    std::vector<OperandValue> values;
    load_forms(name);
    const auto found = forms_.find(name);
    if (found == forms_.end() || (hint && conditional_branch(name))) {
        if (const auto branch = conditional_branch(name)) {
            const auto& form = entry(branch->entry);
            const std::size_t targets = branch->to_register ? 0 : 1;
            const std::size_t condition = items.size() > targets ? 1 : 0;
            if (items.size() != targets + condition || (branch->names_bit && !condition) ||
                (!branch->bit && !branch->names_bit && condition)) {
                as.error(statement.location, "'" + name + "' takes " + (branch->names_bit ? "a condition bit" :
                    branch->bit ? "an optional condition field" : targets ? "a target" : "no operands") +
                    ((branch->names_bit || branch->bit) && targets ? " and a target" : ""));
                return;
            }
            values.resize(form.operands.size());
            values[0].value = branch->option;
            if (condition) {
                const auto text = cursor.text().substr(items[0].begin, items[0].end - items[0].begin);
                const auto number = branch->names_bit ? condition_bit(text) : register_operand(text, "cr");
                auto at = cursor;
                at.set_position(items[0].begin);
                if (!number) {
                    as.error(at.location(), branch->names_bit ? "expected a condition register bit"
                                                              : "expected a condition register field");
                    return;
                }
                values[1].value = branch->names_bit ? *number : 4 * *number + *branch->bit;
            } else {
                values[1].value = branch->bit.value_or(0);
            }
            if (targets) {
                auto at = cursor;
                at.set_position(items.back().begin);
                values[2].location = at.location();
                const bool absolute = branch->entry.ends_with('a');
                const auto field = absolute ? Field::Absolute16 : hint == '+' ? Field::Branch16Taken
                    : hint == '-' ? Field::Branch16NotTaken : Field::Branch16;
                if (parse_target(as, cursor, items.back(), values[2], field, true) != Outcome::Parsed) return;
            }
            // A set low bit reverses the processor's own prediction, which is
            // not taken for branches to registers and forward ones. A target
            // that layout finds behind the branch changes the bit again.
            if (hint == '+') values[0].value |= 1;
            emit(as, form, values);
            return;
        }
        if (const auto trap = conditional_trap(name)) {
            const auto& form = entry(trap->second);
            values.resize(form.operands.size());
            if (parse_operands(as, cursor, items, form, values, 1, true) != Outcome::Parsed) return;
            values[0].value = trap->first;
            emit(as, form, values);
            return;
        }
        as.error(statement.location, "unknown instruction '" + std::string(statement.name) + "'");
        return;
    }
    if (hint) {
        as.error(cursor.location(), "only a conditional branch takes a prediction");
        return;
    }
    // The first form that the CPU has and that takes the operands; else the
    // first whose shape fits reports the value that does not, and else the
    // one that takes the most text reports what it expects next.
    const ModelInstruction *misfit = nullptr, *closest = nullptr;
    bool unavailable = false;
    std::size_t reached = 0;
    for (const auto& form : found->second) {
        const auto outcome = parse_operands(as, cursor, items, *form.entry, values, 0, false);
        if (outcome == Outcome::Abort) return;
        if (outcome == Outcome::Parsed) {
            const bool fits = std::ranges::all_of(form.entry->constraints, [&](const auto& constraint) {
                std::int64_t sum = constraint.constant;
                for (const auto& term : constraint.terms)
                    sum += term.negative ? -values[term.operand].value : values[term.operand].value;
                return constraint.holds(sum);
            });
            if (form.available && (fits || &form == &found->second.back())) {
                emit(as, *form.entry, values);
                return;
            }
            unavailable |= !form.available;
        } else if (form.available && outcome == Outcome::Misfit) {
            if (!misfit) misfit = form.entry;
        } else if (form.available && (!closest || failure_ > reached)) {
            closest = form.entry;
            reached = failure_;
        }
    }
    const auto* reporter = misfit ? misfit : unavailable ? nullptr : closest;
    if (!reporter) {
        std::string features;
        for (const auto& feature : found->second.front().entry->features) features += (features.empty() ? "" : " or ") + feature;
        as.error(statement.location, "instruction '" + name + "' needs a CPU with " + features);
        return;
    }
    (void)parse_operands(as, cursor, items, *reporter, values, 0, true);
}

bool PowerPcTarget::directive(Assembler& as, Statement& statement) {
    if (statement.name != ".machine") return false;
    auto& at = statement.operands;
    at.skip_space();
    auto name = lower(at.rest());
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.pop_back();
    if (name == "push") machines_.push_back(machine_);
    else if (name == "pop") {
        if (machines_.empty()) as.error(statement.location, ".machine pop without push");
        else {
            machine_ = machines_.back();
            machines_.pop_back();
        }
    } else if (name == "gekko" || name == "750cl") machine_ = Machine::Gekko;
    else if (name == "750") machine_ = Machine::Ppc750;
    else if (name == "ppc") machine_ = Machine::Ppc;
    forms_.clear();
    return true;
}

bool PowerPcTarget::apply_fixup(Assembler& as, const assembler::Fixup& fixup, std::int64_t value,
                                std::span<std::uint8_t> bytes, bool relocated) const {
    if (fixup.kind.value < FixupKind::target_base) {
        as.write_integer(bytes, relocated ? 0 : static_cast<std::uint64_t>(value));
        return true;
    }
    const auto [op, field] = decode(fixup.kind);
    const auto fail = [&](std::string message) {
        as.error(fixup.location, message);
        return false;
    };
    auto word = as.read_integer(bytes);
    switch (field) {
    case Field::Signed:
    case Field::SignedHigh:
    case Field::Unsigned: {
        if (relocated) return true;
        const auto number = part(op, value);
        const auto low = field == Field::Unsigned ? 0 : -32768;
        const auto high = op != Operator::None || field != Field::Signed ? 65535 : 32767;
        if (number < low || number > high)
            return fail("immediate " + std::to_string(number) + " is out of range [" + std::to_string(low) + ", " +
                        std::to_string(high) + "]");
        as.write_integer(bytes, static_cast<std::uint64_t>(number) & 0xffff);
        return true;
    }
    case Field::Word: return relocated || fail("a small-data operator needs a symbol");
    case Field::Branch26:
    case Field::Absolute26:
    case Field::Branch16:
    case Field::Absolute16:
    case Field::Branch16Taken:
    case Field::Branch16NotTaken: {
        const bool wide = field == Field::Branch26 || field == Field::Absolute26;
        if (value < 0 && (field == Field::Branch16Taken || field == Field::Branch16NotTaken)) word ^= 1U << 21;
        if (!relocated) {
            const auto limit = std::int64_t{1} << (wide ? 25 : 15);
            if ((value & 3) != 0) return fail("the target of a branch is not word aligned");
            if (value < -limit || value >= limit) return fail("the branch target is out of range");
            word |= static_cast<std::uint64_t>(value) & (wide ? 0x03fffffcU : 0xfffcU);
        }
        as.write_integer(bytes, word);
        return true;
    }
    }
    return true;
}

std::optional<assembler::RelocationChoice> PowerPcTarget::relocation(
    Assembler& as, const assembler::Fixup& fixup, const assembler::Value& value, const assembler::Symbol&,
    const assembler::Section*) const {
    using namespace assembler::fixup;
    const auto choice = [](std::uint32_t type) { return assembler::RelocationChoice{type}; };
    switch (fixup.kind.value) {
    case data2.value: case data4.value: {
        const bool word = fixup.kind == data4;
        const auto op = static_cast<Operator>(value.specifier);
        if (op == Operator::TpRel || (word && op == Operator::DtpRel)) {
            if (value.add) as.symbol(*value.add).type = elf::stt_tls;
            const auto type = !word ? r_ppc_tprel16 : op == Operator::TpRel ? r_ppc_tprel32 : r_ppc_dtprel32;
            return assembler::RelocationChoice{type, true};
        }
        if (op != Operator::None) {
            as.error(fixup.location, "invalid PowerPC relocation operator for this data field");
            return std::nullopt;
        }
        return choice(word ? r_ppc_addr32 : r_ppc_addr16);
    }
    case data2_pc.value: return choice(r_ppc_rel16);
    case data4_pc.value: return choice(r_ppc_rel32);
    default: break;
    }
    if (fixup.kind.value < FixupKind::target_base) {
        as.error(fixup.location, "PowerPC has no relocation for this data field");
        return std::nullopt;
    }
    auto [op, field] = decode(fixup.kind);
    if (op == Operator::None) op = static_cast<Operator>(value.specifier);
    if (op == Operator::Plt && field == Field::Branch26) return assembler::RelocationChoice{r_ppc_pltrel24, true};
    if (op == Operator::Local && field == Field::Branch26) return assembler::RelocationChoice{r_ppc_local24pc, true};
    if (op == Operator::Plt || op == Operator::Local || op == Operator::DtpRel ||
        (op >= Operator::Tls && (op == Operator::Tls ? field != Field::Word : !half(field)))) {
        as.error(fixup.location, "invalid PowerPC relocation operator for this operand");
        return std::nullopt;
    }
    if (op >= Operator::Tls && op <= Operator::GotTpRel && value.add) as.symbol(*value.add).type = elf::stt_tls;
    switch (field) {
    case Field::Branch26: return choice(r_ppc_rel24);
    case Field::Branch16:
    case Field::Branch16Taken:
    case Field::Branch16NotTaken: return choice(r_ppc_rel14);
    case Field::Absolute26: return choice(r_ppc_addr24);
    case Field::Absolute16: return choice(r_ppc_addr14);
    default: break;
    }
    switch (op) {
    case Operator::None: return choice(r_ppc_addr16);
    case Operator::L: return choice(r_ppc_addr16_lo);
    case Operator::H: return choice(r_ppc_addr16_hi);
    case Operator::Ha: return choice(r_ppc_addr16_ha);
    case Operator::Tls: return assembler::RelocationChoice{r_ppc_tls, true};
    case Operator::TpRel: return assembler::RelocationChoice{r_ppc_tprel16, true};
    case Operator::TpLo: return assembler::RelocationChoice{r_ppc_tprel16_lo, true};
    case Operator::TpHi: return assembler::RelocationChoice{r_ppc_tprel16_hi, true};
    case Operator::TpHa: return assembler::RelocationChoice{r_ppc_tprel16_ha, true};
    case Operator::GotTpRel: return assembler::RelocationChoice{r_ppc_got_tprel16, true};
    case Operator::Got: return assembler::RelocationChoice{r_ppc_got16, true};
    case Operator::GotLo: return assembler::RelocationChoice{r_ppc_got16_lo, true};
    case Operator::GotHi: return assembler::RelocationChoice{r_ppc_got16_hi, true};
    case Operator::GotHa: return assembler::RelocationChoice{r_ppc_got16_ha, true};
    case Operator::Rel: return choice(r_ppc_rel16);
    case Operator::RelLo: return choice(r_ppc_rel16_lo);
    case Operator::RelHi: return choice(r_ppc_rel16_hi);
    case Operator::RelHa: return choice(r_ppc_rel16_ha);
    case Operator::Plt: case Operator::Local: case Operator::DtpRel: break;
    case Operator::SdaRel: return assembler::RelocationChoice{r_ppc_sdarel16, true};
    case Operator::Sda21: return choice(r_ppc_emb_sda21);
    }
    return std::nullopt;
}

} // namespace

std::optional<std::vector<std::uint8_t>> assemble(const std::vector<const SourceFile*>& sources,
                                                  const Subtarget& subtarget, const assembler::Options& options,
                                                  SourceManager& manager, Diagnostics& diagnostics) {
    PowerPcTarget target(subtarget);
    return assembler::assemble(sources, target, options, manager, diagnostics);
}

} // namespace cross::powerpc
