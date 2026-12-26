// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/assembler.hpp"

#include "assembler/assembler.hpp"
#include "model/model.hpp"
#include "target/arm/attributes.hpp"
#include "target/arm/instructions.hpp"
#include "target/subtarget.hpp"

#include <bit>
#include <cctype>
#include <charconv>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>

namespace cross::arm {
namespace {

using assembler::Assembler;
using assembler::Cursor;
using assembler::ExpressionId;
using assembler::FixupKind;
using assembler::Statement;
namespace elf = assembler::elf;

std::string lower(std::string_view text) {
    std::string result(text);
    for (char& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return result;
}

std::string token(Cursor& at) {
    return lower(at.identifier().value_or(""));
}

std::optional<unsigned> reg(Cursor& at, char bank = 'r') {
    const auto name = token(at);
    if (bank == 'r') {
        static constexpr std::string_view aliases[] = {"a1", "a2", "a3", "a4", "v1", "v2", "v3", "v4",
                                                       "v5", "sb", "sl", "fp", "ip", "sp", "lr", "pc"};
        for (unsigned i = 0; i < 16; ++i)
            if (name == aliases[i]) return i;
        if (name == "v6") return 9;
        if (name == "v7") return 10;
        if (name == "v8") return 11;
    }
    return name.starts_with(bank) ? register_number(name) : std::nullopt;
}

bool starts_register(Cursor at) {
    return reg(at).has_value();
}

std::optional<unsigned> modified(std::uint32_t value) {
    for (unsigned r = 0; r < 16; ++r) {
        const auto byte = std::rotl(value, static_cast<int>(2 * r));
        if (byte < 256) return (r << 8) | byte;
    }
    return {};
}

std::optional<unsigned> number(Assembler& as, Cursor& at, unsigned maximum) {
    at.consume("#");
    auto expression = as.parse_expression(at);
    if (!expression) return {};
    auto n = as.absolute_now(*expression);
    if (!n || *n < 0 || *n > maximum) return {};
    return static_cast<unsigned>(*n);
}

// Encode bits 11:4 of a shifted-register operand.
std::optional<unsigned> shift(Assembler& as, Cursor& at, bool immediate_only) {
    const auto name = token(at);
    if (name == "rrx") return 6;
    unsigned kind;
    if (name == "lsl" || name == "asl")
        kind = 0;
    else if (name == "lsr")
        kind = 1;
    else if (name == "asr")
        kind = 2;
    else if (name == "ror")
        kind = 3;
    else
        return {};
    if (!immediate_only && starts_register(at)) return (*reg(at) << 4) | (kind << 1) | 1;
    auto n = number(as, at, kind == 1 || kind == 2 ? 32 : 31);
    if (!n || !*n) return n;
    return ((*n & 31) << 3) | (kind << 1);
}

std::optional<unsigned> registers(Cursor& at, char bank) {
    if (!at.consume("{")) return {};
    unsigned mask = 0, first = 32, next = 0;
    do {
        auto lo = reg(at, bank);
        if (!lo) return {};
        auto hi = at.consume("-") ? reg(at, bank) : lo;
        if (!hi || *hi < *lo) return {};
        if (first == 32)
            first = *lo;
        else if (bank != 'r' && *lo != next)
            return {};
        next = *hi + 1;
        for (unsigned i = *lo; i <= *hi; ++i) {
            if (mask & (1U << i)) return {};
            mask |= 1U << i;
        }
    } while (at.consume(","));
    if (!at.consume("}")) return {};
    if (bank == 'r') return mask | (at.consume("^") ? 65536 : 0);
    return (first << 8) | ((next - first) * (bank == 's' ? 1 : 2));
}

enum class Field : std::uint16_t {
    Branch = FixupKind::target_base,
    Link,
    Blx,
    Low,
    High,
    LowPc,
    HighPc,
    Literal,
    ExtraLiteral,
    VfpLiteral,
    Adr,
    Got,
    GotPrel,
    Target1,
    Target2,
    Prel31,
};

constexpr FixupKind kind(Field field) {
    return {static_cast<std::uint16_t>(field)};
}

struct Value {
    unsigned value{}, base{};
};

struct Pending {
    Field field;
    ExpressionId expression;
};

struct Operands {
    Assembler& as;
    Cursor at;
    std::string_view mnemonic;
    unsigned condition;
    std::vector<Value> values;
    std::optional<Pending> pending;
    std::optional<ExpressionId> literal;

    bool address(Operand id, Value& v);
    bool operand(Operand id, unsigned maximum, Value& v);
    bool parse(const ModelInstruction& form);
    std::uint32_t encode(const ModelInstruction& form) const;
};

bool Operands::address(Operand id, Value& v) {
    using enum Operand;
    const bool extra = id == Extra;
    const bool scaled = id == FloatingAddress || id == CoprocessorAddress;
    const bool hint = mnemonic == "pld" || mnemonic == "pldw" || mnemonic == "pli";
    const bool unprivileged = mnemonic.ends_with('t') && !scaled;
    if (id == Multiple) {
        auto rn = reg(at);
        if (!rn || *rn == 15 || (mnemonic.starts_with("srs") && *rn != 13)) return false;
        v.base = *rn;
        v.value = at.consume("!");
        return !mnemonic.starts_with('v') || !mnemonic.ends_with("db") || v.value;
    }
    if (!at.consume("[")) {
        if (id == Base || unprivileged || id == CoprocessorAddress) return false;
        const bool pool = at.consume("=");
        if (pool && mnemonic != "ldr") return false;
        const auto expr = as.parse_expression(at);
        if (!expr) return false;
        if (pool) literal = expr;
        pending = Pending{scaled ? Field::VfpLiteral : extra ? Field::ExtraLiteral : Field::Literal, *expr};
        v.base = 15;
        v.value = extra ? 0xa00 : scaled ? 0 : hint && mnemonic == "pli" ? 0 : 0x4000;
        return true;
    }
    auto rn = reg(at);
    if (!rn) return false;
    v.base = *rn;
    bool closed = at.consume("]");
    if (id == Base) {
        if (mnemonic.starts_with("strex") && values.size() > 1 && values[1].value == *rn) return false;
        if (!closed && at.consume(",")) {
            if (number(as, at, 0) != 0) return false;
            closed = at.consume("]");
        }
        return closed && *rn != 15;
    }
    bool post = closed && at.consume(",");
    if (post && id == CoprocessorAddress && at.consume("{")) {
        auto option = number(as, at, 255);
        if (!option || !at.consume("}")) return false;
        v.value = 0x200 | *option; // Unindexed coprocessor option, P=W=0, U=1.
        return true;
    }
    unsigned positive = 1, indexed = 0;
    unsigned offset = 0;
    if (post || !closed) {
        if (!post && !at.consume(",")) return false;
        Cursor index = at;
        const bool minus = index.consume("-");
        if (!minus) index.consume("+");
        if (auto rm = reg(index)) {
            if (scaled || *rm == 15) return false;
            at = index;
            indexed = true;
            positive = !minus;
            offset = *rm;
            if (!extra && at.consume(",")) {
                auto sh = shift(as, at, true);
                if (!sh) return false;
                offset |= *sh << 4;
            }
        } else {
            at.consume("#");
            const bool negative = at.peek() == '-';
            const auto expr = as.parse_expression(at);
            if (!expr) return false;
            auto n = as.absolute_now(*expr);
            const int limit = scaled ? 1020 : extra ? 255 : 4095;
            if (!n || *n < -limit || *n > limit || (scaled && (*n & 3))) return false;
            positive = *n > 0 || (*n == 0 && !negative);
            offset = static_cast<unsigned>(positive ? *n : -*n) / (scaled ? 4 : 1);
        }
        if (!post && !at.consume("]")) return false;
    }
    const bool update = at.consume("!");
    if ((post && update) || ((post || update) && (*rn == 15 || hint || id == FloatingAddress))) return false;
    if (unprivileged && !post) return false;
    const unsigned w = update || unprivileged || (post && id == CoprocessorAddress);
    const unsigned p = !post && mnemonic != "pli";
    if (scaled) v.value = offset | (positive << 8);
    if (id == CoprocessorAddress) v.value = offset | (p << 10) | (positive << 9) | (w << 8);
    if (extra) v.value = offset | (p << 11) | (positive << 10) | ((indexed ^ 1U) << 9) | (w << 8);
    if (id == Address) v.value = offset | (indexed << 15) | (p << 14) | (positive << 13) | (w << 12);
    return true;
}

bool Operands::operand(Operand id, unsigned maximum, Value& v) {
    using enum Operand;
    const auto take = [&](std::optional<unsigned> n) {
        if (!n || *n > maximum) return false;
        v.value = *n;
        return true;
    };
    switch (id) {
    case Condition:
    case Unconditional:
    case Always:
        if (id != Condition && condition != 14) return false;
        return take(id == Unconditional ? 15 : condition);
    case Core:
    case Pair:
    case SinglePair:
    case Single:
    case Double: {
        const char bank = id == Double ? 'd' : id == Single || id == SinglePair ? 's' : 'r';
        if (mnemonic == "vmrs" || mnemonic == "mrc" || mnemonic == "mrc2") {
            Cursor probe = at;
            if (token(probe) == "apsr_nzcv") {
                at = probe;
                return take(15);
            }
        }
        if (!take(reg(at, bank))) return false;
        if (id == Pair || id == SinglePair) {
            if (id == Pair && ((v.value & 1) || v.value >= 14)) return false;
            auto second = at;
            if (!second.consume(",")) return false;
            if (id == Pair && second.peek() == '[') return true;
            if (reg(second, bank) != v.value + 1) return false;
            at = second;
        }
        return true;
    }
    case Address:
    case Extra:
    case FloatingAddress:
    case Base:
    case Multiple:
    case CoprocessorAddress:
        return address(id, v);
    case List:
    case Singles:
    case Doubles:
        return take(registers(at, id == List ? 'r' : id == Singles ? 's' : 'd'));
    case Modified: {
        if (starts_register(at)) return false;
        at.consume("#");
        auto expr = as.parse_expression(at);
        if (!expr) return false;
        auto n = as.absolute_now(*expr);
        if (!n || *n < INT32_MIN || *n > UINT32_MAX) return false;
        auto value = static_cast<std::uint32_t>(*n);
        if (!at.consume(",")) return take(modified(value));
        auto r = number(as, at, 30);
        return value < 256 && r && !(*r & 1) && take(value | (*r << 7));
    }
    case Shift:
    case Saturate:
    case Rotation:
    case Asr:
    case Lsl: {
        auto sh = shift(as, at, id != Shift);
        if (!sh) return false;
        if (id == Shift) return take(sh);
        const unsigned type = (*sh >> 1) & 3, count = *sh >> 3;
        if (id == Rotation) return type == 3 && count != 0 && !(count % 8) && take(count >> 3);
        if (id == Saturate) return !(type & 1) && take((count << 1) | (type >> 1));
        return type == (id == Asr ? 2U : 0U) && take(count);
    }
    case Branch:
    case Exchange:
    case Half: {
        at.consume("#");
        const bool low = id == Half && at.consume(":lower16:");
        const bool high = id == Half && at.consume(":upper16:");
        if (id == Half && !low && !high) return take(number(as, at, maximum));
        if (id == Exchange && starts_register(at)) return false;
        auto expr = as.parse_expression(at);
        if (!expr) return false;
        if (id == Half && ((mnemonic == "movt") != high)) return false;
        // EABI uses the usual branch relocation for a (PLT) reference.
        if (id != Half && at.consume("(") && (token(at) != "plt" || !at.consume(")"))) return false;
        const auto branch = mnemonic == "bl" && condition == 14 ? Field::Link : Field::Branch;
        pending = Pending{low ? Field::Low : high ? Field::High : id == Exchange ? Field::Blx : branch, *expr};
        return true;
    }
    case Immediate: {
        if ((mnemonic.starts_with("bfi") || mnemonic.starts_with("bfc") || mnemonic.ends_with("bfx")) &&
            values.size() == (mnemonic == "bfc" ? 4U : 5U)) {
            auto width = number(as, at, 32);
            const auto start = values[values.size() - 2].value;
            return width && *width && start + *width <= 32 &&
                   take(*width - 1 + (mnemonic.ends_with("bfx") ? 0 : start));
        }
        if (mnemonic.starts_with("ssat")) {
            auto n = number(as, at, maximum + 1);
            return n && *n && take(*n - 1);
        }
        return take(number(as, at, maximum));
    }
    case Barrier: {
        if (at.peek() == '#') return take(number(as, at, 15));
        const auto name = token(at);
        static constexpr std::string_view names[] = {"", "", "oshst", "osh", "", "", "nshst", "nsh",
                                                     "", "", "ishst", "ish", "", "", "st",    "sy"};
        for (unsigned i = 0; i < 16; ++i)
            if (!name.empty() && name == names[i]) return take(i);
        return false;
    }
    case Coprocessor:
    case CoprocessorRegister: {
        if (id == Coprocessor && std::isdigit(static_cast<unsigned char>(at.peek())))
            return take(number(as, at, maximum));
        const auto s = token(at);
        unsigned n{};
        auto end = s.data() + s.size();
        if (!s.starts_with(id == Coprocessor ? 'p' : 'c')) return false;
        auto result = std::from_chars(s.data() + (s.starts_with("cr") ? 2 : 1), end, n);
        return result.ec == std::errc{} && result.ptr == end && take(n);
    }
    case Endian: {
        auto s = token(at);
        return (s == "be" || s == "le") && take(s == "be");
    }
    case VfpSystem: {
        const auto name = token(at);
        if (name == "fpscr") return take(1);
        if (mnemonic == "vmrs" && values[1].value == 15) return false;
        if (name == "fpexc") return take(8);
        if (name == "fpsid") return take(0);
        if (name == "mvfr0") return take(7);
        if (name == "mvfr1") return take(6);
        return false;
    }
    case Banked: {
        static constexpr std::string_view banks[] = {
            "r8_usr", "r9_usr", "r10_usr", "r11_usr", "r12_usr", "sp_usr", "lr_usr",  "",
            "r8_fiq", "r9_fiq", "r10_fiq", "r11_fiq", "r12_fiq", "sp_fiq", "lr_fiq",  "",
            "lr_irq", "sp_irq", "lr_svc",  "sp_svc",  "lr_abt",  "sp_abt", "lr_und",  "sp_und",
            "",       "",       "",        "",        "lr_mon",  "sp_mon", "elr_hyp", "sp_hyp"};
        const auto name = token(at);
        if (name.empty()) return false;
        for (unsigned i = 0; i < 32; ++i)
            if (name == banks[i]) return take(i);
        if (name == "spsr_hyp") return take(62);
        if (name.starts_with("spsr_")) {
            for (unsigned i : {14U, 16U, 18U, 20U, 22U, 28U})
                if (name.substr(5) == banks[i].substr(3)) return take(32 + i);
        }
        return false;
    }
    case Interrupts: {
        auto s = token(at);
        for (char c : s) {
            auto i = std::string_view("fia").find(c);
            if (i == std::string_view::npos) return false;
            v.value |= 1U << i;
        }
        return v.value != 0;
    }
    case Status:
    case Mask: {
        auto s = token(at);
        if (s == "apsr_nzcvq") s = "cpsr_f";
        if (s == "apsr_g") s = "cpsr_s";
        if (s == "apsr_nzcvqg") s = "cpsr_fs";
        if (s == "apsr") s = "cpsr";
        if (!s.starts_with("cpsr") && !s.starts_with("spsr")) return false;
        if (id == Status) return s.size() == 4 && take(s[0] == 's');
        unsigned bits = 0;
        if (s.size() <= 5 || s[4] != '_') return false;
        for (char c : s.substr(5)) {
            auto i = std::string_view("cxsf").find(c);
            if (i == std::string_view::npos) return false;
            bits |= 1U << i;
        }
        return take(bits | (s[0] == 's' ? 16U : 0U));
    }
    case FloatingImmediate:
    case Zero: {
        at.consume("#");
        at.skip_space();
        auto text = at.rest();
        double value{};
        auto result = std::from_chars(text.data(), text.data() + text.size(), value);
        if (result.ec != std::errc{}) return false;
        at.set_position(at.position() + static_cast<std::size_t>(result.ptr - text.data()));
        if (id == Zero) return value == 0;
        for (unsigned i = 0; i < 256; ++i) {
            const auto exp = static_cast<int>(((i >> 4) & 7) ^ 4) - 7;
            if (std::ldexp((i & 128 ? -1 : 1) * (16 + int(i & 15)), exp) == value) return take(i);
        }
        return false;
    }
    case WordLane: {
        auto d = reg(at, 'd');
        if (!d || !at.consume("[")) return false;
        auto lane = number(as, at, 1);
        return lane && at.consume("]") && take(*d | (*lane << 4));
    }
    case Fixed16:
    case Fixed32: {
        auto d = reg(at, mnemonic.find("f64") == std::string_view::npos ? 's' : 'd');
        if (!d || *d != values[1].value || !at.consume(",")) return false;
        unsigned bits = id == Fixed16 ? 16 : 32;
        auto scale = number(as, at, bits);
        return scale && *scale && take(bits - *scale);
    }
    }
    return false;
}

bool Operands::parse(const ModelInstruction& form) {
    for (auto& item : form.operands) {
        const auto id = static_cast<Operand>(item.type.id);
        if (at.at_end() && !values.empty()) {
            if (item.default_value)
                values.push_back({static_cast<unsigned>(*item.default_value), 0});
            else if (item.default_operand)
                values.push_back(values[*item.default_operand]);
            else
                return false;
            continue;
        }
        if (values.size() > 1 && !at.consume(",")) return false;
        const bool braces = item.name == "op2" && at.consume("{");
        auto& value = values.emplace_back();
        if (!operand(id, static_cast<unsigned>(item.type.maximum), value)) return false;
        if (braces && !at.consume("}")) return false;
    }
    if (!at.at_end()) return false;
    for (auto& constraint : form.constraints) {
        auto sum = constraint.constant;
        for (auto& term : constraint.terms) {
            const std::int64_t n = values[term.operand].value;
            sum += term.negative ? -n : n;
        }
        if (!constraint.holds(sum)) return false;
    }
    return true;
}

std::uint32_t Operands::encode(const ModelInstruction& form) const {
    auto word = static_cast<std::uint32_t>(form.fixed_bits);
    for (auto& field : form.fields) {
        std::int64_t n = field.register_number ? *field.register_number : field.constant;
        for (auto& term : field.terms) {
            const auto& item = values[term.operand];
            const std::int64_t part = term.part == 1 ? item.base : item.value;
            n += term.negative ? -part : part;
        }
        const auto mask = field.width == 32 ? ~0U : (1U << field.width) - 1;
        word |= ((static_cast<std::uint32_t>(n) >> field.low) & mask) << field.shift;
    }
    return word;
}

using SectionKey = std::pair<std::uint32_t, std::int64_t>;
SectionKey key(const Assembler& as) {
    return {as.current_section().value, as.current_subsection()};
}

class ArmAssembler final : public assembler::Target {
public:
    explicit ArmAssembler(const Subtarget& st) : target_(st.target()) {
        for (auto& feature : target_.subtargets->features)
            if (st.has_feature(feature.name)) features_.emplace(feature.name);
        const auto& table = *model_registry().instruction_table("arm");
        for (auto& [name, indices] : table.forms)
            for (auto i : indices) {
                auto& entry = table.entries[i];
                forms_[std::string(name)].push_back(&table.entries[entry.is_alias() ? entry.alias_entry : i]);
            }
    }
    assembler::ObjectInfo object() const override { return {false, false, em_arm, false}; }
    std::uint32_t elf_flags() const override { return eabi5; }
    bool hash_comments() const override { return false; }
    bool at_comments() const override { return true; }
    unsigned line_instruction_size() const override { return 4; }
    assembler::FrameFacts frame_facts() const override {
        assembler::FrameFacts f;
        f.code_alignment = 4;
        f.return_address = 14;
        f.initial_instructions = {0x0c, 13, 0};
        f.eh_pointer_encoding = 0x1b;
        return f;
    }
    std::optional<unsigned> dwarf_register(std::string_view name) const override {
        Cursor at(name, {});
        if (name.starts_with('d')) {
            if (auto n = reg(at, 'd')) return 256 + *n;
            return {};
        }
        return reg(at);
    }
    std::uint8_t code_mode() const override { return features_.contains("v7-a"); }
    void code_padding(std::span<std::uint8_t> bytes, std::uint8_t mode) const override {
        std::ranges::fill(bytes, 0);
        for (auto i = bytes.size() % 4; i < bytes.size(); i += 4)
            write_word(bytes.subspan(i, 4), mode ? 0xe320f000 : 0xe1a00000);
    }
    void instruction(Assembler&, Statement&) override;
    bool directive(Assembler&, Statement&) override;
    void data(Assembler& as) override { mapping(as, 'd'); }
    void finish(Assembler&) override;
    assembler::FixupInfo fixup_info(FixupKind kind) const override;
    bool apply_fixup(Assembler&, const assembler::Fixup&, std::int64_t, std::span<std::uint8_t>, bool) const override;
    std::optional<assembler::RelocationChoice> relocation(Assembler&, const assembler::Fixup&, const assembler::Value&,
                                                          const assembler::Symbol&,
                                                          const assembler::Section*) const override;

private:
    void mapping(Assembler& as, char state) {
        auto& old = mapping_[key(as)];
        if (old == state || !(as.section(as.current_section()).flags & elf::shf_execinstr)) return;
        old = state;
        auto& label = as.symbol(as.temporary_label());
        label.name = std::string("$") + state;
        label.temporary = false;
    }
    void pool(Assembler&);
    void attributes();
    const TargetInfo& target_;
    std::unordered_map<std::string, std::vector<const ModelInstruction*>> forms_;
    std::set<std::string, std::less<>> features_;
    std::map<SectionKey, char> mapping_;
    struct Literal {
        assembler::SymbolId label;
        ExpressionId expr;
        SourceLocation location;
    };
    struct Pool {
        std::vector<Literal> entries;
        std::map<std::tuple<unsigned, unsigned, std::int64_t>, assembler::SymbolId> labels;
    };
    std::map<SectionKey, Pool> literals_;
    Attributes tags_;
};

// In unified syntax a condition follows the operation and precedes any type.
std::optional<unsigned> suffix(std::string& name) {
    static constexpr std::string_view codes[] = {"eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc", "hi",
                                                 "ls", "ge", "lt", "gt", "le", "al", "hs", "lo"};
    const auto end = std::min(name.size(), name.find('.'));
    if (end <= 2) return {};
    for (unsigned i = 0; i < std::size(codes); ++i) {
        if (name.compare(end - 2, 2, codes[i]) == 0) {
            name.erase(end - 2, 2);
            return i >= 15 ? i - 13 : i;
        }
    }
    return {};
}

void ArmAssembler::instruction(Assembler& as, Statement& statement) {
    attributes();
    auto name = lower(statement.name);
    auto at = statement.operands;
    at.skip_space();
    unsigned condition = 14;
    if (!forms_.contains(name) && name != "lsls" && name != "asls") condition = suffix(name).value_or(14);
    std::string alias;
    if (name == "push" || name == "pop" || name == "vpush" || name == "vpop") {
        const bool push = name.ends_with("push");
        const bool fp = name[0] == 'v';
        auto probe = at;
        const auto mask = fp ? std::optional<unsigned>{} : registers(probe, 'r');
        if (mask && std::has_single_bit(*mask) && *mask <= 32768 && probe.at_end()) {
            name = push ? "str" : "ldr";
            alias = "r" + std::to_string(std::countr_zero(*mask)) + (push ? ",[sp,#-4]!" : ",[sp],#4");
        } else {
            name = std::string(fp ? "v" : "") + (push ? "stmdb" : "ldmia");
            alias = "sp!," + std::string(at.rest());
        }
    } else if (name == "ldm" || name == "stm" || name == "vldm" || name == "vstm" || name == "srs" || name == "rfe")
        name += "ia";
    else if (name.size() == 5 && (name.starts_with("ldm") || name.starts_with("stm") || name.starts_with("rfe") ||
                                  name.starts_with("srs"))) {
        const bool load = name.starts_with("ldm") || name.starts_with("rfe");
        if (name.ends_with("fd"))
            name.replace(3, 2, load ? "ia" : "db");
        else if (name.ends_with("ed"))
            name.replace(3, 2, load ? "ib" : "da");
        else if (name.ends_with("fa"))
            name.replace(3, 2, load ? "da" : "ib");
        else if (name.ends_with("ea"))
            name.replace(3, 2, load ? "db" : "ia");
    } else if (name == "swi")
        name = "svc";
    else if (name == "nop" && !features_.contains("v6k")) {
        name = "mov";
        alias = "r0,r0";
    } else if (name == "adr") {
        auto rd = reg(at);
        auto expr = rd && at.consume(",") ? as.parse_expression(at) : std::nullopt;
        if (!expr || !at.at_end()) return as.error(statement.location, "expected adr register, label");
        mapping(as, 'a');
        as.begin_instruction();
        as.add_fixup(kind(Field::Adr), *expr, statement.location);
        as.emit_integer((condition << 28) | 0x028f0000 | (*rd << 12), 4);
        return;
    } else if (name.size() == 3 || (name.size() == 4 && name.back() == 's')) {
        auto op = name.substr(0, 3);
        if (op == "lsl" || op == "lsr" || op == "asr" || op == "asl" || op == "ror" || op == "rrx") {
            auto rd = reg(at);
            if (!rd || !at.consume(",")) return as.error(statement.location, "expected shift operands");
            auto rm = op != "rrx" && at.rest().find(',') == std::string_view::npos ? rd : reg(at);
            if (!rm) return as.error(statement.location, "expected a register");
            alias = "r" + std::to_string(*rd) + ",r" + std::to_string(*rm) + "," + op;
            if (op != "rrx") at.consume(",");
            alias += " " + std::string(at.rest());
            name = name.size() == 4 ? "movs" : "mov";
        }
    }
    // With two operands the destination also supplies one of the inputs.
    const auto op = name.substr(0, 3);
    const bool binary = op == "adc" || op == "add" || op == "and" || op == "bic" || op == "eor" || op == "orr" ||
                        op == "rsb" || op == "rsc" || op == "sbc" || op == "sub";
    if ((binary || op == "mul") && (name == op || name == op + "s") && std::ranges::count(at.rest(), ',') == 1) {
        auto probe = at;
        if (auto rd = reg(probe); rd && probe.consume(",")) {
            auto dest = "r" + std::to_string(*rd);
            alias = dest + "," +
                    (op == "mul" ? std::string(probe.rest()) + "," + dest : dest + "," + std::string(probe.rest()));
        }
    }
    if (!alias.empty()) at = Cursor(alias, statement.location, false);

    // Unified syntax allows an equivalent opcode when the constant
    // cannot be represented as a rotated byte. Still use its model form.
    if (binary || op == "mov" || op == "mvn" || name == "cmp" || name == "cmn") {
        auto probe = at;
        if (reg(probe) && probe.consume(",") && (!binary || (reg(probe) && probe.consume(","))) &&
            (name == op || name == op + "s") && probe.consume("#") && probe.peek() != ':') {
            const auto expr = as.parse_expression(probe);
            const auto n = expr ? as.absolute_now(*expr) : std::nullopt;
            if (n && *n >= INT32_MIN && *n <= UINT32_MAX && probe.at_end() && !modified(static_cast<unsigned>(*n))) {
                auto value = static_cast<unsigned>(*n);
                std::string replacement;
                if (name == "mov" && value <= 65535 && features_.contains("v7-a"))
                    replacement = "movw";
                else {
                    static constexpr std::pair<std::string_view, std::string_view> pairs[] = {
                        {"mov", "mvn"}, {"and", "bic"}, {"adc", "sbc"}, {"add", "sub"}, {"cmp", "cmn"}};
                    for (auto [first, second] : pairs)
                        if (op == first || op == second) {
                            value = first == "add" || first == "cmp" ? 0U - value : ~value;
                            if (modified(value))
                                replacement = std::string(op == first ? second : first) + name.substr(3);
                            break;
                        }
                }
                if (!replacement.empty()) {
                    name = replacement;
                    alias = std::string(at.rest().substr(0, at.rest().find('#'))) + "#" + std::to_string(value);
                    at = Cursor(alias, statement.location, false);
                }
            }
        }
    }
    const auto found = forms_.find(name);
    if (found == forms_.end()) return as.error(statement.location, "unknown ARM instruction '" + name + "'");
    const auto has = [&](std::string_view f) { return features_.contains(f); };
    bool unavailable = false;
    for (const auto* entry : found->second) {
        Operands parsed{as, at, name, condition, {}, {}, {}};
        if (!parsed.parse(*entry)) continue;
        if ((!entry->features.empty() && !std::ranges::any_of(entry->features, has)) ||
            std::ranges::any_of(entry->excludes, has)) {
            unavailable = true;
            continue;
        }
        auto word = parsed.encode(*entry);
        if (parsed.literal) {
            const auto n = as.absolute_now(*parsed.literal);
            const auto imm = n ? modified(static_cast<std::uint32_t>(*n)) : std::nullopt;
            const auto inv = n ? modified(~static_cast<std::uint32_t>(*n)) : std::nullopt;
            if (imm || inv) {
                word = (word & 0xf000f000U) | (imm ? 0x03a00000 | *imm : 0x03e00000 | *inv);
                parsed.pending.reset();
            } else {
                auto& pool = literals_[key(as)];
                const auto value = as.evaluate(*parsed.literal, false, true);
                const auto symbol = [](auto id) { return id ? id->value : UINT32_MAX; };
                const auto slot = value ? std::tuple{symbol(value->add), symbol(value->subtract), value->constant}
                                        : std::tuple{UINT32_MAX - 1, parsed.literal->value, std::int64_t{}};
                auto [it, fresh] = pool.labels.try_emplace(slot);
                if (fresh) {
                    it->second = as.symbol(".Larm.pool." + std::to_string(as.symbols().size()));
                    pool.entries.push_back({it->second, *parsed.literal, statement.location});
                }
                parsed.pending->expression = as.symbol_reference(it->second, statement.location);
            }
        }
        mapping(as, 'a');
        as.begin_instruction();
        if (parsed.pending) as.add_fixup(kind(parsed.pending->field), parsed.pending->expression, statement.location);
        as.emit_integer(word, 4);
        return;
    }
    as.error(statement.location,
             (unavailable ? "selected CPU does not support '" : "invalid operands for '") + name + "'");
}

void ArmAssembler::pool(Assembler& as) {
    auto& pool = literals_[key(as)];
    auto& entries = pool.entries;
    if (entries.empty()) return;
    as.emit_alignment(4, 0, 0);
    data(as);
    for (auto& e : entries) {
        as.define_label(e.label, e.location);
        as.emit_value(e.expr, 4, e.location);
    }
    pool.labels.clear();
    entries.clear();
}

void ArmAssembler::attributes() {
    const auto cpu = features_.contains("v7-a")   ? 10U
                     : features_.contains("v6k")  ? 9U
                     : features_.contains("v6")   ? 6U
                     : features_.contains("v5te") ? 4U
                                                  : 2U;
    tags_[6] = std::max(tags_[6], cpu);
    if (cpu == 10) tags_[7] = 'A';
    tags_[8] = 1;
    tags_[9] = tags_[6] == 10 ? 2 : 1;
    if (features_.contains("mp")) tags_[42] = 1;
    if (features_.contains("idiv")) tags_[44] = 2;
    if (features_.contains("sec")) tags_[68] |= 1;
    if (features_.contains("virt")) tags_[68] |= 2;
    if (features_.contains("vfpv3-d16"))
        tags_[10] = 4;
    else if (features_.contains("vfpv2"))
        tags_[10] = std::max(tags_[10], 2U);
}

void ArmAssembler::finish(Assembler& as) {
    for (auto& [k, literals] : literals_)
        if (!literals.entries.empty()) {
            as.switch_section({k.first}, k.second);
            pool(as);
        }
    for (auto& section : as.sections())
        if (section.flags & elf::shf_execinstr)
            as.section({static_cast<std::uint32_t>(&section - as.sections().data())}).alignment =
                std::max<std::uint64_t>(4, section.alignment);
    attributes();
    auto bytes = encode_attributes(tags_);
    as.switch_section(as.section(".ARM.attributes", sht_attributes, 0));
    as.emit_bytes(bytes);
}

bool ArmAssembler::directive(Assembler& as, Statement& statement) {
    const auto name = statement.name;
    auto& at = statement.operands;
    at.skip_space();
    auto rest = lower(at.rest());
    while (!rest.empty() && std::isspace(static_cast<unsigned char>(rest.back()))) rest.pop_back();
    if (name == ".syntax") {
        if (rest != "unified") as.error(statement.location, "expected .syntax unified");
    } else if (name == ".arm" || name == ".code" || name == ".thumb") {
        if (name == ".thumb" || (name == ".code" && rest != "32"))
            as.error(statement.location, "only A32 assembly is supported");
    } else if (name == ".cpu" || name == ".arch") {
        CompilerOptions options;
        options.cpu = rest;
        options.tune = "generic";
        if (!normalize_subtarget_options(target_, options, as.diagnostics())) return true;
        features_.clear();
        for (auto& feature : target_.subtargets->features)
            if (resolved_target_feature(options, feature.name)) features_.emplace(feature.name);
    } else if (name == ".fpu") {
        features_.erase("vfpv2");
        features_.erase("vfpv3-d16");
        if (rest == "vfpv3-d16" || rest == "vfpv3" || rest == "neon") {
            features_.insert("vfpv2");
            features_.insert("vfpv3-d16");
        } else if (rest == "vfp" || rest == "vfpv2")
            features_.insert("vfpv2");
        else if (rest != "softvfp" && rest != "none")
            as.error(statement.location, "unknown ARM FPU");
    } else if (name == ".arch_extension") {
        if ((rest == "idiv" || rest == "mp" || rest == "sec" || rest == "virt") && features_.contains("v7-a"))
            features_.insert(rest);
        else if (rest == "noidiv")
            features_.erase("idiv");
        else
            as.error(statement.location, "unsupported ARM architecture extension");
    } else if (name == ".eabi_attribute") {
        auto tag = number(as, at, 127);
        auto value = tag && at.consume(",") ? number(as, at, UINT32_MAX) : std::nullopt;
        if (!value || *tag < 6 || (*tag >= 32 && (*tag % 2 || *tag == 32)) || !at.at_end())
            as.error(statement.location, "expected a numeric AEABI file attribute");
        else
            tags_[*tag] = *value;
    } else if (name == ".ltorg" || name == ".pool")
        pool(as);
    else if (name == ".inst") {
        mapping(as, 'a');
        do {
            auto n = as.parse_absolute(at);
            if (!n) return true;
            as.begin_instruction();
            as.emit_integer(static_cast<std::uint32_t>(*n), 4);
        } while (at.consume(","));
        if (!at.at_end()) as.error(at.location(), "unexpected operand of .inst");
    } else if (name == ".word" || name == ".long" || name == ".4byte") {
        data(as);
        do {
            auto location = at.location();
            auto expr = as.parse_expression(at);
            if (!expr) return true;
            if (!at.consume("("))
                as.emit_value(*expr, 4, location);
            else {
                auto op = token(at);
                std::optional<Field> field;
                if (op == "got" || op == "got_brel") field = Field::Got;
                if (op == "got_prel") field = Field::GotPrel;
                if (op == "target1") field = Field::Target1;
                if (op == "target2") field = Field::Target2;
                if (op == "prel31") field = Field::Prel31;
                if (!field || !at.consume(")")) {
                    as.error(location, "invalid ARM relocation suffix");
                    return true;
                }
                as.add_fixup(kind(*field), *expr, location);
                as.emit_integer(0, 4);
            }
        } while (at.consume(","));
        if (!at.at_end()) as.error(at.location(), "unexpected text after ARM data field");
    } else
        return false;
    return true;
}

assembler::FixupInfo ArmAssembler::fixup_info(FixupKind k) const {
    const auto f = static_cast<Field>(k.value);
    assembler::FixupInfo info{4, f <= Field::Blx || (f >= Field::LowPc && f <= Field::Adr)};
    if (f == Field::Low) info.difference = kind(Field::LowPc);
    if (f == Field::High) info.difference = kind(Field::HighPc);
    if (f <= Field::Blx) info.absolute_immediate = true;
    return info;
}

bool ArmAssembler::apply_fixup(Assembler& as, const assembler::Fixup& fixup, std::int64_t n,
                               std::span<std::uint8_t> bytes, bool relocated) const {
    const auto field = static_cast<Field>(fixup.kind.value);
    const auto fail = [&](std::string_view msg) {
        as.error(fixup.location, msg);
        return false;
    };
    if (fixup.kind.value < FixupKind::target_base || field >= Field::Got) {
        as.write_integer(bytes, static_cast<std::uint64_t>(n));
        return true;
    }
    auto word = read_word(bytes);
    auto bits = static_cast<std::uint32_t>(n);
    if (field >= Field::Low && field <= Field::HighPc) {
        if (relocated && (n < -32768 || n > 32767)) return fail("MOVW/MOVT relocation addend out of range");
        if (!relocated && (field == Field::High || field == Field::HighPc)) bits >>= 16;
        word = insert_half(word, bits);
    } else {
        bits -= 8;
        auto delta = static_cast<std::int32_t>(bits);
        if (field <= Field::Blx) {
            if (delta < -(1 << 25) || delta >= (1 << 25) || (bits & (field == Field::Blx ? 1 : 3)))
                return fail("ARM branch target misaligned or out of range");
            word |= (bits >> 2) & 0xffffff;
            if (field == Field::Blx) word |= (bits & 2) << 23;
        } else {
            const auto offset = delta < 0 ? 0U - bits : bits;
            if (delta >= 0) word |= 1U << 23;
            if (field == Field::Adr) {
                auto imm = modified(offset);
                if (!imm) return fail("ADR displacement is not a rotated immediate");
                if (delta < 0) word = (word & ~0x01e00000U) | 0x00400000;
                word |= *imm;
            } else if (field == Field::Literal && offset < 4096)
                word |= offset;
            else if (field == Field::ExtraLiteral && offset < 256)
                word |= (offset & 15) | ((offset & 240) << 4);
            else if (field == Field::VfpLiteral && offset <= 1020 && !(offset & 3))
                word |= offset >> 2;
            else
                return fail("ARM literal misaligned or out of range");
        }
    }
    write_word(bytes, word);
    return true;
}

std::optional<assembler::RelocationChoice> ArmAssembler::relocation(Assembler& as, const assembler::Fixup& fixup,
                                                                    const assembler::Value&,
                                                                    const assembler::Symbol& symbol,
                                                                    const assembler::Section*) const {
    using Choice = assembler::RelocationChoice;
    using namespace assembler::fixup;
    if (fixup.kind == data4) return Choice{Abs32};
    if (fixup.kind == data4_pc) return Choice{symbol.name == "_GLOBAL_OFFSET_TABLE_" ? BasePrel : Rel32};
    if (fixup.kind == data2) return Choice{Abs16};
    if (fixup.kind == data1) return Choice{Abs8};
    switch (static_cast<Field>(fixup.kind.value)) {
    case Field::Branch:
        return Choice{Jump24, true};
    case Field::Link:
    case Field::Blx:
        return Choice{Call, true};
    case Field::Low:
        return Choice{Movw, true};
    case Field::High:
        return Choice{Movt, true};
    case Field::LowPc:
        return Choice{MovwPrel, true};
    case Field::HighPc:
        return Choice{MovtPrel, true};
    case Field::Got:
        return Choice{GotBrel, true};
    case Field::GotPrel:
        return Choice{GotPrel, true};
    case Field::Target1:
        return Choice{Target1, true};
    case Field::Target2:
        return Choice{Target2, true};
    case Field::Prel31:
        return Choice{Prel31, true};
    default:
        as.error(fixup.location, "unsupported ARM relocation or nonlocal literal");
        return {};
    }
}

} // namespace

std::optional<std::vector<std::uint8_t>> assemble(const std::vector<const SourceFile*>& sources,
                                                  const Subtarget& subtarget, const assembler::Options& options,
                                                  SourceManager& manager, Diagnostics& diagnostics) {
    ArmAssembler target(subtarget);
    return assembler::assemble(sources, target, options, manager, diagnostics);
}

} // namespace cross::arm
