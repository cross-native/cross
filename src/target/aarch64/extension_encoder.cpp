// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/extension_encoder.hpp"
#include "target/operand_encoders.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <string_view>

namespace cross::aarch64 {
namespace {

using assembler::Cursor;
using namespace std::string_view_literals;

struct ExtensionOperand {
    std::string_view kind;
    int minimum, maximum, divisor, origin;
};
struct Slice {
    unsigned operand, shift, width, low;
};
struct ExtensionLayout {
    std::string_view syntax;
    std::array<ExtensionOperand, 7> operands;
    std::array<Slice, 6> slices;
    std::array<std::pair<unsigned, unsigned>, 1> ties;
};
struct MovprfxForm {
    // A zero element means the instruction has no eligible destination.
    unsigned char element, predicate, sources;
    bool prefix;
};
struct ExtensionForm {
    std::string_view name, features;
    std::uint32_t word;
    unsigned layout;
    MovprfxForm movprfx;
};
#include "target/aarch64/extension_table.inc"

bool word_char(char ch) {
    return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_';
}

int decimal(std::string_view text) {
    int value = -1;
    auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end ? value : -1;
}

// Take tokens without folding the case of expressions and symbol names.
bool take(Cursor& cursor, std::string_view text) {
    cursor.skip_space();
    const auto input = cursor.rest();
    if (input.size() < text.size()) return false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(input[i])) != text[i]) return false;
    }
    cursor.set_position(cursor.position() + text.size());
    return true;
}

std::string_view word(Cursor& cursor) {
    cursor.skip_space();
    const auto text = cursor.rest();
    std::size_t count = 0;
    while (count < text.size() && word_char(text[count])) ++count;
    cursor.set_position(cursor.position() + count);
    return text.substr(0, count);
}

std::optional<int> numbered(Cursor& cursor, std::string_view prefix) {
    cursor.skip_space();
    const auto start = cursor.position();
    if (!take(cursor, prefix)) return {};
    const auto rest = cursor.rest();
    const auto end = rest.find_first_not_of("0123456789");
    const auto digits = rest.substr(0, end);
    const auto number = decimal(digits);
    if (number < 0 || (digits.size() > 1 && digits.front() == '0')) {
        cursor.set_position(start);
        return {};
    }
    cursor.set_position(cursor.position() + digits.size());
    return number;
}

using RegisterLookup = std::function<std::optional<unsigned>(std::string_view, std::string_view)>;

std::optional<int> vector_register(Cursor& cursor, std::string_view kind, const RegisterLookup& lookup) {
    if (auto num = numbered(cursor, kind)) return num;
    if (auto num = lookup(kind, word(cursor))) return static_cast<int>(*num);
    return {};
}

std::optional<int> register_list(Cursor& cursor, std::string_view kind, const RegisterLookup& lookup) {
    const auto bank = kind.substr(0, 1);
    const int count = kind[5] - '0';
    const auto suffix = kind.substr(6, 1);
    const int stride = decimal(kind.substr(7));
    const int limit = bank == "p" ? 16 : 32;
    const auto read = [&]() -> std::optional<int> {
        auto number = vector_register(cursor, bank, lookup);
        if (!number || *number >= limit || !take(cursor, ".") || !take(cursor, suffix)) return {};
        return number;
    };
    if (!take(cursor, "{")) return {};
    const auto first = read();
    if (!first) return {};
    if (count > 1 && take(cursor, "-")) {
        if (stride != 1 || read() != (*first + count - 1) % limit) return {};
    } else {
        for (int i = 1; i < count; ++i) {
            if (!take(cursor, ",") || read() != (*first + i * stride) % limit) return {};
        }
    }
    if (!take(cursor, "}")) return {};
    if (stride == 1) return first;
    if ((*first & 15) >= stride) return {};
    return (*first / 16) * stride + (*first % 16);
}

std::optional<int> tile_mask(Cursor& cursor) {
    if (!take(cursor, "{")) return {};
    if (take(cursor, "}")) return 0;
    auto all = cursor;
    if (take(all, "za") && take(all, "}")) {
        cursor = all;
        return 255;
    }
    int mask = 0;
    char arrangement = 0;
    do {
        auto tile = numbered(cursor, "za");
        if (!tile || !take(cursor, ".")) return {};
        auto size = word(cursor);
        if (size.size() != 1) return {};
        char ch = static_cast<char>(std::tolower(static_cast<unsigned char>(size[0])));
        auto log = "bhsd"sv.find(ch);
        if (log == std::string_view::npos || (arrangement && arrangement != ch)) return {};
        arrangement = ch;
        const int count = 1 << log;
        if (*tile >= count) return {};
        for (int i = *tile; i < 8; i += count) mask |= 1 << i;
    } while (take(cursor, ","));
    return take(cursor, "}") ? std::optional<int>(mask) : std::nullopt;
}

