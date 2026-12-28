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

// Advanced SIMD element sizes are suffixes, in bits.
unsigned element_bits(std::string_view name) {
    auto s = name.substr(name.rfind('.') + 1);
    if (!s.empty() && std::isalpha(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    return s == "8" ? 8 : s == "16" ? 16 : s == "32" ? 32 : 64;
}

// The structure type, alignment and writeback bits depend on both
// operands. Validate the entire list and address before packing them.
std::optional<unsigned> structure(Assembler& as, Cursor& at, std::string_view name) {
    const auto bits = element_bits(name);
    const auto size = unsigned(std::countr_zero(bits / 8));
    const auto n = unsigned(name[3] - '0');
    if (!at.consume("{")) return {};
    unsigned first = 0, count = 0, stride = 1;
    std::optional<unsigned> lane;
    bool replicate = false;
    do {
        const bool q = at.peek() == 'q' || at.peek() == 'Q';
        auto lo = reg(at, q ? 'q' : 'd');
        if (!lo) return {};
        auto hi = at.consume("-") ? reg(at, q ? 'q' : 'd') : lo;
        if (!hi || *hi < *lo) return {};
        if (q) {
            *lo *= 2;
            *hi = *hi * 2 + 1;
        }
        if (!count) first = *lo;
        else if (count == 1) stride = *lo - first;
        if (!stride || stride > 2 || *lo != first + count * stride || (*hi != *lo && stride != 1)) return {};
        std::optional<unsigned> index;
        bool all = false;
        if (at.consume("[")) {
            if (bits == 64 || *hi != *lo) return {};
            if (at.consume("]")) all = true;
            else {
                index = number(as, at, 64 / bits - 1);
                if (!index || !at.consume("]")) return {};
            }
        }
        if (all && at.consume("-")) {
            hi = reg(at, 'd');
            if (!hi || *hi <= *lo || !at.consume("[") || !at.consume("]")) return {};
        }
        if (count && (lane != index || replicate != all)) return {};
        lane = index;
        replicate = all;
        count += *hi - *lo + 1;
    } while (at.consume(","));
    if (!at.consume("}") || !at.consume(",") || !at.consume("[")) return {};
    auto base = reg(at);
    if (!base || *base == 15) return {};
    unsigned align = 0;
    if (at.consume(":")) {
        auto a = number(as, at, 256);
        if (!a || *a < 16 || !std::has_single_bit(*a)) return {};
        align = *a;
    }
    if (!at.consume("]")) return {};
    unsigned update = 15;
    if (at.consume("!")) update = 13;
    else if (at.consume(",")) {
        auto r = reg(at);
        if (!r || *r == 13 || *r == 15) return {};
        update = *r;
    }
    unsigned code = ((first >> 4) << 20) | ((first & 15) << 12) | (*base << 16) | update;
    if (!lane && !replicate) {
        if (count > 4 || (n == 1 && stride == 2)) return {};
        unsigned type;
        if (n == 1) type = std::array{7U, 10U, 6U, 2U}[count - 1];
        else if (count == n) type = (4 - n) * 4 + stride - 1;
        else if (n == 2 && count == 4 && stride == 1) type = 3;
        else return {};
        if (align && (align < 64 || count * 64 % align)) return {};
        return code | (type << 8) | (size << 6) | (align ? (unsigned(std::countr_zero(align)) - 5) << 4 : 0);
    }
    code |= 1 << 21 | ((n - 1) << 8);
    if (count != n && !(replicate && n == 1 && count == 2 && stride == 1)) return {};
    if (align && align != n * bits && !(n == 4 && bits == 32 && align == 64)) return {};
    if (replicate) {
        if (!name.starts_with("vld")) return {};
        return code | 0xc00 | ((align == 128 ? 3 : size) << 6) |
               (unsigned(stride == 2 || count > n) << 5) | (unsigned(bool(align)) << 4);
    }
    if (stride == 2 && (!size || n == 1)) return {};
    unsigned low = stride == 2 ? 1U << size : 0;
    if (align) low |= (n == 1 && size == 2) ? 3 : align == 128 ? 2 : 1;
    return code | (size << 10) | (*lane << (5 + size)) | (low << 4);
}

std::optional<unsigned> vector_constant(Assembler& as, Cursor& at, std::string_view name) {
    at.consume("#");
    const auto expr = as.parse_expression(at);
    if (!expr) return {};
    const auto value = as.absolute_now(*expr);
    if (!value) return {};
    const auto bits = element_bits(name);
    const std::uint64_t mask = ~std::uint64_t{} >> (64 - bits);
    const auto n = static_cast<std::uint64_t>(*value) & mask;
    if (*value >= 0 && static_cast<std::uint64_t>(*value) != n) return {};
    if (bits == 64) {
        unsigned lanes = 0;
        for (unsigned i = 0; i < 8; ++i) {
            auto byte = (n >> (8 * i)) & 255;
            if (byte && byte != 255) return {};
            if (byte) lanes |= 1 << i;
        }
        return 0x1e00 | lanes;
    }
    if (bits == 8) return 0xe00 | static_cast<unsigned>(n);
    const bool bit = name.starts_with("vorr") || name.starts_with("vbic");
    const bool invert = name.starts_with("vmvn") || name.starts_with("vbic");
    for (unsigned flip = 0; flip <= unsigned(!bit); ++flip) {
        const unsigned x = static_cast<unsigned>(flip ? mask ^ n : n);
        const unsigned op = ((invert ^ flip) << 12) | (unsigned(bit) << 8);
        for (unsigned i = 0; i < bits; i += 8)
            if ((x & ~(255U << i)) == 0)
                return op | ((bits == 16 ? 8U : 0U) << 8) | ((i / 8) << 9) | (x >> i);
        if (!bit && bits == 32) {
            if ((x & 0xffff00ffU) == 255) return op | 0xc00 | (x >> 8);
            if ((x & 0xff00ffffU) == 65535) return op | 0xd00 | (x >> 16);
        }
    }
    return {};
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
    TJump8,
    TJump11,
    TCompare,
    TJump19,
    TJump24,
    TLink,
    TBlx,
    LegacyLink,
    LegacyBlx,
    TAdr8,
    TAdr12,
    TLiteral8,
    TLiteral12,
    TScaledLiteral,
    TLowPc,
    THighPc,
    TLow,
    THigh,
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

std::optional<unsigned> condition_code(std::string_view name) {
    static constexpr std::string_view codes[] = {"eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc", "hi",
                                                 "ls", "ge", "lt", "gt", "le", "al", "hs", "lo"};
    for (unsigned i = 0; i < std::size(codes); ++i)
        if (name == codes[i]) return i >= 15 ? i - 13 : i;
    return {};
}

struct Operands {
    Assembler& as;
    Cursor at;
    std::string_view mnemonic;
    unsigned condition;
    std::vector<Value> values;
    std::optional<Pending> pending;
    std::optional<ExpressionId> literal;

    bool thumb{};
    bool in_it{};
    std::string_view it_mask{};
    bool writeback{};
    bool d32{}, micro{}, mainline{}, dsp{};

    bool thumb_address(Operand id, Value& v);
    bool address(Operand id, Value& v);
    bool operand(Operand id, unsigned maximum, Value& v);
    bool parse(const ModelInstruction& form);
    std::uint32_t encode(const ModelInstruction& form) const;
};

bool Operands::thumb_address(Operand id, Value& v) {
    using enum Operand;
    if (id == LowBase) {
        auto rn = reg(at);
        if (!rn || *rn > 7) return false;
        v.base = *rn;
        writeback = at.consume("!");
        return true;
    }
    if (at.peek() != '[') {
        if (id != PcLiteral && id != ThumbLiteral && !(id == Dual && mnemonic == "ldrd")) return false;
        const bool pool = at.consume("=");
        if (pool && mnemonic != "ldr") return false;
        auto expr = as.parse_expression(at);
        if (!expr) return false;
        if (pool) literal = expr;
        v.base = 15;
        if (id == Dual) v.value = 1 << 10;
        pending = Pending{id == Dual        ? Field::TScaledLiteral
                          : id == PcLiteral ? Field::TLiteral8
                                            : Field::TLiteral12,
                          *expr};
        return true;
    }
    // Share the bracket and shifter grammar with A32, then check the
    // index, sign, scaling and writeback allowed by this particular form.
    if (!address(Address, v)) return false;
    const unsigned n = v.value & 4095;
    const bool index = v.value & 0x8000, pre = v.value & 0x4000, up = v.value & 0x2000;
    const bool wb = !pre || (v.value & 0x1000);
    const bool pc_base = id == PcLiteral || id == ThumbLiteral;
    if (pc_base && v.base != 15) return false;
    if (!pc_base && v.base == 15 && id != Table && !(id == Dual && mnemonic == "ldrd")) return false;
    if (index) {
        if (!up || wb || (n & 15) == 13) return false;
        const auto rm = n & 15, sh = n >> 4;
        v.value = rm;
        if (id == Table) return v.base != 13 && sh == (mnemonic == "tbh" ? 8U : 0U);
        if (id == LowIndex) return v.base < 8 && rm < 8 && !sh;
        if (id != ThumbIndex || (sh & 7) || sh > 24) return false;
        v.value |= (sh >> 3) << 4;
        return true;
    }
    if (wb && id != ThumbUpdate && id != Dual) return false;
    if (wb && (values[1].value == v.base || (id == Dual && values[2].value == v.base))) return false;
    if (id == Dual) {
        if ((n & 3) || n > 1020 || (mnemonic == "ldrd" && values[1].value == values[2].value)) return false;
        v.value = (unsigned(pre) << 10) | (unsigned(up) << 9) | (unsigned(wb) << 8) | (n >> 2);
        return true;
    }
    if (id == ThumbUpdate) {
        if (n > 255 || (up && !wb)) return false;
        v.value = (unsigned(pre) << 10) | (unsigned(up) << 9) | (unsigned(wb) << 8) | n;
        return true;
    }
    if (id == ThumbLiteral) {
        v.value = (unsigned(up) << 12) | n;
        return true;
    }
    if (!up) return false;
    v.value = n;
    if (id == ThumbAddress) return true;
    if (id == ThumbUser) return n < 256;
    if (id == LowAddress) {
        const unsigned scale = mnemonic.ends_with('b') ? 1 : mnemonic.ends_with('h') ? 2 : 4;
        v.value /= scale;
        return v.base < 8 && !(n % scale) && v.value < 32;
    }
    if (id == Exclusive && mnemonic == "strex" && values[1].value == v.base) return false;
    v.value >>= 2;
    return (id == PcLiteral || (id == Stack && v.base == 13) || id == Exclusive) && n <= 1020 && !(n & 3);
}

bool Operands::address(Operand id, Value& v) {
    using enum Operand;
    const bool extra = id == Extra;
    const bool scaled = id == FloatingAddress || id == CoprocessorAddress;
    const bool hint = mnemonic == "pld" || mnemonic == "pldw" || mnemonic == "pli";
    const bool unprivileged = !thumb && mnemonic.ends_with('t') && !scaled;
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
        pending = Pending{thumb    ? Field::TScaledLiteral
                          : scaled ? Field::VfpLiteral
                          : extra  ? Field::ExtraLiteral
                                   : Field::Literal,
                          *expr};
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
    const unsigned p = !post && (thumb || mnemonic != "pli");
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
    case ItCondition:
        return (in_it || condition == 14) && take(condition);
    case Then:
        return in_it && take(condition);
    case Outside:
        return !in_it && condition == 14 && take(condition);
    case BranchCondition:
        return !in_it && condition < 14 && take(condition);
    case ItState: {
        const auto cc = condition_code(token(at));
        if (!cc || it_mask.size() > 3) return false;
        unsigned bits = (*cc << 4) | (8U >> it_mask.size());
        unsigned place = 8;
        for (auto letter : it_mask) {
            if (letter != 't' && (letter != 'e' || *cc == 14)) return false;
            if ((*cc & 1) != (letter == 'e')) bits |= place;
            place >>= 1;
        }
        return take(bits);
    }
    case Low:
    case Tied:
    case ThumbRegister:
    case CoreSp:
    case Sp:
    case Lr:
    case Pc:
        if (!take(reg(at))) return false;
        if (id == ThumbRegister) return v.value != 13;
        return (id != Sp && id != Lr && id != Pc) || v.value == maximum;
    case LowBase:
    case LowAddress:
    case LowIndex:
    case Stack:
    case PcLiteral:
    case ThumbAddress:
    case ThumbUpdate:
    case ThumbIndex:
    case ThumbLiteral:
    case ThumbUser:
    case Dual:
    case Exclusive:
    case Table:
        return thumb_address(id, v);
    case StackList:
    case ThumbList:
    case LowList: {
        auto regs = registers(at, 'r');
        if (!regs || !*regs) return false;
        if (id == StackList) {
            const unsigned high = mnemonic == "push" ? 0x4000 : 0x8000;
            return !(*regs & ~(high | 255U)) && take((*regs & 255) | ((*regs & high) ? 256U : 0U));
        }
        const bool load = mnemonic.starts_with("ldm");
        const bool contains = *regs & (1U << values[1].base);
        if (id == LowList) {
            if (load ? writeback == contains : !writeback) return false;
            return take(regs);
        }
        if (std::popcount(*regs) < 2 || (*regs & 0x2000) || (*regs & 0xc000) == 0xc000 || (!load && (*regs & 0x8000)) ||
            (contains && values[1].value))
            return false;
        return take(regs);
    }
    case Right: {
        auto n = number(as, at, 32);
        return n && *n && take(*n & 31);
    }
    case Words7:
    case Words8: {
        auto n = number(as, at, maximum * 4);
        return n && !(*n & 3) && take(*n / 4);
    }
    case Condition:
    case Unconditional:
    case Always:
        if (id != Condition && condition != 14) return false;
        return take(id == Unconditional ? 15 : condition);
    case Core:
    case Pair:
    case SinglePair:
    case Single:
    case Quad:
    case Double: {
        const char bank = id == Quad ? 'q' : id == Double ? 'd' : id == Single || id == SinglePair ? 's' : 'r';
        if (mnemonic == "vmrs" || mnemonic == "mrc" || mnemonic == "mrc2") {
            Cursor probe = at;
            if (token(probe) == "apsr_nzcv") {
                at = probe;
                return take(15);
            }
        }
        if (!take(reg(at, bank)) || (id == Double && !d32 && v.value >= 16)) return false;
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
        if (!take(registers(at, id == List ? 'r' : id == Singles ? 's' : 'd'))) return false;
        return id != Doubles || ((v.value & 255) <= 32 && (d32 || (v.value >> 8) + (v.value & 255) / 2 <= 16));
    case ThumbModified:
    case Modified: {
        if (starts_register(at)) return false;
        at.consume("#");
        auto expr = as.parse_expression(at);
        if (!expr) return false;
        auto n = as.absolute_now(*expr);
        if (!n || *n < INT32_MIN || *n > UINT32_MAX) return false;
        auto value = static_cast<std::uint32_t>(*n);
        if (id == ThumbModified) return take(thumb_modified(value));
        if (!at.consume(",")) return take(modified(value));
        auto r = number(as, at, 30);
        return value < 256 && r && !(*r & 1) && take(value | (*r << 7));
    }
    case ThumbShift:
    case Shift:
    case Saturate:
    case Rotation:
    case Asr:
    case Lsl: {
        auto sh = shift(as, at, id != Shift);
        if (!sh) return false;
        if (id == Shift) return take(sh);
        if (id == ThumbShift) return take(*sh >> 1);
        if (thumb && id == Saturate && *sh == 4) return false;
        const unsigned type = (*sh >> 1) & 3, count = *sh >> 3;
        if (id == Rotation) return type == 3 && count != 0 && !(count % 8) && take(count >> 3);
        if (id == Saturate) return !(type & 1) && take((count << 1) | (type >> 1));
        return type == (id == Asr ? 2U : 0U) && take(count);
    }
    case Jump8:
    case Jump11:
    case Jump19:
    case Jump24:
    case CompareBranch:
    case Adr8:
    case Adr12: {
        if (mnemonic == "blx" && starts_register(at)) return false;
        if ((id == Adr8 || id == Adr12) && at.peek() == '#') {
            const auto n = number(as, at, id == Adr8 ? 1020 : 4095);
            return n && (id == Adr8 ? !(*n & 3) && take(*n / 4) : take(*n));
        }
        at.consume("#");
        auto expr = as.parse_expression(at);
        if (!expr) return false;
        if (at.consume("(") && (token(at) != "plt" || !at.consume(")"))) return false;
        Field field = Field::TJump24;
        if (id == Jump8) field = Field::TJump8;
        if (id == Jump11) field = Field::TJump11;
        if (id == Jump19) field = Field::TJump19;
        if (id == CompareBranch) field = Field::TCompare;
        if (id == Adr8) field = Field::TAdr8;
        if (id == Adr12) field = Field::TAdr12;
        if (mnemonic == "bl") field = Field::TLink;
        if (mnemonic == "blx") field = Field::TBlx;
        pending = Pending{field, *expr};
        return true;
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
        pending = Pending{low              ? (thumb ? Field::TLow : Field::Low)
                          : high           ? (thumb ? Field::THigh : Field::High)
                          : id == Exchange ? Field::Blx
                                           : branch,
                          *expr};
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
    case Special:
    case SpecialMask: {
        const auto text = token(at);
        const auto split = text.find('_');
        const auto prefix = text.substr(0, split);
        static constexpr std::string_view names[] = {
            "apsr", "iapsr", "eapsr", "xpsr", "", "ipsr", "epsr", "iepsr", "msp", "psp",
            "", "", "", "", "", "", "primask", "basepri", "basepri_max", "faultmask", "control"
        };
        for (unsigned i = 0; i < std::size(names); ++i) {
            if (names[i].empty() || (text != names[i] && (i > 3 || prefix != names[i]))) continue;
            if (i >= 17 && i <= 19 && !mainline) return false;
            if (id == Special) return text == names[i] && take(i);
            unsigned mask = 2;
            if (i < 4 && split != text.npos) {
                const auto suffix = text.substr(split + 1);
                if (dsp && suffix == "g") mask = 1;
                else if (dsp && suffix == "nzcvqg") mask = 3;
                else if (suffix != "nzcvq") return false;
            }
            return take((mask << 8) | i);
        }
        return false;
    }
    case Interrupts: {
        auto s = token(at);
        for (char c : s) {
            auto i = std::string_view("fia").find(c);
            if (i == std::string_view::npos) return false;
            if (micro && (i == 2 || (!mainline && i == 0))) return false;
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
    case Structure: return take(structure(as, at, mnemonic));
    case VectorConstant: return take(vector_constant(as, at, mnemonic));
    case VectorTable: {
        auto list = registers(at, 'd');
        if (!list || (*list & 255) > 8) return false;
        return take((*list >> 8) | (((*list & 255) / 2 - 1) << 5));
    }
    case VectorLane: case Scalar16: case Scalar32: {
        const auto d = reg(at, 'd');
        if (!d || !at.consume("[")) return false;
        const auto bits = element_bits(mnemonic);
        const auto index = number(as, at, 64 / bits - 1);
        if (!index || !at.consume("]")) return false;
        if (id == VectorLane) return take(*d | (*index << 5));
        const unsigned bank = id == Scalar16 ? 8 : 16;
        return *d < bank && take(*d | (*index * bank));
    }
    case VectorLeft: case VectorRight: case VectorFull: {
        auto width = element_bits(mnemonic);
        if (mnemonic.find("shrn") != mnemonic.npos || mnemonic.find("shrun") != mnemonic.npos) width /= 2;
        auto shift = number(as, at, width);
        if (!shift) return false;
        if (id == VectorFull) return *shift == width;
        if (id == VectorRight) return *shift && take(width - *shift);
        return *shift < width && take(*shift);
    }
    case VectorIndex: return take(number(as, at, maximum));
    case WordLane: {
        auto d = reg(at, 'd');
        if (!d || !at.consume("[")) return false;
        auto lane = number(as, at, 1);
        return lane && at.consume("]") && (d32 || *d < 16) && take((*d & 15) | (*lane << 4) | ((*d & 16) << 1));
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
    if (thumb && form.thumb_bytes == 2 && values.size() == 4) {
        // The two-address ADD and MUL aliases accept either input order.
        if (mnemonic == "add" && static_cast<Operand>(form.operands[3].type.id) == Operand::Core &&
            values[1].value == values[3].value)
            std::swap(values[2], values[3]);
        if ((mnemonic == "mul" || mnemonic == "muls") && values[1].value == values[2].value)
            std::swap(values[2], values[3]);
    }
    if (thumb && form.thumb_bytes == 4 && values.size() > 2) {
        if (mnemonic == "mov" && values.size() == 4 && (values[1].value == 13 || values[2].value == 13) &&
            values[3].value)
            return false;
        if ((mnemonic.starts_with("add") || mnemonic.starts_with("sub")) && values[1].value == 13 &&
            values[2].value != 13)
            return false;
        if (mnemonic == "ldrd" && values[1].value == values[2].value) return false;
    }
    if (mnemonic == "vext.8" && form.operands[1].type.id == static_cast<unsigned>(Operand::Double) &&
        values.back().value >= 8) return false;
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
        thumb_ = has_thumb_ = st.has_feature("thumb");
        require_micro_ = st.has_feature("v6-m");
        for (auto& feature : target_.subtargets->features)
            if (st.has_feature(feature.name)) features_.emplace(feature.name);
    }
    assembler::ObjectInfo object() const override { return {false, false, em_arm, false}; }
    std::uint32_t elf_flags() const override { return eabi5; }
    bool hash_comments() const override { return false; }
    bool at_comments() const override { return true; }
    unsigned line_instruction_size() const override { return has_thumb_ ? 2 : 4; }
    assembler::FrameFacts frame_facts() const override {
        assembler::FrameFacts f;
        f.code_alignment = line_instruction_size();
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
    std::uint8_t code_mode() const override {
        if (thumb_) return thumb2() || micro() ? 3 : 2;
        return features_.contains("v7-a");
    }
    void code_padding(std::span<std::uint8_t> bytes, std::uint8_t mode) const override {
        std::ranges::fill(bytes, 0);
        const unsigned size = mode >= 2 ? 2 : 4;
        const unsigned nop[] = {0xe1a00000, 0xe320f000, 0x46c0, 0xbf00};
        for (auto i = bytes.size() % size; i < bytes.size(); i += size) write_word(bytes.subspan(i, size), nop[mode]);
    }
    void instruction(Assembler&, Statement&) override;
    bool directive(Assembler&, Statement&) override;
    void data(Assembler& as) override {
        flush(as);
        mapping(as, 'd');
    }
    void label(Assembler&, assembler::SymbolId) override;
    void flush(Assembler&) override;
    bool short_range(FixupKind, std::int64_t) const override;
    bool resolve_pc_relative(FixupKind, const assembler::Symbol&, std::int64_t) const override;
    unsigned pc_symbol_bias(FixupKind k, const assembler::Symbol& symbol) const override {
        return k == kind(Field::TAdr8) || k == kind(Field::TAdr12) ? symbol.address_tag : 0;
    }
    void finish(Assembler&) override;
    assembler::FixupInfo fixup_info(FixupKind kind) const override;
    bool apply_fixup(Assembler&, const assembler::Fixup&, std::int64_t, std::span<std::uint8_t>, bool) const override;
    std::optional<assembler::RelocationChoice> relocation(Assembler&, const assembler::Fixup&, const assembler::Value&,
                                                          const assembler::Symbol&,
                                                          const assembler::Section*) const override;

private:
    bool require_micro_{};
    bool micro() const { return features_.contains("v6-m"); }
    bool thumb2() const { return features_.contains("v6t2") || features_.contains("v7-m"); }
    bool available(const ModelInstruction& form) const {
        const auto has = [&](std::string_view f) { return features_.contains(f); };
        return (form.features.empty() || std::ranges::any_of(form.features, has)) &&
               !std::ranges::any_of(form.excludes, has);
    }

    void mapping(Assembler& as, char state) {
        auto& old = mapping_[key(as)];
        if (old == state || !(as.section(as.current_section()).flags & elf::shf_execinstr)) return;
        old = state;
        if (state == 't') thumb_sections_.insert(as.current_section().value);
        if (state == 'a') arm_sections_.insert(as.current_section().value);
        auto& label = as.symbol(as.temporary_label());
        label.name = std::string("$") + state;
        label.temporary = false;
    }
    void pool(Assembler&);
    void attributes();
    const TargetInfo& target_;
    void load_forms(const std::string& name) const {
        if (forms_.contains(name)) return;
        const auto& table = *model_registry().instruction_table("arm");
        const auto group = table.forms.find(name);
        if (group == table.forms.end()) return;
        auto& forms = forms_[name];
        for (auto i : group->second) {
            const auto& entry = table.entry(i);
            forms.push_back(&table.entry(entry.is_alias() ? entry.alias_entry : i));
        }
    }

    mutable std::unordered_map<std::string, std::vector<const ModelInstruction*>> forms_;
    std::set<std::string, std::less<>> features_;
    std::map<SectionKey, char> mapping_;
    std::set<unsigned> thumb_sections_, arm_sections_;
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
    bool double_precision_{};
    bool thumb_{}, has_thumb_{}, thumb_function_{};
    unsigned it_{};
    SourceLocation it_location_, function_location_;
    std::vector<assembler::SymbolId> thumb_labels_;
    std::set<unsigned> it_labels_;

    void emit_thumb(Assembler&, Statement&, Operands&, const ModelInstruction&, unsigned width);
    void literal(Assembler&, Operands&, SourceLocation);
};

// In unified syntax a condition follows the operation and precedes any type.
std::optional<unsigned> suffix(std::string& name) {
    const auto end = std::min(name.size(), name.find('.'));
    if (end <= 2) return {};
    auto cc = condition_code(std::string_view(name).substr(end - 2, 2));
    if (cc) name.erase(end - 2, 2);
    return cc;
}

void ArmAssembler::label(Assembler& as, assembler::SymbolId id) {
    auto& entry = as.symbol(id);
    if (!thumb_ || entry.name.empty() || !(as.section(as.current_section()).flags & elf::shf_execinstr)) return;
    if (thumb_function_) {
        entry.type = elf::stt_func;
        thumb_function_ = false;
    }
    if (it_) it_labels_.insert(id.value);
    thumb_labels_.push_back(id);
}

void ArmAssembler::flush(Assembler& as) {
    if (it_) as.error(it_location_, "incomplete Thumb IT block");
    it_ = 0;
}

void ArmAssembler::emit_thumb(Assembler& as, Statement& st, Operands& parsed, const ModelInstruction& form,
                              unsigned width) {
    const auto& name = parsed.mnemonic;
    const auto word = parsed.encode(form);
    const auto size = form.thumb_bytes;
    if (it_) {
        const bool last = (it_ & 7) == 0;
        const bool pc = std::ranges::any_of(form.writes, [&](const ModelEffect& effect) {
            if (effect.kind == ModelEffect::Kind::Register) return effect.name == "r15";
            if (effect.kind == ModelEffect::Kind::Operand) {
                const auto& type = form.operands[effect.operand].type;
                return type.kind == OperandKind::Register && type.register_class == "integer" &&
                       parsed.values[effect.operand].value == 15 && name != "vmrs" && name != "mrc" && name != "mrc2";
            }
            if (effect.name != "registers") return false;
            return (parsed.values.back().value & (name == "pop" ? 256 : 32768)) != 0;
        });
        if (pc && !last) return as.error(st.location, "PC write before the last instruction in IT block");
        it_ = last ? 0 : (it_ & 0xe0) | ((it_ << 1) & 31);
    } else if (name == "it") {
        it_ = word & 255;
        it_location_ = st.location;
    }
    if (parsed.literal) literal(as, parsed, st.location);
    mapping(as, 't');
    as.begin_instruction();
    if (parsed.pending) {
        auto [field, expr] = *parsed.pending;
        const bool extended = thumb2();
        if (!extended && !micro() && field == Field::TLink) field = Field::LegacyLink;
        if (!extended && field == Field::TBlx) field = Field::LegacyBlx;
        if (!width && extended && size == 2 && field != Field::TCompare) {
            // Both alternatives use the same expression, including a pooled literal.
            load_forms(std::string(name));
            for (const auto* wide : forms_.at(std::string(name))) {
                if (wide->thumb_bytes != 4 || wide->operands.size() != parsed.values.size() || !available(*wide))
                    continue;
                const auto id = static_cast<Operand>(wide->operands.back().type.id);
                const bool match = (id == Operand::Jump19 && field == Field::TJump8) ||
                                   (id == Operand::Jump24 && field == Field::TJump11) ||
                                   (id == Operand::ThumbLiteral && field == Field::TLiteral8) ||
                                   (id == Operand::Adr12 && field == Field::TAdr8);
                if (!match) continue;
                const auto wide_field = id == Operand::Jump19         ? Field::TJump19
                                        : id == Operand::Jump24       ? Field::TJump24
                                        : id == Operand::ThumbLiteral ? Field::TLiteral12
                                                                      : Field::TAdr12;
                std::vector<std::uint8_t> small(2), large(4);
                write_word(small, word);
                write_word(large, std::rotl(parsed.encode(*wide), 16));
                as.emit_relaxable(std::move(small), 0, kind(field), std::move(large), 0, kind(wide_field), expr,
                                  st.location);
                return;
            }
        }
        as.add_fixup(kind(field), expr, st.location);
    }
    as.emit_integer(size == 4 ? std::rotl(word, 16) : word, size);
}

void ArmAssembler::instruction(Assembler& as, Statement& statement) {
    attributes();
    auto name = lower(statement.name);
    auto at = statement.operands;
    at.skip_space();
    unsigned width = 0;
    if (thumb_ && (name.ends_with(".n") || name.ends_with(".w"))) {
        width = name.back() == 'n' ? 2 : 4;
        name.resize(name.size() - 2);
    }
    std::string it_mask;
    unsigned condition = 14;
    if (thumb_ && name.starts_with("it")) {
        it_mask = name.substr(2);
        name = "it";
    } else if (!model_registry().instruction_table("arm")->forms.contains(name) && name != "lsls" && name != "asls") {
        condition = suffix(name).value_or(14);
    }
    const bool extended = thumb2();
    if (thumb_) {
        if (it_ && name == "it") return as.error(statement.location, "nested IT block");
        if (it_ && name != "bkpt" && condition != (it_ >> 4))
            return as.error(statement.location, "instruction condition does not match IT block");
        if (!it_ && condition != 14 && name != "b")
            return as.error(statement.location, "conditional Thumb instruction outside IT block");
        if (name == "asl" || name == "asls") name.replace(0, 3, "lsl");
        if (name == "cpy") name = "mov";
    }
    std::string alias;
    if ((name.starts_with("vshl.s") || name.starts_with("vshl.u")) && at.rest().find('#') != name.npos)
        name[5] = 'i';
    if (name == "vext.16" || name == "vext.32" || name == "vext.64") {
        auto probe = at;
        if (const auto pos = at.rest().find('#'); pos != name.npos) {
            probe = Cursor(at.rest().substr(pos), statement.location, false);
            if (auto index = number(as, probe, 7); index && probe.at_end()) {
                alias = std::string(at.rest().substr(0, pos)) + "#" + std::to_string(*index * (element_bits(name) / 8));
                name = "vext.8";
            }
        }
    } else if (name == "vmov" && features_.contains("neon")) {
        auto probe = at;
        const auto to = token(probe);
        if (!to.empty() && (to[0] == 'q' || to[0] == 'd') && probe.consume(",")) {
            const auto from = token(probe);
            if (!from.empty() && from[0] == to[0] && probe.at_end()) {
                name = "vorr";
                alias = to + "," + from + "," + from;
            }
        }
    } else if (name == "push" || name == "pop" || name == "vpush" || name == "vpop") {
        const bool push = name.ends_with("push");
        const bool fp = name[0] == 'v';
        auto probe = at;
        const auto mask = fp ? std::optional<unsigned>{} : registers(probe, 'r');
        const bool narrow = thumb_ && width != 4 && mask && !(*mask & ~(push ? 0x40ffU : 0x80ffU));
        if (!narrow && mask && std::has_single_bit(*mask) && *mask <= 32768 && probe.at_end()) {
            name = push ? "str" : "ldr";
            alias = "r" + std::to_string(std::countr_zero(*mask)) + (push ? ",[sp,#-4]!" : ",[sp],#4");
        } else if (!narrow) {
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
    else if (name == "nop" && !(thumb_ ? extended || micro() : features_.contains("v6k"))) {
        name = "mov";
        alias = thumb_ ? "r8,r8" : "r0,r0";
    } else if (thumb_ && (name == "neg" || name == "negs")) {
        name.replace(0, 3, "rsb");
        alias = std::string(at.rest()) + ",#0";
    } else if (thumb_ && (name == "ldrd" || name == "strd")) {
        // GNU syntax permits omitting Rt2 when it follows Rt.
        auto probe = at;
        const auto rt = reg(probe);
        if (rt && *rt < 12 && probe.consume(",") && !starts_register(probe))
            alias = "r" + std::to_string(*rt) + ",r" + std::to_string(*rt + 1) + "," + std::string(probe.rest());
    } else if (thumb_ && name == "ldr" && extended && width != 2) {
        auto probe = at;
        const auto rd = reg(probe);
        if (rd && *rd != 13 && *rd != 15 && probe.consume(",") && probe.consume("=")) {
            auto expr = as.parse_expression(probe);
            auto value = expr ? as.absolute_now(*expr) : std::nullopt;
            if (value && probe.at_end() && *value >= INT32_MIN && *value <= UINT32_MAX) {
                auto bits = static_cast<std::uint32_t>(*value);
                if (thumb_modified(bits))
                    name = "mov";
                else if (thumb_modified(~bits)) {
                    bits = ~bits;
                    name = "mvn";
                } else if (bits <= 65535)
                    name = "movw";
                if (name != "ldr") {
                    width = 4;
                    alias = "r" + std::to_string(*rd) + ",#" + std::to_string(bits);
                }
            }
        }
    } else if (!thumb_ && name == "adr") {
        auto rd = reg(at);
        auto expr = rd && at.consume(",") ? as.parse_expression(at) : std::nullopt;
        if (!expr || !at.at_end()) return as.error(statement.location, "expected adr register, label");
        mapping(as, 'a');
        as.begin_instruction();
        as.add_fixup(kind(Field::Adr), *expr, statement.location);
        as.emit_integer((condition << 28) | 0x028f0000 | (*rd << 12), 4);
        return;
    } else if (!thumb_ && (name.size() == 3 || (name.size() == 4 && name.back() == 's'))) {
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
    // Wide multiple transfers need at least two registers.
    if (thumb_ && alias.empty() && (name == "ldmia" || name == "ldmdb" || name == "stmia" || name == "stmdb")) {
        auto probe = at;
        auto base = reg(probe);
        const bool update = probe.consume("!");
        auto list = probe.consume(",") ? registers(probe, 'r') : std::nullopt;
        if (base && list && std::has_single_bit(*list) && *list < 65536 && probe.at_end()) {
            const bool load = name.starts_with("ldm"), db = name.ends_with("db");
            const bool narrow = width != 4 && !db && *base < 8 && *list < 256 &&
                                (load ? update != bool(*list & (1U << *base)) : update);
            if (!narrow && width != 2 && extended) {
                const auto rt = std::countr_zero(*list);
                const auto suffix = db ? (update ? ",#-4]!" : ",#-4]") : (update ? "],#4" : "]");
                alias = "r" + std::to_string(rt) + ",[r" + std::to_string(*base) + suffix;
                name = load ? "ldr" : "str";
                width = 4;
            }
        }
    }
    if (thumb_ && (name == "add" || name == "sub")) {
        auto probe = at;
        const auto rd = reg(probe);
        if (rd && probe.consume(",") && reg(probe) == 15 && probe.consume(",") && !starts_register(probe)) {
            if (name == "add") {
                name = "adr";
                probe.consume("#");
                alias = "r" + std::to_string(*rd) + ",#" + std::string(probe.rest());
            } else
                name = "subw";
        }
    }
    if (thumb_ && alias.empty() && (name == "mov" || name == "movs") && std::ranges::count(at.rest(), ',') == 2) {
        auto probe = at;
        if (reg(probe) && probe.consume(",") && reg(probe) && probe.consume(",")) {
            const auto op = token(probe);
            if (op == "lsl" || op == "lsr" || op == "asr" || op == "ror" || op == "rrx") {
                name.replace(0, 3, op);
                alias = std::string(at.rest().substr(0, at.rest().rfind(',')));
                if (op != "rrx") alias += ",";
                alias += probe.rest();
            }
        }
    }
    // With two operands the destination also supplies one of the inputs.
    const auto op = name.substr(0, 3);
    const bool binary = op == "adc" || op == "add" || op == "and" || op == "bic" || op == "eor" || op == "orr" ||
                        (thumb_ && op == "orn") || op == "rsb" || op == "rsc" || op == "sbc" || op == "sub";
    const bool shift_op = thumb_ && (op == "lsl" || op == "lsr" || op == "asr" || op == "ror");
    if (alias.empty() && (binary || op == "mul" || shift_op) && (name == op || name == op + "s") &&
        std::ranges::count(at.rest(), ',') == 1) {
        auto probe = at;
        if (auto rd = reg(probe); rd && probe.consume(",")) {
            auto dest = "r" + std::to_string(*rd);
            alias = dest + "," +
                    (op == "mul" ? std::string(probe.rest()) + "," + dest : dest + "," + std::string(probe.rest()));
        }
    }
    if (!alias.empty()) at = Cursor(alias, statement.location, false);

    const auto immediate = [&](unsigned bits) { return thumb_ ? thumb_modified(bits) : modified(bits); };
    // Unified syntax allows an equivalent opcode when the constant
    // cannot be represented as a rotated byte. Still use its model form.
    if (binary || op == "mov" || op == "mvn" || name == "cmp" || name == "cmn") {
        auto probe = at;
        const auto rd = reg(probe);
        if (rd && probe.consume(",")) {
            const auto rn = binary ? reg(probe) : rd;
            if (rn && (!binary || probe.consume(",")) && (name == op || name == op + "s") && probe.consume("#") &&
                probe.peek() != ':') {
                const auto expr = as.parse_expression(probe);
                const auto n = expr ? as.absolute_now(*expr) : std::nullopt;
                if (n && *n >= INT32_MIN && *n <= UINT32_MAX && probe.at_end() &&
                    !immediate(static_cast<unsigned>(*n))) {
                    auto value = static_cast<unsigned>(*n);
                    std::string replacement;
                    const bool add_sub = name == "add" || name == "sub";
                    const bool stack = *rn == 13 && !(value & 3) &&
                                       ((*rd == 13 && value <= 508) || (name == "add" && *rd < 8 && value <= 1020));
                    if (thumb_ && add_sub && extended && width != 2 && !stack && value <= 4095)
                        replacement = name + "w";
                    else if (name == "mov" && value <= 65535 && (thumb_ ? extended : features_.contains("v7-a")))
                        replacement = "movw";
                    else {
                        static constexpr std::pair<std::string_view, std::string_view> pairs[] = {
                            {"mov", "mvn"}, {"and", "bic"}, {"adc", "sbc"}, {"add", "sub"}, {"cmp", "cmn"}};
                        for (auto [first, second] : pairs)
                            if (op == first || op == second) {
                                value = first == "add" || first == "cmp" ? 0U - value : ~value;
                                const auto other = std::string(op == first ? second : first) + name.substr(3);
                                if (immediate(value))
                                    replacement = other;
                                else if (thumb_ && add_sub && extended && width != 2 && value <= 4095)
                                    replacement = other + "w";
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
    }
    load_forms(name);
    const auto found = forms_.find(name);
    if (found == forms_.end()) return as.error(statement.location, "unknown ARM instruction '" + name + "'");
    bool unavailable = false;
    for (const auto* entry : found->second) {
        if (thumb_ != bool(entry->thumb_bytes) || (width && width != entry->thumb_bytes)) continue;
        if (thumb_ && !extended && entry->thumb_bytes == 4 && name != "bl" && name != "blx" &&
            !micro()) {
            unavailable = true;
            continue;
        }
        Operands parsed{as, at, name, condition, {}, {}, {}, thumb_, it_ != 0, it_mask};
        parsed.d32 = features_.contains("vfpv3");
        parsed.micro = micro();
        parsed.mainline = features_.contains("v7-m");
        parsed.dsp = features_.contains("v7e-m");
        if (!parsed.parse(*entry)) continue;
        if (!available(*entry)) {
            unavailable = true;
            continue;
        }
        if (thumb_) {
            if (entry->thumb_bytes == 2 && (name == "mov" || name == "add") &&
                entry->operands.back().type.id == static_cast<unsigned>(Operand::Core) && parsed.values[1].value < 8 &&
                parsed.values.back().value < 8 && !(name == "mov" ? features_.contains("v6") || micro() : extended)) {
                unavailable = true;
                continue;
            }
            return emit_thumb(as, statement, parsed, *entry, width);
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
                literal(as, parsed, statement.location);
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

void ArmAssembler::literal(Assembler& as, Operands& parsed, SourceLocation location) {
    auto& pool = literals_[key(as)];
    const auto value = as.evaluate(*parsed.literal, false, true);
    const auto symbol = [](auto id) { return id ? id->value : UINT32_MAX; };
    const auto slot = value ? std::tuple{symbol(value->add), symbol(value->subtract), value->constant}
                            : std::tuple{UINT32_MAX - 1, parsed.literal->value, std::int64_t{}};
    auto [it, fresh] = pool.labels.try_emplace(slot);
    if (fresh) {
        it->second = as.symbol(".Larm.pool." + std::to_string(as.symbols().size()));
        pool.entries.push_back({it->second, *parsed.literal, location});
    }
    parsed.pending->expression = as.symbol_reference(it->second, location);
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
    if (micro()) {
        // Keep the strongest requirements across changes of .cpu and
        // .fpu. The architecture tags are not in instruction set order.
        if (features_.contains("v7e-m")) tags_[6] = 13;
        else if (thumb2() && tags_[6] != 13) tags_[6] = 10;
        else if (!tags_[6]) tags_[6] = 12;
        tags_[7] = 'M';
        tags_[9] = std::max(tags_[9], thumb2() ? 2U : 1U);
        if (features_.contains("unaligned-access")) tags_[34] = 1;
        if (features_.contains("fpv4-sp-d16")) tags_[10] = std::max(tags_[10], 6U);
        if (features_.contains("fpv5-sp-d16") || features_.contains("fpv5-d16")) tags_[10] = 8;
        if (features_.contains("fpv5-d16")) {
            double_precision_ = true;
            tags_.erase(27);
        } else if (!double_precision_ && (features_.contains("fpv4-sp-d16") || features_.contains("fpv5-sp-d16")))
            tags_[27] = 1;
        return;
    }
    const auto cpu = features_.contains("v7-a")   ? 10U
                     : features_.contains("v6t2") ? 8U
                     : features_.contains("v6k")  ? 9U
                     : features_.contains("v6")   ? 6U
                     : features_.contains("v5te") ? 4U
                     : features_.contains("v5t")  ? 3U
                                                  : 2U;
    tags_[6] = std::max(tags_[6], cpu);
    if (cpu == 10) tags_[7] = 'A';
    tags_[8] = 1;
    tags_[9] = std::max(tags_[9], features_.contains("v6t2") ? 2U : 1U);
    if (features_.contains("mp")) tags_[42] = 1;
    if (features_.contains("idiv")) tags_[44] = 2;
    if (features_.contains("sec")) tags_[68] |= 1;
    if (features_.contains("virt")) tags_[68] |= 2;
    if (features_.contains("neon")) tags_[12] = std::max(tags_[12], features_.contains("neon-vfpv4") ? 2U : 1U);
    if (features_.contains("neon-fp16")) tags_[36] = 1;
    if (features_.contains("vfpv3")) {
        if (tags_[10] != 5) tags_[10] = features_.contains("neon-vfpv4") ? 5 : 3;
    } else if (features_.contains("vfpv3-d16")) {
        if (tags_[10] < 3) tags_[10] = 4;
    }
    else if (features_.contains("vfpv2"))
        tags_[10] = std::max(tags_[10], 2U);
}

void ArmAssembler::finish(Assembler& as) {
    if (thumb_function_) as.error(function_location_, "expected a label after .thumb_func");
    for (auto id : thumb_labels_) {
        auto& symbol = as.symbol(id);
        if (symbol.type == elf::stt_func) symbol.address_tag = 1;
    }
    if (!it_labels_.empty()) {
        for (const auto& section : as.sections())
            for (const auto& fragment : section.fragments)
                for (const auto& fixup : fragment.fixups) {
                    const auto f = static_cast<Field>(fixup.kind.value);
                    if (f < Field::Branch || (f > Field::Blx && f < Field::TJump8) || f > Field::LegacyBlx) continue;
                    const auto value = as.evaluate(fixup.expression, false, true);
                    if (value && value->add && !value->subtract && !value->constant &&
                        it_labels_.contains(value->add->value))
                        as.error(fixup.location, "branch into Thumb IT block");
                }
    }
    for (auto& [k, literals] : literals_)
        if (!literals.entries.empty()) {
            as.switch_section({k.first}, k.second);
            pool(as);
        }
    for (auto& section : as.sections()) {
        if (!(section.flags & elf::shf_execinstr)) continue;
        const auto index = static_cast<std::uint32_t>(&section - as.sections().data());
        const auto alignment = thumb_sections_.contains(index) && !arm_sections_.contains(index) ? 2U : 4U;
        as.section({index}).alignment = std::max<std::uint64_t>(alignment, section.alignment);
    }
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
    } else if (name == ".arm" || name == ".code" || name == ".thumb" || name == ".thumb_func") {
        flush(as);
        if (name == ".code" ? rest != "16" && rest != "32" : !rest.empty())
            as.error(statement.location, "expected .arm, .thumb, .thumb_func, .code 16 or .code 32");
        const bool next = name == ".thumb" || name == ".thumb_func" || rest == "16";
        if (!next && micro()) {
            as.error(statement.location, "M-profile has no ARM state");
            return true;
        }
        if (thumb_ && !next) as.emit_alignment(4, 0, 0);
        thumb_ = next;
        has_thumb_ |= next;
        if (name == ".thumb_func") {
            thumb_function_ = true;
            function_location_ = statement.location;
        }
    } else if (name == ".thumb_set") {
        auto probe = at;
        auto alias = probe.symbol_name();
        if (!alias) {
            as.error(statement.location, "expected a Thumb function alias");
            return true;
        }
        auto& entry = as.symbol(as.symbol(*alias));
        entry.type = elf::stt_func;
        entry.address_tag = 1;
        statement.name = ".set";
        return false;
    } else if (name == ".cpu" || name == ".arch") {
        CompilerOptions options;
        options.cpu = rest;
        options.tune = "generic";
        if (!normalize_subtarget_options(target_, options, as.diagnostics())) return true;
        if (require_micro_ && !resolved_target_feature(options, "v6-m")) {
            as.error(statement.location, "cannot leave M-profile");
            return true;
        }
        features_.clear();
        for (auto& feature : target_.subtargets->features)
            if (resolved_target_feature(options, feature.name)) features_.emplace(feature.name);
        if (micro()) {
            if (!arm_sections_.empty()) as.error(statement.location, "M-profile has no ARM state");
            thumb_ = has_thumb_ = true;
        }
    } else if (name == ".fpu") {
        for (auto f : {"fpv4-sp-d16", "fpv5-sp-d16", "fpv5-d16", "vfpv2", "vfpv3-d16", "vfpv3", "neon", "neon-fp16", "neon-vfpv4"})
            features_.erase(f);
        if (rest == "fpv4-sp-d16" || rest == "fpv5-sp-d16" || rest == "fpv5-d16") {
            if (!features_.contains("v7e-m"))
                as.error(statement.location, "M-profile FPU requires ARMv7E-M");
            features_.insert(rest);
            features_.insert("vfpv2");
            features_.insert("vfpv3-d16");
        } else if (micro() && rest != "softvfp" && rest != "none")
            as.error(statement.location, "unsupported M-profile FPU");
        else if (rest == "vfpv3-d16" || rest == "vfpv3" || rest == "neon" ||
            rest == "neon-fp16" || rest == "neon-vfpv4") {
            features_.insert("vfpv2");
            features_.insert("vfpv3-d16");
            if (rest != "vfpv3-d16") features_.insert("vfpv3");
            if (rest.starts_with("neon")) features_.insert("neon");
            if (rest == "neon-fp16" || rest == "neon-vfpv4") features_.insert("neon-fp16");
            if (rest == "neon-vfpv4") features_.insert("neon-vfpv4");
        } else if (rest == "vfp" || rest == "vfpv2")
            features_.insert("vfpv2");
        else if (rest != "softvfp" && rest != "none")
            as.error(statement.location, "unknown ARM FPU");
    } else if (name == ".arch_extension") {
        if (features_.contains("v7-m") && rest == "idiv") return true;
        if (((rest == "idiv" || rest == "mp" || rest == "virt") && features_.contains("v7-a")) ||
            (rest == "sec" && features_.contains("v6k")))
            features_.insert(rest);
        else if ((rest == "noidiv" || rest == "nomp" || rest == "nosec" || rest == "novirt") && !micro())
            features_.erase(rest.substr(2));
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
    else if (name == ".inst" || (thumb_ && (name == ".inst.n" || name == ".inst.w"))) {
        mapping(as, thumb_ ? 't' : 'a');
        do {
            auto n = as.parse_absolute(at);
            if (!n) return true;
            as.begin_instruction();
            const auto word = static_cast<std::uint32_t>(*n);
            if (thumb_ && (name == ".inst.n" || (name == ".inst" && word <= 65535))) {
                if (word > 65535) as.error(statement.location, "Thumb halfword out of range");
                as.emit_integer(word, 2);
            } else {
                as.emit_integer(thumb_ ? std::rotl(word, 16) : word, 4);
            }
            if (it_) it_ = (it_ & 7) ? (it_ & 0xe0) | ((it_ << 1) & 31) : 0;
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

bool ArmAssembler::short_range(FixupKind k, std::int64_t n) const {
    if (k == kind(Field::TJump8)) return n >= -252 && n <= 258 && !(n & 1);
    if (k == kind(Field::TJump11)) return n >= -2044 && n <= 2050 && !(n & 1);
    return n >= 4 && n <= 1024 && !(n & 3);
}

bool ArmAssembler::resolve_pc_relative(FixupKind k, const assembler::Symbol& symbol,
                                       std::int64_t displacement) const {
    if (symbol.type != elf::stt_func) return true;
    const auto f = static_cast<Field>(k.value);
    if (f <= Field::Blx) return bool(symbol.address_tag) == (f == Field::Blx);
    // A large function can put a local call outside BL's reach even
    // within the same input section. Let the linker insert a veneer.
    if (f == Field::LegacyLink || f == Field::TLink) {
        const auto reach = 1 << (f == Field::LegacyLink ? 22 : 24);
        if (displacement < 4 - reach || displacement >= 4 + reach) return false;
    }
    if (f >= Field::TJump8 && f <= Field::LegacyBlx)
        return bool(symbol.address_tag) != (f == Field::TBlx || f == Field::LegacyBlx);
    return true;
}

assembler::FixupInfo ArmAssembler::fixup_info(FixupKind k) const {
    const auto f = static_cast<Field>(k.value);
    assembler::FixupInfo info{4, f <= Field::Blx || (f >= Field::LowPc && f <= Field::Adr)};
    if (f == Field::Low) info.difference = kind(Field::LowPc);
    if (f == Field::High) info.difference = kind(Field::HighPc);
    if (f <= Field::Blx) info.absolute_immediate = true;
    if (f >= Field::TJump8 && f <= Field::THigh) {
        info.pc_relative = f <= Field::THighPc;
        info.absolute_immediate = f <= Field::LegacyBlx;
        if (f <= Field::TCompare || f == Field::TAdr8 || f == Field::TLiteral8) info.size = 2;
        if ((f >= Field::TAdr8 && f <= Field::TScaledLiteral) || f == Field::TBlx || f == Field::LegacyBlx)
            info.place_alignment = 4;
        if (f == Field::TLow) info.difference = kind(Field::TLowPc);
        if (f == Field::THigh) info.difference = kind(Field::THighPc);
    }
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
    if (field >= Field::TJump8) {
        if (field >= Field::TLowPc) {
            if (relocated && (n < -32768 || n > 32767)) return fail("MOVW/MOVT relocation addend out of range");
            if (!relocated && (field == Field::THigh || field == Field::THighPc)) bits >>= 16;
            word |= thumb_half_bits(bits);
        } else {
            // For literals and BLX the core has rounded the place down to a word.
            bits -= 4;
            const auto delta = static_cast<std::int32_t>(bits);
            const auto offset = delta < 0 ? 0U - bits : bits;
            if (field <= Field::LegacyBlx && (bits & 1)) return fail("misaligned Thumb branch");
            if (field == Field::TCompare) {
                if (delta == -2 && !relocated)
                    word = 0xbf00;
                else if (delta < 0 || delta > 126 || relocated)
                    return fail("CBZ/CBNZ target out of range");
                else
                    word |= ((bits & 64) << 3) | ((bits & 62) << 2);
            } else if (field == Field::TJump8 || field == Field::TJump11) {
                if (!short_range(fixup.kind, n)) return fail("narrow Thumb branch out of range");
                word |= (bits >> 1) & (field == Field::TJump8 ? 255 : 2047);
            } else if (field == Field::TJump19) {
                if (delta < -(1 << 20) || delta >= (1 << 20)) return fail("conditional Thumb branch out of range");
                word |= thumb_conditional_bits(bits);
            } else if (field <= Field::LegacyBlx) {
                const int limit = 1 << (field >= Field::LegacyLink ? 22 : 24);
                const bool exchange = field == Field::TBlx || field == Field::LegacyBlx;
                if (delta < -limit || delta >= limit || (exchange && (bits & 2)))
                    return fail("Thumb branch target misaligned or out of range");
                word |= thumb_branch_bits(bits);
            } else if (field == Field::TAdr8 || field == Field::TLiteral8) {
                if (!short_range(fixup.kind, n)) return fail("narrow Thumb PC offset misaligned or out of range");
                word |= offset >> 2;
            } else if (field == Field::TAdr12) {
                if (offset > 4095) return fail("Thumb ADR out of range");
                if (delta < 0) word |= 0xa0;
                word |= ((offset >> 1) & 1024) | ((offset & 0x700) << 20) | ((offset & 255) << 16);
            } else {
                if (delta >= 0) word |= 128;
                if (field == Field::TScaledLiteral && offset <= 1020 && !(offset & 3))
                    word |= offset << 14;
                else if (field == Field::TLiteral12 && offset <= 4095)
                    word |= offset << 16;
                else
                    return fail("Thumb literal misaligned or out of range");
            }
        }
    } else if (field >= Field::Low && field <= Field::HighPc) {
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
    if (fixup.kind == data4) return Choice{Abs32, symbol.address_tag != 0};
    if (fixup.kind == data4_pc)
        return Choice{symbol.name == "_GLOBAL_OFFSET_TABLE_" ? BasePrel : Rel32, symbol.address_tag != 0};
    if (fixup.kind == data2) return Choice{Abs16};
    if (fixup.kind == data1) return Choice{Abs8};
    switch (static_cast<Field>(fixup.kind.value)) {
    case Field::TLink:
    case Field::TBlx:
    case Field::LegacyLink:
    case Field::LegacyBlx:
        return Choice{ThumbCall, true};
    case Field::TJump8:
        return Choice{ThumbJump8, true};
    case Field::TJump11:
        return Choice{ThumbJump11, true};
    case Field::TJump19:
        return Choice{ThumbJump19, true};
    case Field::TJump24:
        return Choice{ThumbJump24, true};
    case Field::TLiteral12:
        return Choice{ThumbPc12, true};
    case Field::TLow:
        return Choice{ThumbMovw, true};
    case Field::THigh:
        return Choice{ThumbMovt, true};
    case Field::TLowPc:
        return Choice{ThumbMovwPrel, true};
    case Field::THighPc:
        return Choice{ThumbMovtPrel, true};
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