constexpr std::array patterns{"pow2"sv, "vl1"sv, "vl2"sv, "vl3"sv, "vl4"sv, "vl5"sv,
    "vl6"sv, "vl7"sv, "vl8"sv, "vl16"sv, "vl32"sv, "vl64"sv, "vl128"sv, "vl256"sv};
constexpr std::array prefetch{"pldl1keep"sv, "pldl1strm"sv, "pldl2keep"sv, "pldl2strm"sv,
    "pldl3keep"sv, "pldl3strm"sv, ""sv, ""sv, "pstl1keep"sv, "pstl1strm"sv,
    "pstl2keep"sv, "pstl2strm"sv, "pstl3keep"sv, "pstl3strm"sv};

std::optional<int> named(Cursor& cursor, std::string_view kind) {
    auto probe = cursor;
    auto token = word(probe);
    std::string name(token);
    for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (name.empty()) return {};
    const auto lookup = [&](const auto& names) -> std::optional<int> {
        auto at = std::find(names.begin(), names.end(), name);
        if (at == names.end()) return {};
        return static_cast<int>(at - names.begin());
    };
    std::optional<int> value;
    if (kind == "pattern") {
        value = lookup(patterns);
        if (name == "mul4") value = 29;
        if (name == "mul3") value = 30;
        if (name == "all") value = 31;
    } else if (kind == "prf") value = lookup(prefetch);
    else if (name == "vlx2" || name == "vlx4") value = name == "vlx4";
    if (value) cursor = probe;
    return value;
}

struct Value {
    std::int64_t number{};
    std::string_view expression;
    SourceLocation location{};
    bool shifted{};
};

// Capture expressions during probing. Evaluate only after the complete syntax
// matches, so a register or address in a different form creates no fixup.
bool read_value(Cursor& c, const ExtensionOperand& op, Value& v,
                const std::function<std::optional<unsigned>(std::string_view, std::string_view)>& lookup) {
    const auto kind = op.kind;
    c.skip_space();
    v.location = c.location();
    std::optional<int> number;
    if (kind.find("list") != std::string_view::npos) number = register_list(c, kind, lookup);
    else if (kind == "tiles") number = tile_mask(c);
    else if (kind == "z" || kind == "p" || kind == "pn" || kind == "za")
        number = vector_register(c, kind, lookup);
    else if (kind == "p_or_pn") {
        auto probe = c;
        number = vector_register(probe, "pn", lookup);
        if (number) c = probe;
        else number = vector_register(c, "p", lookup);
    } else if (kind == "xsp" || kind == "wsp" || (kind.size() == 1 && kind != "z")) {
        if (auto reg = lookup(kind, word(c))) number = static_cast<int>(*reg);
    } else if (kind.starts_with("range")) {
        auto first = decimal(word(c));
        if (first < op.minimum || first > op.maximum || !take(c, ":") ||
            decimal(word(c)) != first + op.divisor - 1) return false;
        number = first;
    } else {
        if (kind == "pattern" || kind == "prf" || kind == "vl") number = named(c, kind);
        if (!number) {
            if (kind == "vl") return false;
            if (kind != "lane") (void)take(c, "#");
            c.skip_space();
            const auto rest = c.rest();
            auto count = rest.find_first_of(",]}!");
            auto text = rest.substr(0, count);
            while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
            if (text.empty() || text.find_first_of("[{/:") != std::string_view::npos) return false;
            v.expression = text;
            c.set_position(c.position() + text.size());
            if (kind.starts_with("sbyte") || kind.starts_with("ubyte")) {
                auto shift = c;
                if (take(shift, ",") && take(shift, "lsl")) {
                    (void)take(shift, "#");
                    auto amount = decimal(word(shift));
                    if (amount != 0 && amount != 8) return false;
                    v.shifted = amount == 8;
                    c = shift;
                }
            }
            return true;
        }
    }
    if (!number || *number < op.minimum || *number > op.maximum ||
        (*number - op.origin) % op.divisor != 0) return false;
    v.number = (*number - op.origin) / op.divisor;
    return true;
}

bool match_syntax(const ExtensionLayout& layout, Cursor c, std::array<Value, 7>& values,
                  const std::function<std::optional<unsigned>(std::string_view, std::string_view)>& lookup) {
    std::array<bool, 7> seen{};
    for (auto pattern = layout.syntax; !pattern.empty();) {
        if (pattern.front() == '%') {
            const auto i = static_cast<unsigned>(pattern[1] - '0');
            Value v;
            if (!read_value(c, layout.operands[i], v, lookup)) return false;
            if (seen[i] && (v.number != values[i].number || v.expression != values[i].expression)) return false;
            seen[i] = true;
            values[i] = v;
            pattern.remove_prefix(2);
        } else if (pattern.front() == ' ') {
            if (c.rest().empty() || !std::isspace(static_cast<unsigned char>(c.rest().front()))) return false;
            c.skip_space();
            pattern.remove_prefix(1);
        } else {
            std::size_t n = 1;
            if (word_char(pattern.front()))
                while (n < pattern.size() && word_char(pattern[n])) ++n;
            if (!take(c, pattern.substr(0, n))) return false;
            pattern.remove_prefix(n);
        }
    }
    return c.at_end();
}

std::optional<int> floating_operand(std::string_view kind, std::string_view text) {
    const bool negative = text.starts_with('-');
    if (negative) text.remove_prefix(1);
    const bool hex = text.starts_with("0x") || text.starts_with("0X");
    if (hex) text.remove_prefix(2);
    const auto end = text.data() + text.size();
    if (hex && text.find_first_of(".pP") == text.npos) {
        // An integer in hexadecimal spells the encoded eight-bit immediate.
        unsigned imm{};
        auto result = std::from_chars(text.data(), end, imm, 16);
        if (negative || result.ec != std::errc{} || result.ptr != end || imm > 255) return {};
        if (kind == "fp8") return static_cast<int>(imm);
        if (imm == 0x60 && (kind == "half_one" || kind == "half_two")) return 0;
        if (imm == 0x70 && (kind == "half_one" || kind == "zero_one")) return 1;
        if (imm == 0 && kind == "half_two") return 1;
        return {};
    }
    double value{};
    auto result = std::from_chars(text.data(), end, value,
                                  hex ? std::chars_format::hex : std::chars_format::general);
    if (result.ec != std::errc{} || result.ptr != end) return {};
    if (kind == "fp8") return encoders::fp8(negative ? -value : value);
    if (negative) return {};
    // The two choices in an arithmetic immediate are exact. Each is zero
    // or has a single nonzero significand digit in decimal or hexadecimal.
    auto digits = text.substr(0, text.find_first_of(hex ? "pP" : "eE"));
    auto digit = digits.find_first_not_of("0.");
    if (digit != digits.npos && digits.find_first_not_of("0.", digit + 1) != digits.npos) return {};
    if (kind == "fpzero") {
        if (value == 0 && digit == digits.npos && text.find('.') != text.npos) return 0;
        return {};
    }
    if (value == (kind == "zero_one" ? 0.0 : 0.5)) return 0;
    if (value == (kind == "half_two" ? 2.0 : 1.0)) return 1;
    return {};
}

std::optional<std::int64_t> effective_value(assembler::Assembler& as, const ExtensionOperand& op,
                                             const Value& v, ExtensionEncoding& encoding) {
    if (v.expression.empty()) return v.number;
    const auto k = op.kind;
    if (k == "fp8" || k == "fpzero" || k == "half_one" || k == "half_two" || k == "zero_one") {
        return floating_operand(k, v.expression);
    }
    // A register in a trial immediate form is not an expression operand.
    if (v.expression.find('.') != std::string_view::npos && k != "pc" &&
        (v.expression.front() == 'z' || v.expression.front() == 'p')) return {};
    Cursor expression(v.expression, v.location);
    auto id = as.parse_expression(expression);
    if (!id || !expression.at_end()) return {};
    auto known = as.absolute_now(*id);
    if (!known) {
        if (k != "pc") return {};
        encoding.pc_target = *id;
        return 0;
    }
    auto number = *known;
    if (k.find("mask") != std::string_view::npos) {
        const bool invert = k.starts_with("not");
        unsigned bits = static_cast<unsigned>(decimal(k.substr(invert ? 7 : 4)));
        auto value = static_cast<std::uint64_t>(number);
        if (bits < 64) {
            auto mask = (1ULL << bits) - 1;
            if (value > mask && (value | mask) != ~0ULL) return {};
            value &= mask;
            for (auto width = bits; width < 64; width *= 2) value |= value << width;
        }
        return encoders::bitmask(invert ? ~value : value, 64);
    }
    if (k.starts_with("sbyte") || k.starts_with("ubyte")) {
        const bool sign = k.front() == 's';
        unsigned bits = static_cast<unsigned>(decimal(k.substr(5)));
        if (sign && bits < 64) {
            const auto mask = (1ULL << bits) - 1;
            auto raw = static_cast<std::uint64_t>(number);
            if ((raw & ~mask) != 0 && (raw | mask) != ~0ULL) return {};
            // Interpret the bit pattern at the destination element width.
            // Shifting an explicitly written byte happens before truncation.
            if (v.shifted) {
                if (number < -256 || number > 255) return {};
                raw <<= 8;
            }
            raw &= mask;
            number = static_cast<std::int64_t>(raw ^ (1ULL << (bits - 1))) - (1LL << (bits - 1));
            if (v.shifted) number /= 256;
        }
        bool shifted = v.shifted;
        int min = sign ? -128 : 0, max = sign ? 127 : 255;
        if (!shifted && (number < min || number > max) && number % 256 == 0) {
            shifted = true;
            number /= 256;
        }
        if ((shifted && bits == 8) || number < min || number > max) return {};
        return (number & 255) | (shifted ? 256 : 0);
    }
    if (number < op.minimum || number > op.maximum || (number - op.origin) % op.divisor) return {};
    return (number - op.origin) / op.divisor;
}

bool available(std::string_view alternatives, const std::function<bool(std::string_view)>& enabled) {
    if (alternatives.empty()) return true;
    while (!alternatives.empty()) {
        auto end = alternatives.find('|');
        auto terms = alternatives.substr(0, end);
        bool all = true;
        while (!terms.empty()) {
            auto next = terms.find('&');
            all &= enabled(terms.substr(0, next));
            if (next == terms.npos) break;
            terms.remove_prefix(next + 1);
        }
        if (all) return true;
        if (end == alternatives.npos) break;
        alternatives.remove_prefix(end + 1);
    }
    return false;
}

auto first_form(std::string_view mnemonic) {
    return std::lower_bound(std::begin(extension_forms), std::end(extension_forms), mnemonic,
        [](const auto& form, auto name) { return form.name < name; });
}

} // namespace

bool has_extension_mnemonic(std::string_view mnemonic) {
    auto found = first_form(mnemonic);
    return found != std::end(extension_forms) && found->name == mnemonic;
}

std::optional<ExtensionEncoding> encode_extension(
    assembler::Assembler& as, std::string_view mnemonic, Cursor cursor,
    const std::function<bool(std::string_view)>& enabled,
    const std::function<std::optional<unsigned>(std::string_view, std::string_view)>& lookup) {
    auto first = first_form(mnemonic);
    std::string_view missing;
    for (auto it = first; it != std::end(extension_forms) && it->name == mnemonic; ++it) {
        const auto& layout = extension_layouts[it->layout];
        std::array<Value, 7> values{};
        if (!match_syntax(layout, cursor, values, lookup)) continue;
        ExtensionEncoding result{};
        result.word = it->word;
        bool fits = true;
        for (std::size_t i = 0; i < values.size() && !layout.operands[i].kind.empty(); ++i) {
            auto value = effective_value(as, layout.operands[i], values[i], result);
            if (!value) { fits = false; break; }
            values[i].number = *value;
        }
        for (auto [a, b] : layout.ties) fits &= values[a].number == values[b].number;
        if (!fits) continue;
        if (!available(it->features, enabled)) { missing = it->features; continue; }
        for (auto field : layout.slices) {
            if (!field.width) break;
            auto value = static_cast<std::uint32_t>(values[field.operand].number) >> field.low;
            result.word |= (value & ((1U << field.width) - 1)) << field.shift;
        }
        const auto& prefix = it->movprfx;
        if (prefix.element) {
            bool overlap = false;
            for (unsigned i = 1; i < values.size(); ++i) {
                if (prefix.sources & (1U << i)) overlap |= values[i].number == values[0].number;
            }
            result.movprfx = MovprfxUse{static_cast<unsigned>(values[0].number),
                prefix.predicate ? static_cast<int>(values[prefix.predicate - 1].number) : -1,
                prefix.element, prefix.prefix, overlap};
        }
        return result;
    }
    if (!missing.empty()) as.error(cursor.location(), "instruction '" + std::string(mnemonic) +
                                    "' requires " + std::string(missing));
    return {};
}

} // namespace cross::aarch64
