// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/model.hpp"
#include "model/model_image.hpp"
#include "model/inheritance.hpp"
#include "model/model_syntax.hpp"

#include "common/builtin_type.hpp"
#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "common/utf8.hpp"
#include "target/target.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cctype>
#include <deque>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

namespace cross {

struct ModelDocument {
    std::vector<AbiEntry> abis;
    std::vector<ManglingEntry> manglings;
    std::vector<OptimizationEntry> optimizations;
    std::vector<ProfileEntry> profiles;
    std::vector<UnwindEntry> unwinds;
    std::vector<DebugEntry> debugs;
    std::vector<CpuEntry> cpus;
    std::vector<DataBaseEntry> data_bases;
    std::vector<InitTableEntry> init_tables;
    std::vector<AddressSpaceEntry> address_spaces;
    std::vector<ModelInstruction> instructions;
};

struct IndexedModel {
    std::string text;
    std::string origin;
    std::vector<ModelEntrySource> entries;
    const ShippedModelSource* instruction_catalog{};
    std::vector<std::size_t> replacements{};
    bool may_inherit_or_replace{};
};

namespace {

enum class ModelTokenKind {
    End,
    Identifier,
    String,
    Integer,
    LeftBrace,
    RightBrace,
    LeftBracket,
    RightBracket,
    LeftParen,
    RightParen,
    Equal,
    Comma,
    Semicolon,
    Invalid,
};

struct ModelToken {
    ModelTokenKind kind{ModelTokenKind::Invalid};
    // An input slice, or the lexer's decoded string until the next token.
    std::string_view text;
    unsigned line{1};
};

// ASCII classes; model files are ASCII outside strings and comments.
constexpr bool model_digit(char ch) { return ch >= '0' && ch <= '9'; }
constexpr bool model_letter(char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}
constexpr bool model_space(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' ||
           ch == '\v' || ch == '\f';
}

class ModelLexer {
public:
    explicit ModelLexer(std::string_view input, unsigned line = 1)
        : input_(input), line_(line) {}

    [[nodiscard]] std::size_t offset() const { return offset_; }
    [[nodiscard]] std::size_t token_offset() const { return token_offset_; }

    [[nodiscard]] std::string through_token(std::size_t start) const {
        return std::string(input_.substr(start, offset_ - start));
    }

    // Skip the rest of a block without allocating tokens for its contents.
    std::size_t skip_block() {
        std::size_t properties = 0;
        unsigned depth = 1;
        while (offset_ < input_.size() && depth != 0) {
            const char ch = input_[offset_++];
            if (ch == '\n') ++line_;
            else if (ch == ';' && depth == 1) ++properties;
            else if (ch == '#' || (ch == '/' && offset_ < input_.size() && input_[offset_] == '/')) {
                while (offset_ < input_.size() && input_[offset_] != '\n') ++offset_;
            } else if (ch == '{') ++depth;
            else if (ch == '}') --depth;
            else if (ch == '"') {
                while (offset_ < input_.size()) {
                    const char item = input_[offset_++];
                    if (item == '\n') ++line_;
                    if (item == '"') break;
                    if (item == '\\' && offset_ < input_.size()) {
                        if (input_[offset_++] == '\n') ++line_;
                    }
                }
            }
        }
        return properties;
    }

    ModelToken next() {
        skip_trivia();
        token_offset_ = offset_;
        const unsigned line = line_;
        if (offset_ == input_.size()) return {ModelTokenKind::End, {}, line};
        const char ch = input_[offset_];
        switch (ch) {
        // Punctuation carries no text.
        case '{': ++offset_; return {ModelTokenKind::LeftBrace, {}, line};
        case '}': ++offset_; return {ModelTokenKind::RightBrace, {}, line};
        case '[': ++offset_; return {ModelTokenKind::LeftBracket, {}, line};
        case ']': ++offset_; return {ModelTokenKind::RightBracket, {}, line};
        case '(': ++offset_; return {ModelTokenKind::LeftParen, {}, line};
        case ')': ++offset_; return {ModelTokenKind::RightParen, {}, line};
        case '=': ++offset_; return {ModelTokenKind::Equal, {}, line};
        case ',': ++offset_; return {ModelTokenKind::Comma, {}, line};
        case ';': ++offset_; return {ModelTokenKind::Semicolon, {}, line};
        case '"': return string();
        default: break;
        }
        const bool negative = ch == '-' && offset_ + 1 < input_.size() &&
                              model_digit(input_[offset_ + 1]);
        if (negative || model_digit(ch)) {
            const auto begin = offset_++;
            while (offset_ < input_.size() && model_digit(input_[offset_])) {
                ++offset_;
            }
            return {ModelTokenKind::Integer,
                    input_.substr(begin, offset_ - begin), line};
        }
        if (model_letter(ch) || ch == '_') {
            const auto begin = offset_++;
            while (offset_ < input_.size()) {
                const char item = input_[offset_];
                if (!model_letter(item) && !model_digit(item) && item != '_' &&
                    item != '-' && item != '.') {
                    break;
                }
                ++offset_;
            }
            return {ModelTokenKind::Identifier,
                    input_.substr(begin, offset_ - begin), line};
        }
        ++offset_;
        return {ModelTokenKind::Invalid, input_.substr(offset_ - 1, 1), line};
    }

private:
    void skip_trivia() {
        for (;;) {
            while (offset_ < input_.size() && model_space(input_[offset_])) {
                if (input_[offset_++] == '\n') ++line_;
            }
            if (offset_ < input_.size() && input_[offset_] == '#') {
                while (offset_ < input_.size() && input_[offset_] != '\n') {
                    ++offset_;
                }
                continue;
            }
            if (offset_ + 1 < input_.size() && input_[offset_] == '/' &&
                input_[offset_ + 1] == '/') {
                offset_ += 2;
                while (offset_ < input_.size() && input_[offset_] != '\n') {
                    ++offset_;
                }
                continue;
            }
            return;
        }
    }

    ModelToken string() {
        const unsigned line = line_;
        ++offset_;
        const auto begin = offset_;
        auto end = begin;
        while (end < input_.size() && input_[end] != '"' &&
               input_[end] != '\\' && input_[end] != '\n') ++end;
        if (end < input_.size() && input_[end] == '"') {
            offset_ = end + 1;
            return {ModelTokenKind::String,
                    input_.substr(begin, end - begin), line};
        }
        decoded_.clear();
        while (offset_ < input_.size() && input_[offset_] != '"') {
            char ch = input_[offset_++];
            if (ch == '\n') {
                ++line_;
                return {ModelTokenKind::Invalid,
                        "newline in model string", line};
            }
            if (ch != '\\') {
                decoded_.push_back(ch);
                continue;
            }
            if (offset_ == input_.size()) {
                return {ModelTokenKind::Invalid,
                        "unterminated model string", line};
            }
            ch = input_[offset_++];
            switch (ch) {
            case 'n': decoded_.push_back('\n'); break;
            case 'r': decoded_.push_back('\r'); break;
            case 't': decoded_.push_back('\t'); break;
            case '\\': decoded_.push_back('\\'); break;
            case '"': decoded_.push_back('"'); break;
            default:
                return {ModelTokenKind::Invalid,
                        "unsupported model string escape", line};
            }
        }
        if (offset_ == input_.size()) {
            return {ModelTokenKind::Invalid, "unterminated model string", line};
        }
        ++offset_;
        return {ModelTokenKind::String, decoded_, line};
    }

    std::string_view input_;
    std::string decoded_;
    std::size_t offset_{};
    std::size_t token_offset_{};
    unsigned line_{1};
};

bool validate_model_text(const IndexedModel& source, Diagnostics& diagnostics) {
    const auto offset = invalid_utf8_offset(source.text);
    if (offset == std::string_view::npos) return true;
    const auto text = std::string_view(source.text).substr(0, offset);
    const auto line = 1 + std::ranges::count(text, '\n');
    const auto column = text.size() - text.rfind('\n');
    diagnostics.file_error(source.origin + ':' + std::to_string(line) + ':' +
                           std::to_string(column), "model file is not valid UTF-8");
    return false;
}

// Read declaration boundaries and architecture/name metadata. Full parsing
// diagnoses malformed headers and properties in the selected declarations.
void index_model(IndexedModel& source, bool user_file = false) {
    const std::string_view text = source.text;
    const bool may_replace = text.find("replaces") != text.npos;
    const bool scan_replacements = user_file || may_replace;
    source.may_inherit_or_replace = may_replace || text.find("inherits") != text.npos;
    ModelLexer lexer(text);
    auto& entries = source.entries;
    for (;;) {
        const auto domain = lexer.next();
        if (domain.kind == ModelTokenKind::End) break;
        ModelEntrySource entry;
        entry.offset = lexer.token_offset();
        entry.line = domain.line;
        entry.domain = domain.text;
        const auto name = lexer.next();
        entry.name = name.text;
        if (domain.kind != ModelTokenKind::Identifier ||
            name.kind != ModelTokenKind::String ||
            lexer.next().kind != ModelTokenKind::LeftBrace) {
            entry.size = text.size() - entry.offset;
            entries.push_back(std::move(entry));
            break;
        }
        const bool abi = entry.domain == "abi";
        if (scan_replacements || abi || entry.domain == "cpu" || entry.domain == "instruction") {
            for (;;) {
                const auto token = lexer.next();
                if (token.kind == ModelTokenKind::End ||
                    token.kind == ModelTokenKind::RightBrace) break;
                if (token.kind == ModelTokenKind::LeftBrace) {
                    lexer.skip_block();
                    continue;
                }
                if (token.kind == ModelTokenKind::Semicolon) ++entry.property_count;
                if (abi && token.kind == ModelTokenKind::Identifier && token.text == "remove") {
                    const auto removed = lexer.next();
                    if (removed.text == "aliases") entry.explicit_aliases = true;
                    if (removed.text == "address_bits") entry.address_bits = 0;
                    if (removed.text == "function_selectable") entry.explicit_function_selectable = true;
                    continue;
                }
                if (token.kind != ModelTokenKind::Identifier ||
                    (token.text != "architecture" && token.text != "aliases" &&
                     token.text != "function_selectable" && token.text != "inherits" &&
                     token.text != "address_bits" && token.text != "replaces")) continue;
                if (lexer.next().kind != ModelTokenKind::Equal) continue;
                auto value = lexer.next();
                if ((abi || entry.domain == "cpu" || entry.domain == "instruction") &&
                    token.text == "architecture" &&
                    (value.kind == ModelTokenKind::String || value.kind == ModelTokenKind::Identifier)) {
                    entry.architecture = value.text;
                    if (!abi && !scan_replacements) {
                        entry.property_count += lexer.skip_block();
                        break;
                    }
                } else if (token.text == "replaces") {
                    entry.replaces = value.kind == ModelTokenKind::Identifier && value.text == "true";
                } else if (token.text == "address_bits" && value.kind == ModelTokenKind::Integer) {
                    unsigned width{};
                    if (std::from_chars(value.text.data(), value.text.data() + value.text.size(), width).ec == std::errc{})
                        entry.address_bits = width;
                } else if (abi && (token.text == "aliases" || token.text == "inherits")) {
                    if (token.text == "aliases") entry.explicit_aliases = true;
                    auto& names = token.text == "aliases" ? entry.aliases : entry.inherits;
                    if (value.kind == ModelTokenKind::String || value.kind == ModelTokenKind::Identifier) {
                        names.emplace_back(value.text);
                    } else if (value.kind == ModelTokenKind::LeftBracket) {
                        while ((value = lexer.next()).kind == ModelTokenKind::String ||
                               value.kind == ModelTokenKind::Identifier) {
                            names.emplace_back(value.text);
                            if (lexer.next().kind != ModelTokenKind::Comma) break;
                        }
                    }
                } else if (abi && token.text == "function_selectable") {
                    entry.explicit_function_selectable = true;
                    entry.function_selectable = value.text == "true";
                }
            }
        } else {
            entry.property_count = lexer.skip_block();
        }
        if (entry.replaces) source.replacements.push_back(entries.size());
        entry.size = lexer.offset() - entry.offset;
        entries.push_back(std::move(entry));
    }
}

bool indexed_name(const ModelEntrySource& entry, std::string_view name) {
    return entry.name == name ||
           std::find(entry.aliases.begin(), entry.aliases.end(), name) != entry.aliases.end();
}

bool indexed_abi(std::span<const IndexedModel> sources, std::string_view architecture,
                 std::string_view name, bool function_selectable = false) {
    for (const auto& source : sources) {
        if (source.instruction_catalog) continue;
        for (const auto& entry : source.entries) {
            if (!entry.superseded && entry.domain == "abi" &&
                (architecture.empty() || entry.architecture == architecture) &&
                (!function_selectable || entry.function_selectable) && indexed_name(entry, name)) {
                return true;
            }
        }
    }
    return false;
}

// References to CPUs of other architectures only need their indexed names.
// Their feature modifiers are checked when that architecture is loaded.
bool indexed_cpu(std::span<const IndexedModel> sources, std::string_view architecture,
                 std::string_view name, bool modifiers) {
    for (const auto& source : sources) {
        if (source.instruction_catalog) continue;
        for (const auto& entry : source.entries) {
            if (entry.domain != "cpu" || entry.architecture != architecture) continue;
            if (entry.name == name ||
                (modifiers && name.starts_with(entry.name + '+'))) return true;
        }
    }
    return false;
}

// The address widths of the objects that the triples of `architecture`
// produce, in increasing order.
std::vector<unsigned> triple_address_widths(std::string_view architecture) {
    std::vector<unsigned> result;
    for (const auto* target : all_targets()) {
        if (target->architecture != architecture) continue;
        for (const auto& prefix : target->triple_prefixes) {
            if (std::find(result.begin(), result.end(), prefix.address_bits) ==
                result.end()) {
                result.push_back(prefix.address_bits);
            }
        }
    }
    std::sort(result.begin(), result.end());
    return result;
}

// The size and alignment in bytes of a variadic-state type: a builtin
// scalar type, or a builtin type followed by one or more `*`.
std::optional<std::pair<unsigned, unsigned>> variadic_state_layout(
    std::string_view type, unsigned address_bits,
    const TargetDataLayout& layout) {
    bool pointer{};
    while (type.ends_with('*')) {
        pointer = true;
        type.remove_suffix(1);
    }
    const auto kind = builtin_kind(type);
    if (!kind) return std::nullopt;
    const auto size = pointer ? std::optional<std::uint64_t>(
                                    (address_bits + 7U) / 8U)
                              : builtin_storage_size(*kind, address_bits,
                                                     layout.f80_storage_bytes);
    if (!size) return std::nullopt;
    const auto alignment = natural_storage_alignment(
        *size, !pointer && *kind == BuiltinType::F80,
        layout.natural_alignment_limit, layout.f80_alignment);
    return std::pair{static_cast<unsigned>(*size),
                     static_cast<unsigned>(alignment)};
}

// Why a cpu's or an ABI's features are invalid, or nothing: each must be a
// target feature, listed once, and none may conflict with another or with
// what another enables.
std::optional<std::string> feature_problem(
    const TargetInfo& target, const std::vector<std::string>& features,
    std::string_view entry = "cpu") {
    const auto& table = target.subtargets->features;
    // The index of a feature, or the table size.
    const auto find = [&](std::string_view name) {
        return static_cast<std::size_t>(
            std::find_if(table.begin(), table.end(),
                         [&](const SubtargetFeature& feature) {
                             return feature.name == name;
                         }) -
            table.begin());
    };
    std::vector<bool> enabled(table.size());
    std::vector<std::string_view> pending;
    for (const auto& name : features) {
        if (find(name) == table.size()) {
            return "unknown " + std::string(target.architecture) +
                   " feature '" + name + "'";
        }
        if (std::count(features.begin(), features.end(), name) > 1) {
            return std::string(entry) + " features list '" + name + "' twice";
        }
        pending.push_back(name);
    }
    while (!pending.empty()) {
        const auto index = find(pending.back());
        pending.pop_back();
        if (index == table.size() || enabled[index]) continue;
        enabled[index] = true;
        pending.insert(pending.end(), table[index].prerequisites.begin(),
                       table[index].prerequisites.end());
        pending.insert(pending.end(), table[index].implies.begin(),
                       table[index].implies.end());
    }
    for (std::size_t index = 0; index < table.size(); ++index) {
        if (!enabled[index]) continue;
        for (const auto conflict : table[index].conflicts) {
            const auto other = find(conflict);
            if (other != table.size() && enabled[other]) {
                return std::string(entry) + " features '" +
                       std::string(table[index].name) + "' and '" +
                       std::string(conflict) + "' conflict";
            }
        }
    }
    return std::nullopt;
}

// Whether `name` is a target extension that `cc --print-features` lists.
bool target_extension(const TargetInfo& target, std::string_view name) {
    const auto& features = target.subtargets->features;
    return std::any_of(features.begin(), features.end(),
                       [&](const SubtargetFeature& feature) {
                           return feature.selectable && feature.name == name;
                       });
}

// Instruction costs are cycle counts that cost sums must not overflow.
constexpr unsigned max_cpu_cost = 65535;

class ModelParser {
public:
    ModelParser(std::string_view text, const std::string& origin,
                std::span<const ModelEntrySource* const> entries)
        : text_(text), entries_(entries), lexer_(text), origin_(origin) {}

    std::optional<std::vector<std::shared_ptr<ModelDeclaration>>> parse(bool may_inherit_or_replace) {
        std::vector<std::shared_ptr<ModelDeclaration>> result;
        result.reserve(entries_.size());
        while (error_.empty() && next_entry_ < entries_.size()) {
            const auto& source = *entries_[next_entry_++];
            lexer_ = ModelLexer(text_.substr(source.offset, source.size), source.line);
            advance();
            if (current_.kind != ModelTokenKind::Identifier) {
                fail(current_.line,
                     "expected model domain: abi, mangling, optimization, "
                     "profile, debug, unwind, cpu, data_base, init_table, address_space, or "
                     "instruction");
                break;
            }
            const auto domain = current_.text;
            const auto line = current_.line;
            advance();
            if (domain != "abi" && domain != "mangling" &&
                domain != "optimization" && domain != "profile" &&
                domain != "debug" && domain != "unwind" && domain != "cpu" &&
                domain != "data_base" && domain != "init_table" &&
                domain != "instruction" && domain != "address_space") {
                fail(line, "unknown model domain '" + std::string(domain) + "'");
                break;
            }
            if (current_.kind != ModelTokenKind::String) {
                fail(current_.line, "expected quoted model entry name");
                break;
            }
            std::string name(current_.text);
            advance();
            if (!expect(ModelTokenKind::LeftBrace, "'{' after model entry name")) {
                break;
            }
            auto entry = std::make_shared<ModelDeclaration>();
            entry->domain = domain;
            entry->canonical_name = std::move(name);
            entry->origin = origin_;
            entry->offset = source.offset;
            entry->architecture = source.architecture;
            entry->line = line;
            // Counted terminators are a capacity hint, including on malformed input.
            if (domain != "mangling" && source.property_count <= 64)
                entry->body.properties.reserve(source.property_count);
            if (!parse_declaration(*entry, may_inherit_or_replace)) {
                error_ += " in " + entry->description();
                break;
            }
            result.push_back(std::move(entry));
        }
        if (!error_.empty()) return std::nullopt;
        return result;
    }

    bool finish(ModelDocument& document, const ModelDeclaration& entry) {
        const auto& body = entry.resolved_body();
        const auto& name = entry.canonical_name;
        const auto& properties = body.properties;
        const auto line = entry.line;
        const auto add = [&](auto& entries, auto value) {
            if (value) {
                value->source = position(line);
                entries.push_back(std::move(*value));
            }
        };
        if (entry.domain == "profile") {
            add(document.profiles, make_profile(name, properties, line));
        } else if (entry.domain == "abi") {
            if (auto abis = make_abi(name, properties, body.blocks, line)) {
                for (auto& abi : *abis) {
                    abi.source = position(line);
                    document.abis.push_back(std::move(abi));
                }
            }
        } else if (entry.domain == "cpu") {
            auto cpu = finish_cpu(name, body, line);
            if (cpu) {
                cpu->inherits = entry.inherits;
                const auto& first = entry.first_definition();
                cpu->first_source = first.origin + ':' + std::to_string(first.line);
                cpu->first_inherits = first.inherits;
            }
            add(document.cpus, std::move(cpu));
        } else if (entry.domain == "optimization") {
            auto preset = make_optimization(name, properties, line);
            if (preset) preset->inherits = entry.inherits;
            add(document.optimizations, std::move(preset));
        } else if (entry.domain == "mangling") {
            add(document.manglings, make_mangling(name, line, *body.mangling));
        } else if (entry.domain == "unwind") {
            add(document.unwinds, make_unwind(name, properties, body.blocks.fields, line));
        } else if (entry.domain == "debug") {
            add(document.debugs, make_debug(name, properties, line));
        } else if (entry.domain == "data_base") {
            add(document.data_bases, make_data_base(name, properties, line));
        } else if (entry.domain == "address_space") {
            add(document.address_spaces, make_address_space(name, properties, line));
        } else if (entry.domain == "init_table") {
            add(document.init_tables, make_init_table(name, properties, line));
        } else {
            ModelProblem problem;
            if (auto instruction = make_instruction(name, line, origin_, properties, problem)) {
                instruction->shipped = entry.first_definition().origin.starts_with("shipped:");
                document.instructions.push_back(std::move(*instruction));
            } else fail(problem.line, problem.message);
        }
        if (!error_.empty() && !entry.inherits.empty()) {
            if (current_block_) error_ += " in " + std::string(block_kind_) + " '" + current_block_->name + "'";
            error_ += " in " + entry.description();
        }
        return error_.empty();
    }

    [[nodiscard]] const std::string& error_position() const {
        return error_position_;
    }
    [[nodiscard]] const std::string& error() const { return error_; }

private:
    [[nodiscard]] std::string position(unsigned line) const {
        return origin_ + ':' + std::to_string(line);
    }

    void advance() { current_ = lexer_.next(); }

    bool expect(ModelTokenKind kind, std::string_view context) {
        if (current_.kind == kind) {
            advance();
            return true;
        }
        fail(current_.line, "expected " + std::string(context));
        return false;
    }

    void fail(unsigned line, std::string message) {
        if (error_.empty()) {
            error_position_ = position(line);
            error_ = std::move(message);
        }
    }

    struct ManglingScope {
        bool entity{};
        bool item{};
        bool arguments{};
        bool parameter{};
        bool substitution{};
        const std::unordered_map<std::string, ManglingValueType>* variables{};
        const std::unordered_map<std::string, ManglingHelper>* helpers{};
    };

    std::optional<ManglingExpression> parse_mangling_expression(
        unsigned depth = 0) {
        if (depth >= 64) {
            fail(current_.line,
                 "mangler DSL expression nesting exceeds 64 levels");
            return std::nullopt;
        }
        ManglingExpression result;
        result.line = current_.line;
        if (current_.kind == ModelTokenKind::String) {
            result.kind = ManglingExpressionKind::Literal;
            result.literal = current_.text;
            advance();
            return result;
        }
        if (current_.kind == ModelTokenKind::Integer) {
            result.kind = ManglingExpressionKind::IntegerLiteral;
            const auto text = current_.text;
            const auto parsed = std::from_chars(
                text.data(), text.data() + text.size(), result.integer);
            if (parsed.ec != std::errc{} ||
                parsed.ptr != text.data() + text.size()) {
                fail(result.line, "invalid mangler DSL integer literal");
                return std::nullopt;
            }
            advance();
            return result;
        }
        if (current_.kind != ModelTokenKind::Identifier) {
            fail(current_.line, "expected mangler DSL expression");
            return std::nullopt;
        }

        const auto spelling = current_.text;
        advance();
        if (current_.kind != ModelTokenKind::LeftParen) {
            if (spelling == "true" || spelling == "false") {
                result.kind = ManglingExpressionKind::BooleanLiteral;
                result.boolean = spelling == "true";
                return result;
            }
            static constexpr std::pair<std::string_view,
                                       ManglingExpressionKind>
                values[] = {
                    {"name", ManglingExpressionKind::Name},
                    {"entity", ManglingExpressionKind::Entity},
                    {"kind", ManglingExpressionKind::Kind},
                    {"result", ManglingExpressionKind::Result},
                    {"variadic", ManglingExpressionKind::Variadic},
                    {"parameter_count",
                     ManglingExpressionKind::ParameterCount},
                    {"text", ManglingExpressionKind::Text},
                    {"mode", ManglingExpressionKind::Mode},
                    {"index", ManglingExpressionKind::Index},
                    {"count", ManglingExpressionKind::Count},
                    {"substitution_index",
                     ManglingExpressionKind::SubstitutionIndex},
                };
            const auto found = std::find_if(
                std::begin(values), std::end(values),
                [&](const auto& entry) { return entry.first == spelling; });
            if (found == std::end(values)) {
                result.kind = ManglingExpressionKind::Variable;
                result.literal = spelling;
                return result;
            }
            result.kind = found->second;
            return result;
        }

        static constexpr std::pair<std::string_view,
                                   ManglingExpressionKind>
            operations[] = {
                {"concat", ManglingExpressionKind::Concat},
                {"decimal", ManglingExpressionKind::Decimal},
                {"hex", ManglingExpressionKind::Hex},
                {"radix", ManglingExpressionKind::Radix},
                {"bytes", ManglingExpressionKind::Bytes},
                {"length", ManglingExpressionKind::Length},
                {"path", ManglingExpressionKind::Path},
                {"arguments", ManglingExpressionKind::Arguments},
                {"parameters", ManglingExpressionKind::Parameters},
                {"select", ManglingExpressionKind::Select},
                {"equal", ManglingExpressionKind::Equal},
                {"not", ManglingExpressionKind::Not},
                {"and", ManglingExpressionKind::And},
                {"or", ManglingExpressionKind::Or},
                {"add", ManglingExpressionKind::Add},
                {"subtract", ManglingExpressionKind::Subtract},
                {"slice", ManglingExpressionKind::Slice},
                {"replace", ManglingExpressionKind::Replace},
                {"lookup", ManglingExpressionKind::Lookup},
                {"lower", ManglingExpressionKind::Lower},
                {"upper", ManglingExpressionKind::Upper},
                {"starts_with", ManglingExpressionKind::StartsWith},
                {"ends_with", ManglingExpressionKind::EndsWith},
                {"contains", ManglingExpressionKind::Contains},
                {"substitute", ManglingExpressionKind::Substitute},
            };
        const auto operation = std::find_if(
            std::begin(operations), std::end(operations),
            [&](const auto& entry) { return entry.first == spelling; });
        if (operation == std::end(operations)) {
            result.kind = ManglingExpressionKind::HelperCall;
            result.literal = spelling;
        } else {
            result.kind = operation->second;
        }
        advance();
        while (current_.kind != ModelTokenKind::RightParen &&
               current_.kind != ModelTokenKind::End) {
            auto operand = parse_mangling_expression(depth + 1);
            if (!operand) return std::nullopt;
            result.operands.push_back(std::move(*operand));
            if (current_.kind == ModelTokenKind::RightParen) break;
            if (!expect(ModelTokenKind::Comma,
                        "',' between mangler DSL operands")) {
                return std::nullopt;
            }
        }
        if (!expect(ModelTokenKind::RightParen,
                    "')' after mangler DSL operation")) {
            return std::nullopt;
        }
        return result;
    }

    std::optional<ManglingValueType> validate_mangling_expression(
        const ManglingExpression& expression, ManglingScope scope) {
        const auto exact_operands = [&](std::size_t count,
                                        std::string_view name) {
            if (expression.operands.size() == count) return true;
            fail(expression.line,
                 "mangler DSL operation '" + std::string(name) +
                     "' requires " + std::to_string(count) + " operand(s)");
            return false;
        };
        const auto require = [&](const ManglingExpression& operand,
                                 ManglingScope operand_scope,
                                 ManglingValueType expected,
                                 std::string_view operation)
            -> bool {
            const auto actual =
                validate_mangling_expression(operand, operand_scope);
            if (!actual) return false;
            if (*actual == expected) return true;
            fail(operand.line,
                 "mangler DSL operation '" + std::string(operation) +
                     "' received an operand of the wrong type");
            return false;
        };

        switch (expression.kind) {
        case ManglingExpressionKind::Literal:
        case ManglingExpressionKind::Name:
            return ManglingValueType::Text;
        case ManglingExpressionKind::IntegerLiteral:
            return ManglingValueType::Integer;
        case ManglingExpressionKind::BooleanLiteral:
            return ManglingValueType::Boolean;
        case ManglingExpressionKind::Entity:
            if (!scope.entity) {
                fail(expression.line,
                     "mangler DSL value 'entity' is available only in the "
                     "generic rule");
                return std::nullopt;
            }
            return ManglingValueType::Text;
        case ManglingExpressionKind::Kind:
        case ManglingExpressionKind::Result:
            return ManglingValueType::Text;
        case ManglingExpressionKind::Variadic:
            return ManglingValueType::Boolean;
        case ManglingExpressionKind::ParameterCount:
            return ManglingValueType::Integer;
        case ManglingExpressionKind::Text:
            if (!scope.item) {
                fail(expression.line,
                     "mangler DSL value 'text' is available only inside "
                     "path or argument mapping");
                return std::nullopt;
            }
            return ManglingValueType::Text;
        case ManglingExpressionKind::Mode:
            if (!scope.parameter) {
                fail(expression.line,
                     "mangler DSL value 'mode' is available only inside "
                     "parameter mapping");
                return std::nullopt;
            }
            return ManglingValueType::Text;
        case ManglingExpressionKind::Index:
            if (!scope.item) {
                fail(expression.line,
                     "mangler DSL value 'index' is available only inside "
                     "path or argument mapping");
                return std::nullopt;
            }
            return ManglingValueType::Integer;
        case ManglingExpressionKind::Count:
            if (!scope.item && !scope.arguments) {
                fail(expression.line,
                     "mangler DSL value 'count' requires a generic rule or "
                     "a mapped item");
                return std::nullopt;
            }
            return ManglingValueType::Integer;
        case ManglingExpressionKind::SubstitutionIndex:
            if (!scope.substitution) {
                fail(expression.line,
                     "mangler DSL value 'substitution_index' is available "
                     "only in a substitute reference expression");
                return std::nullopt;
            }
            return ManglingValueType::Integer;
        case ManglingExpressionKind::Variable: {
            if (!scope.variables) {
                fail(expression.line,
                     "unknown mangler DSL value '" +
                         expression.literal + "'");
                return std::nullopt;
            }
            const auto found =
                scope.variables->find(expression.literal);
            if (found == scope.variables->end()) {
                fail(expression.line,
                     "unknown mangler DSL value '" +
                         expression.literal + "'");
                return std::nullopt;
            }
            return found->second;
        }
        case ManglingExpressionKind::HelperCall: {
            if (!scope.helpers) {
                fail(expression.line,
                     "unknown mangler helper '" +
                         expression.literal + "'");
                return std::nullopt;
            }
            const auto found =
                scope.helpers->find(expression.literal);
            if (found == scope.helpers->end()) {
                fail(expression.line,
                     "unknown mangler helper '" +
                         expression.literal + "'");
                return std::nullopt;
            }
            const auto& helper = found->second;
            if (expression.operands.size() !=
                helper.parameters.size()) {
                fail(expression.line,
                     "mangler helper '" + expression.literal +
                         "' received the wrong number of arguments");
                return std::nullopt;
            }
            for (std::size_t index = 0;
                 index < expression.operands.size(); ++index) {
                if (!require(
                        expression.operands[index], scope,
                        helper.parameters[index].type,
                        expression.literal)) {
                    return std::nullopt;
                }
            }
            return helper.result_type;
        }
        case ManglingExpressionKind::Concat:
            if (expression.operands.empty()) {
                fail(expression.line,
                     "mangler DSL operation 'concat' requires at least one "
                     "operand");
                return std::nullopt;
            }
            for (const auto& operand : expression.operands) {
                if (!require(operand, scope, ManglingValueType::Text,
                             "concat")) {
                    return std::nullopt;
                }
            }
            return ManglingValueType::Text;
        case ManglingExpressionKind::Decimal:
            if (!exact_operands(1, "decimal") ||
                !require(expression.operands.front(), scope,
                         ManglingValueType::Integer, "decimal")) {
                return std::nullopt;
            }
            return ManglingValueType::Text;
        case ManglingExpressionKind::Hex:
            if (!exact_operands(1, "hex") ||
                !require(expression.operands.front(), scope,
                         ManglingValueType::Integer, "hex")) {
                return std::nullopt;
            }
            return ManglingValueType::Text;
        case ManglingExpressionKind::Radix:
            if (!exact_operands(2, "radix") ||
                !require(expression.operands[0], scope,
                         ManglingValueType::Integer, "radix") ||
                !require(expression.operands[1], scope,
                         ManglingValueType::Integer, "radix")) {
                return std::nullopt;
            }
            return ManglingValueType::Text;
        case ManglingExpressionKind::Bytes:
        case ManglingExpressionKind::Length: {
            const auto name =
                expression.kind == ManglingExpressionKind::Bytes
                    ? std::string_view{"bytes"}
                    : std::string_view{"length"};
            if (!exact_operands(1, name) ||
                !require(expression.operands.front(), scope,
                         ManglingValueType::Text, name)) {
                return std::nullopt;
            }
            return ManglingValueType::Integer;
        }
        case ManglingExpressionKind::Path: {
            if ((expression.operands.size() != 2 &&
                 expression.operands.size() != 3) ||
                !require(expression.operands[0], scope,
                         ManglingValueType::Text, "path")) {
                if (expression.operands.size() != 2 &&
                    expression.operands.size() != 3) {
                    fail(expression.line,
                         "mangler DSL operation 'path' requires two or "
                         "three operands");
                }
                return std::nullopt;
            }
            auto item_scope = scope;
            item_scope.item = true;
            if (!require(expression.operands[1], item_scope,
                         ManglingValueType::Text, "path")) {
                return std::nullopt;
            }
            if (expression.operands.size() == 3 &&
                !require(expression.operands[2], scope,
                         ManglingValueType::Boolean, "path")) {
                return std::nullopt;
            }
            return ManglingValueType::Text;
        }
        case ManglingExpressionKind::Arguments: {
            if (!scope.arguments) {
                fail(expression.line,
                     "mangler DSL operation 'arguments' is available only "
                     "in the generic rule");
                return std::nullopt;
            }
            if (!exact_operands(3, "arguments") ||
                !require(expression.operands[0], scope,
                         ManglingValueType::Text, "arguments")) {
                return std::nullopt;
            }
            auto item_scope = scope;
            item_scope.item = true;
            if (!require(expression.operands[1], item_scope,
                         ManglingValueType::Text, "arguments") ||
                !require(expression.operands[2], item_scope,
                         ManglingValueType::Text, "arguments")) {
                return std::nullopt;
            }
            return ManglingValueType::Text;
        }
        case ManglingExpressionKind::Parameters: {
            if (!exact_operands(2, "parameters") ||
                !require(expression.operands[0], scope,
                         ManglingValueType::Text, "parameters")) {
                return std::nullopt;
            }
            auto item_scope = scope;
            item_scope.item = true;
            item_scope.parameter = true;
            if (!require(expression.operands[1], item_scope,
                         ManglingValueType::Text, "parameters")) {
                return std::nullopt;
            }
            return ManglingValueType::Text;
        }
        case ManglingExpressionKind::Select: {
            if (!exact_operands(3, "select") ||
                !require(expression.operands[0], scope,
                         ManglingValueType::Boolean, "select")) {
                return std::nullopt;
            }
            const auto left =
                validate_mangling_expression(expression.operands[1], scope);
            const auto right =
                validate_mangling_expression(expression.operands[2], scope);
            if (!left || !right) return std::nullopt;
            if (*left != *right) {
                fail(expression.line,
                     "mangler DSL operation 'select' requires branches of "
                     "the same type");
                return std::nullopt;
            }
            return left;
        }
        case ManglingExpressionKind::Equal: {
            if (!exact_operands(2, "equal")) return std::nullopt;
            const auto left =
                validate_mangling_expression(expression.operands[0], scope);
            const auto right =
                validate_mangling_expression(expression.operands[1], scope);
            if (!left || !right) return std::nullopt;
            if (*left != *right) {
                fail(expression.line,
                     "mangler DSL operation 'equal' requires operands of "
                     "the same type");
                return std::nullopt;
            }
            return ManglingValueType::Boolean;
        }
        case ManglingExpressionKind::Not:
            if (!exact_operands(1, "not") ||
                !require(expression.operands[0], scope,
                         ManglingValueType::Boolean, "not")) {
                return std::nullopt;
            }
            return ManglingValueType::Boolean;
        case ManglingExpressionKind::And:
        case ManglingExpressionKind::Or: {
            const auto name =
                expression.kind == ManglingExpressionKind::And
                    ? std::string_view{"and"}
                    : std::string_view{"or"};
            if (expression.operands.size() < 2) {
                fail(expression.line,
                     "mangler DSL operation '" + std::string(name) +
                         "' requires at least two operands");
                return std::nullopt;
            }
            for (const auto& operand : expression.operands) {
                if (!require(operand, scope, ManglingValueType::Boolean,
                             name)) {
                    return std::nullopt;
                }
            }
            return ManglingValueType::Boolean;
        }
        case ManglingExpressionKind::Add:
        case ManglingExpressionKind::Subtract: {
            const auto name =
                expression.kind == ManglingExpressionKind::Add
                    ? std::string_view{"add"}
                    : std::string_view{"subtract"};
            if (!exact_operands(2, name) ||
                !require(expression.operands[0], scope,
                         ManglingValueType::Integer, name) ||
                !require(expression.operands[1], scope,
                         ManglingValueType::Integer, name)) {
                return std::nullopt;
            }
            return ManglingValueType::Integer;
        }
        case ManglingExpressionKind::Slice:
            if (!exact_operands(3, "slice") ||
                !require(expression.operands[0], scope,
                         ManglingValueType::Text, "slice") ||
                !require(expression.operands[1], scope,
                         ManglingValueType::Integer, "slice") ||
                !require(expression.operands[2], scope,
                         ManglingValueType::Integer, "slice")) {
                return std::nullopt;
            }
            return ManglingValueType::Text;
        case ManglingExpressionKind::Replace:
            if (!exact_operands(3, "replace")) return std::nullopt;
            for (const auto& operand : expression.operands) {
                if (!require(operand, scope, ManglingValueType::Text,
                             "replace")) {
                    return std::nullopt;
                }
            }
            return ManglingValueType::Text;
        case ManglingExpressionKind::Lookup:
            if (expression.operands.size() < 4 ||
                expression.operands.size() % 2 != 0) {
                fail(expression.line,
                     "mangler DSL operation 'lookup' requires a key, a "
                     "default, and one or more match/result pairs");
                return std::nullopt;
            }
            for (const auto& operand : expression.operands) {
                if (!require(operand, scope, ManglingValueType::Text,
                             "lookup")) {
                    return std::nullopt;
                }
            }
            return ManglingValueType::Text;
        case ManglingExpressionKind::Lower:
        case ManglingExpressionKind::Upper: {
            const auto name =
                expression.kind == ManglingExpressionKind::Lower
                    ? std::string_view{"lower"}
                    : std::string_view{"upper"};
            if (!exact_operands(1, name) ||
                !require(expression.operands[0], scope,
                         ManglingValueType::Text, name)) {
                return std::nullopt;
            }
            return ManglingValueType::Text;
        }
        case ManglingExpressionKind::StartsWith:
        case ManglingExpressionKind::EndsWith:
        case ManglingExpressionKind::Contains: {
            const auto name =
                expression.kind == ManglingExpressionKind::StartsWith
                    ? std::string_view{"starts_with"}
                    : expression.kind == ManglingExpressionKind::EndsWith
                          ? std::string_view{"ends_with"}
                          : std::string_view{"contains"};
            if (!exact_operands(2, name) ||
                !require(expression.operands[0], scope,
                         ManglingValueType::Text, name) ||
                !require(expression.operands[1], scope,
                         ManglingValueType::Text, name)) {
                return std::nullopt;
            }
            return ManglingValueType::Boolean;
        }
        case ManglingExpressionKind::Substitute: {
            if (!exact_operands(3, "substitute") ||
                !require(expression.operands[0], scope,
                         ManglingValueType::Text, "substitute") ||
                !require(expression.operands[1], scope,
                         ManglingValueType::Text, "substitute")) {
                return std::nullopt;
            }
            auto reference_scope = scope;
            reference_scope.substitution = true;
            if (!require(expression.operands[2], reference_scope,
                         ManglingValueType::Text, "substitute")) {
                return std::nullopt;
            }
            return ManglingValueType::Text;
        }
        }
        return std::nullopt;
    }

    bool parse_mangling(ModelDeclaration& entry) {
        auto& body = *entry.body.mangling;
        auto& rules = body.rules;
        auto& helpers = body.helpers;
        const auto parse_type =
            [&](std::string_view spelling)
                -> std::optional<ManglingValueType> {
            if (spelling == "text") return ManglingValueType::Text;
            if (spelling == "integer") {
                return ManglingValueType::Integer;
            }
            if (spelling == "boolean") {
                return ManglingValueType::Boolean;
            }
            return std::nullopt;
        };
        while (current_.kind != ModelTokenKind::RightBrace &&
               current_.kind != ModelTokenKind::End) {
            if (current_.kind != ModelTokenKind::Identifier) {
                fail(current_.line, "expected mangler rule name");
                return false;
            }
            if (current_.text == "replaces" || current_.text == "inherits") {
                if (!parse_property(entry.body.properties)) return false;
                continue;
            }
            const auto start = lexer_.token_offset();
            if (current_.text == "helper") {
                const auto line = current_.line;
                advance();
                if (current_.kind != ModelTokenKind::Identifier) {
                    fail(current_.line,
                         "expected mangler helper result type");
                    return false;
                }
                const auto result_type = parse_type(current_.text);
                if (!result_type) {
                    fail(current_.line,
                         "mangler helper type must be text, integer, or "
                         "boolean");
                    return false;
                }
                advance();
                if (current_.kind != ModelTokenKind::Identifier) {
                    fail(current_.line, "expected mangler helper name");
                    return false;
                }
                ManglingHelper helper;
                helper.name = current_.text;
                helper.result_type = *result_type;
                helper.line = line;
                advance();
                if (!expect(ModelTokenKind::LeftParen,
                            "'(' after mangler helper name")) {
                    return false;
                }
                std::unordered_set<std::string> parameter_names;
                while (current_.kind != ModelTokenKind::RightParen &&
                       current_.kind != ModelTokenKind::End) {
                    if (current_.kind != ModelTokenKind::Identifier) {
                        fail(current_.line,
                             "expected mangler helper parameter type");
                        return false;
                    }
                    const auto parameter_type =
                        parse_type(current_.text);
                    if (!parameter_type) {
                        fail(current_.line,
                             "mangler helper parameter type must be text, "
                             "integer, or boolean");
                        return false;
                    }
                    advance();
                    if (current_.kind != ModelTokenKind::Identifier) {
                        fail(current_.line,
                             "expected mangler helper parameter name");
                        return false;
                    }
                    const std::string parameter_name(current_.text);
                    if (!parameter_names.insert(parameter_name).second) {
                        fail(current_.line,
                             "duplicate mangler helper parameter '" +
                                 parameter_name + "'");
                        return false;
                    }
                    helper.parameters.push_back(
                        {parameter_name, *parameter_type});
                    advance();
                    if (current_.kind == ModelTokenKind::RightParen) {
                        break;
                    }
                    if (!expect(
                            ModelTokenKind::Comma,
                            "',' between mangler helper parameters")) {
                        return false;
                    }
                }
                if (!expect(ModelTokenKind::RightParen,
                            "')' after mangler helper parameters") ||
                    !expect(ModelTokenKind::Equal,
                            "'=' after mangler helper signature")) {
                    return false;
                }
                auto expression = parse_mangling_expression();
                if (!expression) return false;
                helper.expression = std::move(*expression);
                body.spellings[helper.name] = lexer_.through_token(start);
                if (!expect(ModelTokenKind::Semicolon,
                            "';' after mangler helper")) {
                    return false;
                }
                const auto helper_key = helper.name;
                if (helper_key == "entity" ||
                    helper_key == "label" ||
                    helper_key == "generic" ||
                    helper_key == "local" ||
                    !helpers.emplace(helper_key, std::move(helper)).second) {
                    fail(line, "duplicate or reserved mangler helper name");
                    return false;
                }
                continue;
            }
            const std::string rule_name(current_.text);
            const auto line = current_.line;
            advance();
            if (!expect(ModelTokenKind::Equal,
                        "'=' after mangler rule name")) {
                return false;
            }
            auto expression = parse_mangling_expression();
            if (!expression) return false;
            body.spellings[rule_name] = lexer_.through_token(start);
            if (!expect(ModelTokenKind::Semicolon,
                        "';' after mangler rule")) {
                return false;
            }
            if (!rules.emplace(
                    rule_name, ManglingRule{std::move(*expression), line}).second) {
                fail(line, "duplicate mangler rule '" + rule_name + "'");
                return false;
            }
        }
        if (!expect(ModelTokenKind::RightBrace,
                    "'}' after mangling entry")) {
            return false;
        }
        return true;
    }

    std::optional<ManglingEntry> make_mangling(std::string name, unsigned entry_line,
                                              const ManglingBody& body) {
        const auto& rules = body.rules;
        const auto& helpers = body.helpers;
        for (const auto& [rule_name, rule] : rules) {
            if (rule_name != "entity" && rule_name != "label" &&
                rule_name != "generic" && rule_name != "local" &&
                rule_name != "debug_linkage_names") {
                fail(rule.line, "unknown mangler rule '" + rule_name + "'");
                return std::nullopt;
            }
        }
        for (const auto& [helper_name, helper] : helpers) {
            std::unordered_map<std::string, ManglingValueType> variables;
            for (const auto& parameter : helper.parameters) {
                variables.emplace(parameter.name, parameter.type);
            }
            ManglingScope scope;
            scope.variables = &variables;
            scope.helpers = &helpers;
            const auto type =
                validate_mangling_expression(helper.expression, scope);
            if (!type) return std::nullopt;
            if (*type != helper.result_type) {
                fail(helper.line,
                     "mangler helper '" + helper_name +
                         "' body has the wrong result type");
                return std::nullopt;
            }
        }
        const auto take = [&](std::string_view rule_name,
                              ManglingScope scope)
            -> std::optional<ManglingExpression> {
            const auto found = rules.find(std::string(rule_name));
            if (found == rules.end()) {
                fail(entry_line,
                     "missing required mangler rule '" +
                         std::string(rule_name) + "'");
                return std::nullopt;
            }
            scope.helpers = &helpers;
            const auto type =
                validate_mangling_expression(found->second.expression, scope);
            if (!type) return std::nullopt;
            if (*type != ManglingValueType::Text) {
                fail(found->second.line,
                     "mangler rule '" + std::string(rule_name) +
                         "' must produce text");
                return std::nullopt;
            }
            return found->second.expression;
        };

        ManglingEntry result;
        result.canonical_name = std::move(name);
        auto entity = take("entity", {});
        auto label = take("label", {});
        ManglingScope generic_scope;
        generic_scope.entity = true;
        generic_scope.arguments = true;
        auto generic = take("generic", generic_scope);
        if (!entity || !label || !generic || !error_.empty()) {
            return std::nullopt;
        }
        if (rules.contains("local")) {
            auto local = take("local", {});
            if (!local) return std::nullopt;
            result.local = std::move(*local);
        }
        if (const auto found = rules.find("debug_linkage_names"); found != rules.end()) {
            if (found->second.expression.kind != ManglingExpressionKind::BooleanLiteral) {
                fail(found->second.line, "'debug_linkage_names' must be true or false");
                return std::nullopt;
            }
            result.debug_linkage_names = found->second.expression.boolean;
        }
        result.entity = std::move(*entity);
        result.label = std::move(*label);
        result.generic = std::move(*generic);
        result.helpers.reserve(helpers.size());
        for (const auto& [helper_name, helper] : helpers) {
            (void)helper_name;
            result.helpers.push_back(helper);
        }
        return result;
    }

    std::optional<ModelValue> parse_value() {
        ModelValue result;
        if (current_.kind == ModelTokenKind::String ||
            current_.kind == ModelTokenKind::Identifier) {
            if (current_.kind == ModelTokenKind::Identifier &&
                (current_.text == "true" || current_.text == "false")) {
                result.kind = ModelValue::Kind::Boolean;
                result.boolean = current_.text == "true";
            } else {
                result.kind = ModelValue::Kind::Text;
                result.text = current_.text;
            }
            advance();
            return result;
        }
        if (current_.kind == ModelTokenKind::Integer) {
            result.kind = ModelValue::Kind::Integer;
            const auto digits = current_.text.starts_with('-') ? 1U : 0U;
            const auto parsed = std::from_chars(
                current_.text.data() + digits,
                current_.text.data() + current_.text.size(),
                result.integer);
            result.negative = digits != 0 && result.integer != 0;
            if (parsed.ec != std::errc{}) {
                fail(current_.line, "model integer is out of range");
                return std::nullopt;
            }
            advance();
            return result;
        }
        if (current_.kind == ModelTokenKind::LeftBracket) {
            result.kind = ModelValue::Kind::List;
            advance();
            while (current_.kind != ModelTokenKind::RightBracket &&
                   current_.kind != ModelTokenKind::End) {
                if (current_.kind == ModelTokenKind::LeftBracket) {
                    if (!result.list.empty()) {
                        fail(current_.line, "model list mixes strings and lists");
                        return std::nullopt;
                    }
                    auto group = parse_value();
                    if (!group || group->kind != ModelValue::Kind::List) {
                        fail(current_.line, "model groups contain lists of strings");
                        return std::nullopt;
                    }
                    result.kind = ModelValue::Kind::Groups;
                    result.groups.push_back(std::move(group->list));
                    if (current_.kind == ModelTokenKind::RightBracket) break;
                    if (!expect(ModelTokenKind::Comma, "',' between list items")) return std::nullopt;
                    continue;
                }
                if (result.kind == ModelValue::Kind::Groups ||
                    (current_.kind != ModelTokenKind::String &&
                     current_.kind != ModelTokenKind::Identifier)) {
                    fail(current_.line,
                         "model lists contain only strings or identifiers");
                    return std::nullopt;
                }
                result.list.emplace_back(current_.text);
                advance();
                if (current_.kind == ModelTokenKind::RightBracket) break;
                if (!expect(ModelTokenKind::Comma, "',' between list items")) {
                    return std::nullopt;
                }
            }
            if (!expect(ModelTokenKind::RightBracket, "']' after model list")) {
                return std::nullopt;
            }
            return result;
        }
        if (current_.kind == ModelTokenKind::Invalid) {
            fail(current_.line, "invalid model token '" + std::string(current_.text) + "'");
        } else {
            fail(current_.line, "expected model property value");
        }
        return std::nullopt;
    }

    bool parse_property(ModelProperties& result) {
        if (current_.kind != ModelTokenKind::Identifier) {
            fail(current_.line, "expected model property name");
            return false;
        }
        const auto name = current_.text;
        const auto line = current_.line;
        advance();
        if (!expect(ModelTokenKind::Equal, "'=' after model property name")) {
            return false;
        }
        auto value = parse_value();
        if (!value) return false;
        if (!expect(ModelTokenKind::Semicolon, "';' after model property")) {
            return false;
        }
        if (!result.add(name, {std::move(*value), line})) {
            fail(line, "duplicate model property '" + std::string(name) + "'");
            return false;
        }
        return true;
    }

    std::optional<ModelProperties> parse_properties() {
        ModelProperties result;
        while (current_.kind != ModelTokenKind::RightBrace &&
               current_.kind != ModelTokenKind::End) {
            if (!parse_property(result)) return std::nullopt;
        }
        if (!expect(ModelTokenKind::RightBrace, "'}' after model entry")) {
            return std::nullopt;
        }
        return result;
    }

    bool parse_declaration(ModelDeclaration& entry, bool may_inherit_or_replace) {
        auto& body = entry.body;
        if (entry.domain == "mangling") {
            body.mangling = std::make_shared<ManglingBody>();
            if (!parse_mangling(entry)) return false;
        } else {
            if (!parse_members(entry)) return false;
        }
        if (!may_inherit_or_replace) return error_.empty();
        entry.replaces = bool_property(body.properties, "replaces").value_or(false);
        body.properties.erase("replaces");
        entry.inherits = names_property(body.properties, "inherits");
        body.properties.erase("inherits");
        if (entry.domain != "abi" && entry.domain != "profile" && entry.domain != "cpu" &&
            entry.domain != "unwind" && entry.domain != "optimization" && !entry.inherits.empty() &&
            !(entry.replaces && entry.inherits == std::vector{entry.canonical_name})) {
            fail(entry.line, "this entry can inherit only the definition it replaces");
        }
        return error_.empty();
    }

    bool parse_members(ModelDeclaration& entry) {
        auto& body = entry.body;
        while (current_.kind != ModelTokenKind::RightBrace &&
               current_.kind != ModelTokenKind::End) {
            const auto line = current_.line;
            const bool remove = (entry.domain == "abi" || entry.domain == "profile" ||
                                 entry.domain == "unwind") && current_.text == "remove";
            if (remove) advance();
            if (current_.kind != ModelTokenKind::Identifier) {
                fail(line, "expected model property or block kind");
                return false;
            }
            const auto kind = current_.text;
            if (remove && (kind == "inherits" || kind == "replaces")) {
                fail(line, std::string(kind) + " cannot be removed");
                return false;
            }
            auto blocks = entry.domain == "abi" ? body.blocks.of_kind(kind) : nullptr;
            if (entry.domain == "unwind" && kind == "field") blocks = &body.blocks.fields;
            if (entry.domain == "cpu") {
                if (kind == "instruction") blocks = &body.instructions;
                if (kind == "cache") blocks = &body.caches;
                if (kind == "memory") blocks = &body.memories;
            }
            if (!blocks && !remove) {
                if (!parse_property(body.properties)) return false;
                continue;
            }
            advance();
            if (!blocks) {
                if (!body.properties.add(kind, {{}, line, true})) {
                    fail(line, "duplicate model property '" + std::string(kind) + "'");
                    return false;
                }
            } else {
                if (current_.kind != ModelTokenKind::String) {
                    fail(line, "expected quoted ABI nested-block name");
                    return false;
                }
                AbiNestedBlock block{std::string(current_.text), {}, line};
                advance();
                block.removed = remove;
                if (!remove) {
                    if (!expect(ModelTokenKind::LeftBrace, "'{' after ABI nested-block name")) return false;
                    auto properties = parse_properties();
                    if (!properties) return false;
                    if (kind == "rule") {
                        block.before = text_property(*properties, "before");
                        block.after = text_property(*properties, "after");
                        properties->erase("before");
                        properties->erase("after");
                    }
                    block.properties = std::move(*properties);
                }
                blocks->push_back(std::move(block));
            }
            if (remove && !expect(ModelTokenKind::Semicolon, "';' after remove")) return false;
        }
        return expect(ModelTokenKind::RightBrace, "'}' after model entry");
    }

    bool known_properties(
        const ModelProperties& properties,
        std::initializer_list<std::string_view> names,
        std::string_view prefix = {}) {
        for (const auto& [name, property] : properties) {
            if (!prefix.empty() && name.starts_with(prefix)) continue;
            if (std::find(names.begin(), names.end(), name) == names.end()) {
                fail(property.line, "unknown model property '" + name + "'");
                return false;
            }
        }
        return true;
    }

    // A nonzero `required_at` makes the property required and is the line of
    // the entry or block that lacks it.
    std::optional<std::string> text_property(
        const ModelProperties& properties, std::string_view name,
        unsigned required_at = 0) {
        const auto found = properties.find(name);
        if (found == properties.end()) {
            if (required_at != 0) {
                fail(required_at,
                     "missing required model property '" + std::string(name) + "'");
            }
            return std::nullopt;
        }
        if (found->second.value.kind != ModelValue::Kind::Text) {
            fail(found->second.line,
                 "model property '" + std::string(name) + "' must be text");
            return std::nullopt;
        }
        return found->second.value.text;
    }

    std::optional<std::vector<std::string>> list_property(
        const ModelProperties& properties, std::string_view name) {
        const auto found = properties.find(name);
        if (found == properties.end()) return std::nullopt;
        if (found->second.value.kind != ModelValue::Kind::List) {
            fail(found->second.line,
                 "model property '" + std::string(name) + "' must be a list");
            return std::nullopt;
        }
        return found->second.value.list;
    }

    // A text naming one entry or a list naming several, each once.
    std::vector<std::string> names_property(
        const ModelProperties& properties, std::string_view name) {
        const auto found = properties.find(name);
        if (found == properties.end()) return {};
        const auto& value = found->second.value;
        if (value.kind == ModelValue::Kind::Text) return {value.text};
        if (value.kind != ModelValue::Kind::List) {
            fail(found->second.line, "model property '" + std::string(name) +
                                         "' must be text or a list");
            return {};
        }
        for (auto item = value.list.begin(); item != value.list.end(); ++item) {
            if (std::find(value.list.begin(), item, *item) != item) {
                fail(found->second.line, "model property '" +
                                             std::string(name) + "' lists '" +
                                             *item + "' twice");
                return {};
            }
        }
        return value.list;
    }

    std::optional<bool> bool_property(
        const ModelProperties& properties, std::string_view name) {
        const auto found = properties.find(name);
        if (found == properties.end()) return std::nullopt;
        if (found->second.value.kind != ModelValue::Kind::Boolean) {
            fail(found->second.line,
                 "model property '" + std::string(name) + "' must be boolean");
            return std::nullopt;
        }
        return found->second.value.boolean;
    }

    std::optional<unsigned> unsigned_property(
        const ModelProperties& properties, std::string_view name) {
        const auto found = properties.find(name);
        if (found == properties.end()) return std::nullopt;
        if (found->second.value.kind != ModelValue::Kind::Integer ||
            found->second.value.negative ||
            found->second.value.integer > static_cast<std::uint64_t>(
                                                std::numeric_limits<unsigned>::max())) {
            fail(found->second.line,
                 "model property '" + std::string(name) +
                     "' must be an unsigned integer");
            return std::nullopt;
        }
        return static_cast<unsigned>(found->second.value.integer);
    }

    // The few properties that state offsets may be negative.
    std::optional<int> signed_property(
        const ModelProperties& properties, std::string_view name) {
        const auto found = properties.find(name);
        if (found == properties.end()) return std::nullopt;
        const auto& value = found->second.value;
        const auto limit = static_cast<std::uint64_t>(
                               std::numeric_limits<int>::max()) +
                           (value.negative ? 1U : 0U);
        if (value.kind != ModelValue::Kind::Integer || value.integer > limit) {
            fail(found->second.line, "model property '" + std::string(name) +
                                         "' must be an integer");
            return std::nullopt;
        }
        return value.negative
                   ? static_cast<int>(-static_cast<std::int64_t>(value.integer))
                   : static_cast<int>(value.integer);
    }

    std::optional<AbiRegisterFailure> abi_failure(
        std::string_view spelling, unsigned line) {
        if (spelling == "stack") return AbiRegisterFailure::Stack;
        if (spelling == "partial") return AbiRegisterFailure::Partial;
        if (spelling == "error") return AbiRegisterFailure::Error;
        if (spelling == "exhaust") return AbiRegisterFailure::Exhaust;
        fail(line, "ABI register failure must be 'stack', 'partial', "
                   "'exhaust', or 'error'");
        return std::nullopt;
    }

    std::optional<AbiValueKind> abi_value_kind(
        std::string_view spelling, unsigned line) {
        static constexpr std::pair<std::string_view, AbiValueKind> kinds[] = {
            {"any", AbiValueKind::Any},
            {"integer", AbiValueKind::Integer},
            {"floating", AbiValueKind::Floating},
            {"pointer", AbiValueKind::Pointer},
            {"pair", AbiValueKind::Pair},
            {"aggregate", AbiValueKind::Aggregate},
            {"array", AbiValueKind::Array},
            {"vector", AbiValueKind::Vector},
            {"zero", AbiValueKind::Zero},
            {"structure", AbiValueKind::Structure},
            {"union", AbiValueKind::Union},
        };
        const auto found = std::find_if(
            std::begin(kinds), std::end(kinds),
            [&](const auto& item) { return item.first == spelling; });
        if (found != std::end(kinds)) return found->second;
        fail(line, "unknown ABI value kind '" + std::string(spelling) + "'");
        return std::nullopt;
    }

    std::optional<AbiRuleAction> abi_rule_action(
        std::string_view spelling, unsigned line) {
        static constexpr std::pair<std::string_view, AbiRuleAction>
            actions[] = {
                {"direct", AbiRuleAction::Direct},
                {"split", AbiRuleAction::Split},
                {"flatten", AbiRuleAction::Flatten},
                {"coerce", AbiRuleAction::Coerce},
                {"indirect", AbiRuleAction::Indirect},
                {"stack", AbiRuleAction::Stack},
                {"ignore", AbiRuleAction::Ignore},
            };
        const auto found = std::find_if(
            std::begin(actions), std::end(actions),
            [&](const auto& item) { return item.first == spelling; });
        if (found != std::end(actions)) return found->second;
        fail(line, "unknown ABI rule action '" + std::string(spelling) + "'");
        return std::nullopt;
    }

    std::optional<AbiExtensionKind> abi_extension(
        std::string_view spelling, unsigned line) {
        static constexpr std::pair<std::string_view, AbiExtensionKind>
            extensions[] = {
                {"none", AbiExtensionKind::None},
                {"zero", AbiExtensionKind::Zero},
                {"sign", AbiExtensionKind::Sign},
            };
        const auto found = std::find_if(
            std::begin(extensions), std::end(extensions),
            [&](const auto& item) { return item.first == spelling; });
        if (found != std::end(extensions)) return found->second;
        fail(line, "unknown ABI register extension '" +
                       std::string(spelling) + "'");
        return std::nullopt;
    }

    std::optional<AbiPromotionKind> abi_promotion(
        std::string_view spelling, unsigned line) {
        static constexpr std::pair<std::string_view, AbiPromotionKind>
            promotions[] = {
                {"none", AbiPromotionKind::None},
                {"zero", AbiPromotionKind::Zero},
                {"sign", AbiPromotionKind::Sign},
                {"type", AbiPromotionKind::Type},
            };
        const auto found = std::find_if(
            std::begin(promotions), std::end(promotions),
            [&](const auto& item) { return item.first == spelling; });
        if (found != std::end(promotions)) return found->second;
        fail(line, "unknown ABI promotion '" + std::string(spelling) + "'");
        return std::nullopt;
    }

    // One entry, or without address_bits one per address width of the
    // architecture's triples, each checked at its width.
    std::optional<std::vector<AbiEntry>> make_abi(
        std::string name, const ModelProperties& properties,
        const AbiBlocks& blocks, unsigned line) {
        if (!known_properties(
                properties,
                {"architecture", "address_bits", "aliases",
                 "no_caller", "interrupt", "requires_features", "forbids_features", "entry_stack_residue",
                 "interrupt_return", "save_exception_state", "interrupt_parameters",
                 "llvm_calling_convention", "gcc_calling_attribute",
                 "compilation_selectable", "function_selectable",
                 "elf_abi_tag", "bare_elf_traditional_format", "features", "private_carrier_bits",
                 "natural_alignment_limit", "vector_alignment_limit",
                 "call_clobbers", "pic_call_clobbers",
                 "call_preserved_views", "reserved_registers", "argument_register_failure",
                 "result_register_failure", "stack_layout",
                 "argument_stack_base", "link_word", "back_chain", "stack_alignment",
                 "stack_slot_bytes", "promote_stack", "variadic_stack_slot_bytes", "return_address_bytes",
                 "stack_order", "writable_stack_arguments", "variadic_supported",
                 "variadic_count_cursor", "variadic_count_register",
                 "variadic_count_bits", "variadic_save_banks",
                 "variadic_save_alignment", "variadic_home_bank",
                 "variadic_home_base", "variadic_home_stride",
                 "variadic_va_list_bytes",
                 "variadic_va_list_alignment"}, "type.")) {
            return std::nullopt;
        }
        AbiEntry result;
        // type.NAME = "T" names the scalar arithmetic type T, such as the C
        // type NAME of a C ABI.
        for (const auto& [property_name, property] : properties) {
            if (!property_name.starts_with("type.")) continue;
            const auto type_name = property_name.substr(5);
            const auto spelling = text_property(properties, property_name);
            if (!spelling) return std::nullopt;
            const auto kind = builtin_kind(*spelling);
            if (type_name.empty() || !kind || *kind == BuiltinType::Void ||
                *kind == BuiltinType::Label) {
                fail(property.line, type_name.empty()
                    ? "ABI type property needs a name after 'type.'"
                    : "ABI type '" + type_name + "' must be a scalar arithmetic type such as i32 or f64");
                return std::nullopt;
            }
            result.named_types.emplace_back(type_name, *kind);
        }
        result.canonical_name = std::move(name);
        const auto architecture =
            text_property(properties, "architecture", line);
        if (!architecture || !error_.empty()) return std::nullopt;
        const auto* target_info = architecture_target(*architecture);
        if (!target_info) {
            fail(properties.at("architecture").line,
                 "unknown architecture '" + *architecture + "'");
            return std::nullopt;
        }
        result.architecture = *architecture;
        const auto address_bits =
            unsigned_property(properties, "address_bits");
        if (!error_.empty()) return std::nullopt;
        if (address_bits && *address_bits == 0) {
            fail(line, "ABI address_bits must be nonzero");
            return std::nullopt;
        }
        if (address_bits &&
            *address_bits > std::numeric_limits<std::uint16_t>::max()) {
            fail(line, "ABI address_bits exceeds the supported range");
            return std::nullopt;
        }
        if (const auto llvm =
                text_property(properties, "llvm_calling_convention")) {
            result.llvm_calling_convention = *llvm;
        }
        if (const auto gcc =
                text_property(properties, "gcc_calling_attribute")) {
            result.gcc_calling_attribute = *gcc;
        }
        if (const auto value = list_property(properties, "aliases")) {
            result.aliases = *value;
        }
        if (const auto value =
                bool_property(properties, "compilation_selectable")) {
            result.compilation_selectable = *value;
        }
        if (const auto value =
                bool_property(properties, "function_selectable")) {
            result.function_selectable = *value;
        }
        result.bare_elf_traditional_format = bool_property(properties, "bare_elf_traditional_format").value_or(false);
        if (const auto value = text_property(properties, "elf_abi_tag")) {
            if (value->empty()) {
                fail(line, "ABI elf_abi_tag must not be empty");
                return std::nullopt;
            }
            result.elf_abi_tag = *value;
        }
        if (auto features = list_property(properties, "features")) {
            auto problem = feature_problem(*target_info, *features, "ABI");
            for (const auto& feature : *features) {
                if (problem) break;
                if (!target_extension(*target_info, feature)) {
                    problem = "ABI feature '" + feature +
                              "' is a CPU fact that options cannot select";
                }
            }
            if (problem) {
                fail(properties.at("features").line, std::move(*problem));
                return std::nullopt;
            }
            result.features = std::move(*features);
        }
        if (const auto value =
                unsigned_property(properties, "private_carrier_bits")) {
            if (*value == 0) {
                fail(line, "ABI private_carrier_bits must be nonzero");
                return std::nullopt;
            }
            result.private_carrier_bits = *value;
        }
        for (const auto& [property, limit] : {std::pair{"natural_alignment_limit", &result.natural_alignment_limit},
                                              std::pair{"vector_alignment_limit", &result.vector_alignment_limit}}) {
            const auto value = unsigned_property(properties, property);
            if (!value) continue;
            if (!std::has_single_bit(*value)) {
                fail(line, "ABI " + std::string(property) + " must be a power of two");
                return std::nullopt;
            }
            *limit = *value;
        }
        if (const auto value = list_property(properties, "reserved_registers")) {
            result.reserved_registers = *value;
        }
        if (const auto value = list_property(properties, "call_clobbers")) {
            result.call_clobbers = *value;
        }
        if (const auto value = list_property(properties, "pic_call_clobbers")) {
            result.pic_call_clobbers = *value;
        }
        if (const auto value =
                list_property(properties, "call_preserved_views")) {
            result.call_preserved_views = *value;
        }
        if (const auto value =
                text_property(properties, "argument_register_failure")) {
            const auto parsed = abi_failure(*value, line);
            if (!parsed) return std::nullopt;
            result.argument_register_failure = *parsed;
        }
        if (const auto value =
                text_property(properties, "result_register_failure")) {
            const auto parsed = abi_failure(*value, line);
            if (!parsed) return std::nullopt;
            result.result_register_failure = *parsed;
        }
        if (const auto value = text_property(properties, "stack_layout")) {
            if (*value == "packed") {
                result.stack_layout = AbiStackLayout::Packed;
            } else if (*value == "slots") {
                result.stack_layout = AbiStackLayout::Slots;
            } else {
                fail(line, "ABI stack_layout must be 'packed' or 'slots'");
                return std::nullopt;
            }
        }
        if (const auto value =
                unsigned_property(properties, "argument_stack_base")) {
            result.argument_stack_base = *value;
        }
        for (const auto& [key, word] : {std::pair{"link_word", &result.link_word},
                                        std::pair{"back_chain", &result.back_chain}}) {
            const auto value = unsigned_property(properties, key);
            if (!value) continue;
            const auto bytes = std::max(result.address_bits, 32U) / 8U;
            if (*value % bytes != 0 || std::uint64_t{*value} + bytes > result.argument_stack_base) {
                fail(line, "ABI " + std::string(key) + " must be an aligned word within argument_stack_base");
                return std::nullopt;
            }
            *word = *value;
        }
        if (const auto value =
                unsigned_property(properties, "stack_alignment")) {
            result.stack_alignment = *value;
        }
        if (const auto value =
                unsigned_property(properties, "stack_slot_bytes")) {
            result.stack_slot_bytes = *value;
        }
        result.promote_stack = bool_property(properties, "promote_stack").value_or(true);
        result.variadic_stack_slot_bytes =
            unsigned_property(properties, "variadic_stack_slot_bytes").value_or(0);
        if (const auto value =
                unsigned_property(properties, "return_address_bytes")) {
            result.return_address_bytes = *value;
        }
        if (const auto value = list_property(properties, "stack_order")) {
            result.stack_order.clear();
            std::unordered_set<std::string_view> seen;
            for (const auto& region : *value) {
                if (!seen.insert(region).second) {
                    fail(line, "ABI stack_order contains duplicate region '" +
                                   region + "'");
                    return std::nullopt;
                }
                if (region == "arguments") {
                    result.stack_order.push_back(
                        AbiStackRegion::Arguments);
                } else if (region == "results") {
                    result.stack_order.push_back(
                        AbiStackRegion::Results);
                } else if (region == "argument_spills") {
                    result.stack_order.push_back(
                        AbiStackRegion::ArgumentSpills);
                } else {
                    fail(line,
                         "ABI stack_order accepts only 'arguments', "
                         "'results', and 'argument_spills'");
                    return std::nullopt;
                }
            }
            if (result.stack_order.empty()) {
                fail(line, "ABI stack_order must not be empty");
                return std::nullopt;
            }
        }
        result.writable_stack_arguments =
            bool_property(properties, "writable_stack_arguments").value_or(false);
        if (const auto value =
                bool_property(properties, "variadic_supported")) {
            result.variadic_supported = *value;
        }
        result.variadic_count_cursor =
            text_property(properties, "variadic_count_cursor")
                .value_or("");
        result.variadic_count_register =
            text_property(properties, "variadic_count_register")
                .value_or("");
        if (const auto value =
                unsigned_property(properties, "variadic_count_bits")) {
            result.variadic_count_bits = *value;
        }
        if (const auto value =
                list_property(properties, "variadic_save_banks")) {
            result.variadic_save_banks = *value;
        }
        if (const auto value =
                unsigned_property(properties, "variadic_save_alignment")) {
            result.variadic_save_alignment = *value;
        }
        result.variadic_home_bank =
            text_property(properties, "variadic_home_bank").value_or("");
        if (const auto value =
                signed_property(properties, "variadic_home_base")) {
            result.variadic_home_base = *value;
        }
        if (const auto value =
                unsigned_property(properties, "variadic_home_stride")) {
            result.variadic_home_stride = *value;
        }
        if (const auto value =
                unsigned_property(properties, "variadic_va_list_bytes")) {
            result.variadic_va_list_bytes = *value;
        }
        if (const auto value = unsigned_property(
                properties, "variadic_va_list_alignment")) {
            result.variadic_va_list_alignment = *value;
        }

        std::unordered_set<std::string> bank_names;
        block_kind_ = "bank";
        for (const auto& block : blocks.banks) {
            current_block_ = &block;
            if (!bank_names.insert(block.name).second) {
                fail(block.line,
                     "duplicate ABI register bank '" + block.name + "'");
                return std::nullopt;
            }
            if (!known_properties(
                    block.properties,
                    {"class", "cursor", "arguments", "results",
                     "register_bits", "backfill_units"})) {
                return std::nullopt;
            }
            AbiRegisterBank bank;
            bank.canonical_name = block.name;
            const auto register_class =
                text_property(block.properties, "class", block.line);
            const auto register_bits =
                unsigned_property(block.properties, "register_bits");
            if (!register_bits && error_.empty()) {
                fail(block.line,
                     "missing required ABI bank property 'register_bits'");
            }
            if (!register_class || !register_bits || *register_bits == 0 ||
                !error_.empty()) {
                if (register_bits && *register_bits == 0 &&
                    error_.empty()) {
                    fail(block.line,
                         "ABI bank register_bits must be nonzero");
                }
                return std::nullopt;
            }
            bank.register_class = *register_class;
            bank.register_bits = *register_bits;
            bank.backfill_units = unsigned_property(block.properties, "backfill_units").value_or(0);
            bank.cursor =
                text_property(block.properties, "cursor")
                    .value_or(bank.canonical_name);
            if (bank.cursor.empty()) {
                fail(block.line, "ABI bank cursor must not be empty");
                return std::nullopt;
            }
            if (const auto value =
                    list_property(block.properties, "arguments")) {
                bank.arguments = *value;
            }
            if (const auto value =
                    list_property(block.properties, "results")) {
                bank.results = *value;
            }
            if (bank.backfill_units > 0) {
                if (bank.backfill_units > 64 || bank.register_bits % bank.backfill_units) {
                    fail(block.line, "backfill_units must divide register_bits and be at most 64");
                    return std::nullopt;
                }
            }
            for (const auto& peer : result.banks) {
                if (peer.cursor != bank.cursor || (!bank.backfill_units && !peer.backfill_units)) continue;
                if (!bank.backfill_units || !peer.backfill_units ||
                    bank.register_bits / bank.backfill_units != peer.register_bits / peer.backfill_units ||
                    bank.arguments.size() * bank.backfill_units != peer.arguments.size() * peer.backfill_units) {
                    fail(block.line, "backfilling banks must share a unit width and argument capacity");
                    return std::nullopt;
                }
            }
            result.banks.push_back(std::move(bank));
        }

        std::unordered_set<std::string> rule_names;
        block_kind_ = "rule";
        for (const auto& block : blocks.rules) {
            current_block_ = &block;
            if (!rule_names.insert(block.name).second) {
                fail(block.line, "duplicate ABI rule '" + block.name + "'");
                return std::nullopt;
            }
            if (!known_properties(
                    block.properties,
                    {"match", "action", "bank", "min_bits", "max_bits",
                     "unit_bits", "short_unit_first", "carrier_bits", "extension", "promotion",
                     "max_elements", "min_alignment", "element_kinds",
                     "cursor_alignment", "cursor_advance",
                     "argument_limit", "requires_unused_banks",
                     "stack_alignment", "stack_size", "stack_low_bytes",
                     "max_stack_alignment", "applies_to",
                     "register_failure", "requires_features",
                     "forbids_features", "merge_banks", "merge_full_chunk_banks",
                     "member_banks",
                     "members", "padding_bank",
                     "require_natural_alignment", "require_result_bank_capacity", "uniform_members",
                     "partial_before_stack", "require_argument_bank_capacity", "required_member_bank",
                     "max_members", "copy", "variadic_functions"})) {
                return std::nullopt;
            }
            AbiRule rule;
            rule.canonical_name = block.name;
            const auto matches =
                list_property(block.properties, "match");
            const auto action =
                text_property(block.properties, "action", block.line);
            if (!matches && error_.empty()) {
                fail(block.line,
                     "missing required ABI rule property 'match'");
            }
            if (!matches || matches->empty() || !action ||
                !error_.empty()) {
                if (matches && matches->empty() && error_.empty()) {
                    fail(block.line,
                         "ABI rule match list must not be empty");
                }
                return std::nullopt;
            }
            for (const auto& spelling : *matches) {
                const auto parsed =
                    abi_value_kind(spelling, block.line);
                if (!parsed) return std::nullopt;
                rule.matches.push_back(*parsed);
            }
            const auto parsed_action =
                abi_rule_action(*action, block.line);
            if (!parsed_action) return std::nullopt;
            rule.action = *parsed_action;
            rule.bank =
                text_property(block.properties, "bank").value_or("");
            if (const auto value =
                    unsigned_property(block.properties, "min_bits")) {
                rule.min_bits = *value;
            }
            if (const auto value =
                    unsigned_property(block.properties, "max_bits")) {
                rule.max_bits = *value;
            }
            if (const auto value =
                    unsigned_property(block.properties, "unit_bits")) {
                rule.unit_bits = *value;
            }
            if (const auto value =
                    unsigned_property(block.properties, "carrier_bits")) {
                rule.carrier_bits = *value;
            }
            if (const auto value =
                    text_property(block.properties, "extension")) {
                const auto parsed = abi_extension(*value, block.line);
                if (!parsed) return std::nullopt;
                rule.extension = *parsed;
            }
            if (const auto value =
                    text_property(block.properties, "promotion")) {
                const auto parsed = abi_promotion(*value, block.line);
                if (!parsed) return std::nullopt;
                rule.promotion = *parsed;
            }
            if (const auto value =
                    unsigned_property(block.properties, "max_elements")) {
                rule.max_elements = *value;
            }
            if (const auto value =
                    unsigned_property(block.properties, "min_alignment")) {
                rule.min_alignment = *value;
            }
            rule.short_unit_first =
                bool_property(block.properties, "short_unit_first").value_or(false);
            if (const auto kinds =
                    list_property(block.properties, "element_kinds")) {
                for (const auto& spelling : *kinds) {
                    const auto parsed = abi_value_kind(spelling, block.line);
                    if (!parsed) return std::nullopt;
                    rule.element_kinds.push_back(*parsed);
                }
            }
            // A stated alignment, or "value" for the placed value's own.
            if (const auto found = block.properties.find("cursor_alignment");
                found != block.properties.end() &&
                found->second.value.kind == ModelValue::Kind::Text) {
                if (found->second.value.text != "value") {
                    fail(found->second.line,
                         "ABI rule cursor_alignment must be a power of two "
                         "or \"value\"");
                    return std::nullopt;
                }
                rule.cursor_alignment_value = true;
            } else if (const auto value = unsigned_property(
                           block.properties, "cursor_alignment")) {
                rule.cursor_alignment = *value;
            }
            if (const auto value = unsigned_property(
                    block.properties, "cursor_advance")) {
                rule.cursor_advance = *value;
            }
            if (const auto value = unsigned_property(
                    block.properties, "argument_limit")) {
                rule.argument_limit = *value;
            }
            if (const auto value = list_property(
                    block.properties, "requires_unused_banks")) {
                rule.requires_unused_banks = *value;
            }
            if (const auto found = block.properties.find("stack_alignment");
                found != block.properties.end() &&
                found->second.value.kind == ModelValue::Kind::Text) {
                if (found->second.value.text != "value") {
                    fail(found->second.line,
                         "ABI rule stack_alignment must be a power of two "
                         "or \"value\"");
                    return std::nullopt;
                }
                rule.stack_alignment_value = true;
            } else if (const auto value =
                           unsigned_property(block.properties, "stack_alignment")) {
                rule.stack_alignment = *value;
            }
            if (const auto value =
                    unsigned_property(block.properties, "stack_size")) {
                rule.stack_size = *value;
            }
            rule.stack_low_bytes =
                bool_property(block.properties, "stack_low_bytes").value_or(false);
            if (const auto value = unsigned_property(
                    block.properties, "max_stack_alignment")) {
                rule.max_stack_alignment = *value;
            }
            if (const auto value =
                    list_property(block.properties, "merge_banks")) {
                rule.merge_banks = *value;
            }
            if (const auto value =
                    list_property(block.properties, "member_banks")) {
                rule.member_banks = *value;
            }
            if (const auto value = list_property(
                    block.properties, "merge_full_chunk_banks")) {
                rule.merge_full_chunk_banks = *value;
            }
            rule.padding_bank =
                text_property(block.properties, "padding_bank").value_or("");
            if (const auto value =
                    text_property(block.properties, "members")) {
                if (*value == "only") {
                    rule.members = AbiMemberScope::Only;
                } else if (*value == "none") {
                    rule.members = AbiMemberScope::None;
                } else if (*value != "any") {
                    fail(block.line,
                         "ABI rule members must be 'any', 'only', or 'none'");
                    return std::nullopt;
                }
            }
            if (const auto value = bool_property(
                    block.properties, "require_natural_alignment")) {
                rule.require_natural_alignment = *value;
            }
            if (const auto value = bool_property(
                    block.properties, "require_result_bank_capacity")) {
                rule.require_result_bank_capacity = *value;
            }
            if (const auto value = bool_property(
                    block.properties, "uniform_members")) {
                rule.uniform_members = *value;
            }
            rule.require_argument_bank_capacity =
                bool_property(block.properties, "require_argument_bank_capacity").value_or(false);
            rule.required_member_bank = text_property(block.properties, "required_member_bank").value_or("");
            if (const auto value = bool_property(block.properties, "partial_before_stack")) {
                rule.partial_before_stack = *value;
            }
            if (const auto value = bool_property(
                    block.properties, "variadic_functions")) {
                rule.variadic_functions = *value;
            }
            if (const auto value =
                    unsigned_property(block.properties, "max_members")) {
                rule.max_members = *value;
            }
            if (const auto value =
                    list_property(block.properties,
                                  "requires_features")) {
                rule.required_features = *value;
            }
            if (const auto value =
                    list_property(block.properties,
                                  "forbids_features")) {
                rule.forbidden_features = *value;
            }
            if (rule.stack_alignment != 0 &&
                (rule.stack_alignment & (rule.stack_alignment - 1U)) != 0) {
                fail(block.line,
                     "ABI rule stack_alignment must be a power of two");
                return std::nullopt;
            }
            if (rule.max_stack_alignment != 0 &&
                (rule.max_stack_alignment & (rule.max_stack_alignment - 1U)) != 0) {
                fail(block.line,
                     "ABI rule max_stack_alignment must be a power of two");
                return std::nullopt;
            }
            if (rule.cursor_alignment == 0 ||
                (rule.cursor_alignment & (rule.cursor_alignment - 1U)) != 0) {
                fail(block.line,
                     "ABI rule cursor_alignment must be a nonzero power of two");
                return std::nullopt;
            }
            if (const auto applies =
                    list_property(block.properties, "applies_to")) {
                rule.arguments = false;
                rule.fixed_arguments = false;
                rule.variadic_arguments = false;
                rule.results = false;
                for (const auto& direction : *applies) {
                    if (direction == "arguments") {
                        rule.arguments = true;
                        rule.fixed_arguments = true;
                        rule.variadic_arguments = true;
                    } else if (direction == "fixed_arguments") {
                        rule.arguments = true;
                        rule.fixed_arguments = true;
                    } else if (direction == "variadic_arguments") {
                        rule.arguments = true;
                        rule.variadic_arguments = true;
                    } else if (direction == "results") {
                        rule.results = true;
                    } else {
                        fail(block.line,
                             "ABI rule applies_to accepts only 'arguments', "
                             "'fixed_arguments', 'variadic_arguments', and "
                             "'results'");
                        return std::nullopt;
                    }
                }
                if (!rule.arguments && !rule.results) {
                    fail(block.line,
                         "ABI rule applies_to must not be empty");
                    return std::nullopt;
                }
            }
            if (const auto failure =
                    text_property(block.properties, "register_failure")) {
                const auto parsed =
                    abi_failure(*failure, block.line);
                if (!parsed) return std::nullopt;
                rule.failure_override = true;
                rule.failure = *parsed;
            }
            // Who copies an argument that the rule passes by reference.
            if (const auto found = block.properties.find("copy");
                found != block.properties.end()) {
                const auto copy = text_property(block.properties, "copy");
                if (!copy || (*copy != "caller" && *copy != "callee")) {
                    fail(found->second.line,
                         "ABI rule copy must be \"caller\" or \"callee\"");
                    return std::nullopt;
                }
                if (rule.action != AbiRuleAction::Indirect || rule.results) {
                    fail(found->second.line,
                         "ABI rule copy applies only to an \"indirect\" rule "
                         "for arguments");
                    return std::nullopt;
                }
                rule.callee_copies = *copy == "callee";
            }
            result.rules.push_back(std::move(rule));
        }

        block_kind_ = "variadic_state";
        for (const auto& block : blocks.variadic_states) {
            current_block_ = &block;
            if (!known_properties(
                    block.properties,
                    {"type", "kind", "cursor", "base", "stride", "limit",
                     "alignment", "llvm_va_list_offset", "fields",
                     "requires_features", "forbids_features"})) {
                return std::nullopt;
            }
            AbiVariadicState state;
            state.canonical_name = block.name;
            state.required_features =
                list_property(block.properties, "requires_features").value_or(
                    std::vector<std::string>{});
            state.forbidden_features =
                list_property(block.properties, "forbids_features").value_or(
                    std::vector<std::string>{});
            const auto type = text_property(block.properties, "type", block.line);
            const auto kind = text_property(block.properties, "kind", block.line);
            if (!type || type->empty() || !kind || !error_.empty()) {
                if (type && type->empty() && error_.empty()) {
                    fail(block.line,
                         "ABI variadic-state type must not be empty");
                }
                return std::nullopt;
            }
            state.type = *type;
            if (*kind == "cursor_offset") {
                state.kind = AbiVariadicStateKind::CursorOffset;
            } else if (*kind == "stack_address") {
                state.kind = AbiVariadicStateKind::StackAddress;
            } else if (*kind == "cursor_address") {
                state.kind = AbiVariadicStateKind::CursorAddress;
            } else if (*kind == "register_save_address") {
                state.kind = AbiVariadicStateKind::RegisterSaveAddress;
            } else if (*kind == "record_address") {
                state.kind = AbiVariadicStateKind::RecordAddress;
            } else {
                fail(block.line,
                     "ABI variadic-state kind must be 'cursor_offset', "
                     "'stack_address', 'cursor_address', "
                     "'register_save_address', or 'record_address'");
                return std::nullopt;
            }
            const bool record = state.kind == AbiVariadicStateKind::RecordAddress;
            if (const auto fields = list_property(block.properties, "fields")) {
                state.field_names = *fields;
            }
            if (record != block.properties.contains("fields") ||
                (record && state.field_names.empty())) {
                fail(block.line,
                     "ABI variadic state fields are required by, and only "
                     "valid for, a record_address state");
                return std::nullopt;
            }
            static constexpr const char* cursor_properties[] = {
                "cursor", "base", "stride", "limit", "llvm_va_list_offset"};
            if (record &&
                (!state.type.ends_with('*') ||
                 std::any_of(std::begin(cursor_properties),
                             std::end(cursor_properties),
                             [&](const char* spelling) {
                                 return block.properties.contains(spelling);
                             }))) {
                fail(block.line,
                     "ABI variadic record_address state requires a pointer "
                     "type and takes no cursor, base, stride, limit, or "
                     "llvm_va_list_offset");
                return std::nullopt;
            }
            state.cursor =
                text_property(block.properties, "cursor").value_or("");
            if (const auto value =
                    signed_property(block.properties, "base")) {
                state.base = *value;
            }
            if (const auto value =
                    signed_property(block.properties, "stride")) {
                state.stride = *value;
            }
            state.limit = unsigned_property(block.properties, "limit");
            if (state.limit && state.cursor.empty()) {
                fail(block.line,
                     "ABI variadic state limit requires a cursor");
                return std::nullopt;
            }
            if (const auto value =
                    unsigned_property(block.properties, "alignment")) {
                state.alignment = *value;
            }
            state.llvm_va_list_offset = unsigned_property(
                block.properties, "llvm_va_list_offset");
            // Without a cursor, n is 0 and the state is its base.
            if (state.cursor.empty() != (state.stride == 0) &&
                state.kind != AbiVariadicStateKind::StackAddress) {
                fail(block.line,
                     "ABI variadic state with a cursor requires a nonzero "
                     "stride, and one without a cursor no stride");
                return std::nullopt;
            }
            if (state.alignment == 0 ||
                (state.alignment & (state.alignment - 1U)) != 0) {
                fail(block.line,
                     "ABI variadic-state alignment must be a nonzero power of two");
                return std::nullopt;
            }
            result.variadic_states.push_back(std::move(state));
        }

        std::unordered_set<std::string> variadic_shadow_names;
        block_kind_ = "variadic_shadow";
        for (const auto& block : blocks.variadic_shadows) {
            current_block_ = &block;
            if (!variadic_shadow_names.insert(block.name).second) {
                fail(block.line, "duplicate ABI variadic shadow '" +
                                     block.name + "'");
                return std::nullopt;
            }
            if (!known_properties(
                    block.properties,
                    {"source_bank", "target_bank", "fixed_arguments",
                     "unnamed_arguments"})) {
                return std::nullopt;
            }
            AbiVariadicShadow shadow;
            shadow.canonical_name = block.name;
            const auto source =
                text_property(block.properties, "source_bank", block.line);
            const auto target =
                text_property(block.properties, "target_bank", block.line);
            if (!source || source->empty() || !target || target->empty() ||
                !error_.empty()) {
                fail(block.line,
                     "ABI variadic shadow requires nonempty source and "
                     "target banks");
                return std::nullopt;
            }
            shadow.source_bank = *source;
            shadow.target_bank = *target;
            if (const auto value = bool_property(
                    block.properties, "fixed_arguments")) {
                shadow.fixed_arguments = *value;
            }
            if (const auto value = bool_property(
                    block.properties, "unnamed_arguments")) {
                shadow.unnamed_arguments = *value;
            }
            if (!shadow.fixed_arguments && !shadow.unnamed_arguments) {
                fail(block.line,
                     "ABI variadic shadow must apply to fixed or unnamed "
                     "arguments");
                return std::nullopt;
            }
            result.variadic_shadows.push_back(std::move(shadow));
        }
        current_block_ = nullptr;

        if (!error_.empty()) return std::nullopt;
        const auto power_of_two = [](unsigned value) {
            return value != 0 && (value & (value - 1U)) == 0;
        };
        if (!power_of_two(result.stack_alignment) ||
            !power_of_two(result.stack_slot_bytes)) {
            fail(line, "ABI stack_alignment and stack_slot_bytes must be "
                       "nonzero powers of two");
            return std::nullopt;
        }
        if (result.variadic_stack_slot_bytes &&
            (!power_of_two(result.variadic_stack_slot_bytes) ||
             result.variadic_stack_slot_bytes < result.stack_slot_bytes ||
             !result.variadic_supported || result.stack_layout != AbiStackLayout::Packed ||
             !result.variadic_home_bank.empty())) {
            fail(line, "variadic_stack_slot_bytes needs a power of two at least stack_slot_bytes, "
                       "a packed variadic ABI and no home bank");
            return std::nullopt;
        }
        result.no_caller = bool_property(properties, "no_caller").value_or(false);
        if (result.no_caller) {
            result.compilation_selectable = false;
            if (result.return_address_bytes || result.link_word || properties.contains("interrupt") ||
                result.private_carrier_bits) {
                fail(line, "no_caller ABI cannot have a return address, interrupt or private calls");
                return std::nullopt;
            }
        }
        if (const auto names = list_property(properties, "interrupt")) {
            if (names->empty() || std::ranges::any_of(*names, &std::string::empty)) {
                fail(line, "interrupt requires nonempty names");
                return std::nullopt;
            }
            result.interrupt = *names;
            result.compilation_selectable = result.function_selectable = false;
            result.entry_stack_residue = unsigned_property(properties, "entry_stack_residue");
            if (result.entry_stack_residue && *result.entry_stack_residue >= result.stack_alignment) {
                fail(line, "entry_stack_residue must be less than stack_alignment");
                return std::nullopt;
            }
            result.save_exception_state = bool_property(properties, "save_exception_state").value_or(false);
            result.required_features = list_property(properties, "requires_features").value_or(std::vector<std::string>{});
            result.forbidden_features = list_property(properties, "forbids_features").value_or(std::vector<std::string>{});
            if (auto problem = feature_problem(*target_info, result.required_features, "interrupt ABI")) {
                fail(line, *problem);
                return std::nullopt;
            }
            for (const auto& feature : result.forbidden_features)
                if (auto problem = feature_problem(*target_info, {feature}, "interrupt ABI")) {
                    fail(line, *problem);
                    return std::nullopt;
                }
            using Words = std::vector<std::string>;
            const auto parameters = list_property(properties, "interrupt_parameters").value_or(Words{});
            result.frame_parameter = !parameters.empty();
            result.error_code = parameters == Words{"frame", "error"};
            if (result.frame_parameter && (result.architecture != "x86-64" ||
                (!result.error_code && parameters != Words{"frame"}))) {
                fail(line, "invalid interrupt_parameters for this architecture");
                return std::nullopt;
            }
            const auto words = list_property(properties, "interrupt_return").value_or(Words{});
            if (result.architecture == "x86-64" && words == Words{"iretq"})
                result.interrupt_return = InterruptReturn::Iretq;
            else if (result.architecture == "arm" && words == Words{"movs", "pc", "lr"})
                result.interrupt_return = InterruptReturn::ArmMovs;
            else if (result.architecture == "arm" && words.size() == 4 &&
                     words[0] == "subs" && words[1] == "pc" && words[2] == "lr" &&
                     (words[3] == "4" || words[3] == "8")) {
                result.interrupt_return = InterruptReturn::ArmSubs;
                result.return_subtract = words[3] == "4" ? 4 : 8;
            } else if ((result.architecture == "aarch64" || result.architecture == "mips") &&
                       words == Words{"eret"})
                result.interrupt_return = InterruptReturn::Eret;
            else if (result.architecture == "mips" && words == Words{"jr", "k0", "rfe"})
                result.interrupt_return = InterruptReturn::Rfe;
            else if (result.architecture == "riscv" && words == Words{"mret"})
                result.interrupt_return = InterruptReturn::Mret;
            else if (result.architecture == "riscv" && words == Words{"sret"})
                result.interrupt_return = InterruptReturn::Sret;
            else if (result.architecture == "powerpc" && words == Words{"rfi"})
                result.interrupt_return = InterruptReturn::Rfi;
            else if (!words.empty() || result.banks.empty()) {
                fail(line, "invalid interrupt_return for this architecture");
                return std::nullopt;
            }
        } else if (properties.contains("interrupt_return") || properties.contains("interrupt_parameters") ||
                   properties.contains("entry_stack_residue") || properties.contains("save_exception_state") ||
                   properties.contains("requires_features") || properties.contains("forbids_features")) {
            fail(line, "interrupt ABI properties require interrupt names");
            return std::nullopt;
        }
        if ((result.interrupt.empty() || result.frame_parameter) &&
            ((!result.no_caller && result.banks.empty()) || result.rules.empty())) {
            fail(line, "ABI entries require at least one bank and one rule");
            return std::nullopt;
        }
        if (!power_of_two(result.variadic_save_alignment) ||
            !power_of_two(result.variadic_va_list_alignment)) {
            fail(line,
                 "ABI variadic save/va-list alignments must be nonzero "
                 "powers of two");
            return std::nullopt;
        }
        if ((!result.variadic_count_cursor.empty()) !=
                (!result.variadic_count_register.empty()) ||
            (!result.variadic_count_cursor.empty() &&
             result.variadic_count_bits == 0)) {
            fail(line,
                 "ABI variadic count requires cursor, register, and nonzero "
                 "bit width together");
            return std::nullopt;
        }
        if (!result.variadic_home_bank.empty() &&
            result.variadic_home_stride == 0) {
            fail(line,
                 "ABI variadic home bank requires a nonzero stride");
            return std::nullopt;
        }
        if (result.variadic_home_base < 0 &&
            result.variadic_home_bank.empty()) {
            fail(line, "a negative variadic_home_base requires a home bank");
            return std::nullopt;
        }
        if (!result.variadic_supported &&
            (!result.variadic_states.empty() ||
             !result.variadic_shadows.empty() ||
             !result.variadic_count_cursor.empty() ||
             !result.variadic_save_banks.empty() ||
             !result.variadic_home_bank.empty())) {
            fail(line,
                 "ABI variadic policy requires variadic_supported = true");
            return std::nullopt;
        }
        std::vector<AbiEntry> entries;
        if (address_bits) {
            result.address_bits = *address_bits;
            entries.push_back(std::move(result));
        } else {
            for (const auto bits : triple_address_widths(result.architecture)) {
                auto& entry = entries.emplace_back(result);
                entry.address_bits = bits;
                entry.address_bits_from_triple = true;
            }
        }
        for (auto& entry : entries) {
            if (!variadic_layout(*target_info, entry, properties, blocks) ||
                !check_abi(*target_info, entry, properties, blocks, line)) {
                return std::nullopt;
            }
            // Keep the partial-preservation spelling equivalent to omitting
            // that storage from the volatile set on every target.
            std::erase_if(entry.call_clobbers, [&](const std::string& reg_name) {
                const auto* reg = find_register(*target_info, reg_name);
                return reg && std::ranges::any_of(
                    entry.call_preserved_views, [&](const std::string& kept) {
                        return find_register(*target_info, kept)->storage ==
                               reg->storage;
                    });
            });
        }
        return entries;
    }

    // Checks the type of each variadic state and, without
    // variadic_va_list_bytes, sizes the va_list area as a record of the
    // states: one with llvm_va_list_offset at that offset, any other after
    // the state before it.
    bool variadic_layout(const TargetInfo& target, AbiEntry& abi,
                         const ModelProperties& properties,
                         const AbiBlocks& blocks) {
        unsigned end{};
        unsigned next{};
        unsigned alignment = abi.variadic_va_list_alignment;
        for (std::size_t index = 0; index < abi.variadic_states.size();
             ++index) {
            const auto& state = abi.variadic_states[index];
            auto data_layout = target.data_layout;
            if (abi.natural_alignment_limit != 0) {
                data_layout.natural_alignment_limit =
                    abi.natural_alignment_limit;
            }
            const auto layout = variadic_state_layout(
                state.type, abi.address_bits, data_layout);
            if (!layout) {
                fail(blocks.variadic_states[index].line,
                     "ABI variadic-state type '" + state.type +
                         "' is not a scalar or pointer type");
                return false;
            }
            const auto [size, field_alignment] = *layout;
            const auto offset =
                state.llvm_va_list_offset
                    ? *state.llvm_va_list_offset
                    : (next + field_alignment - 1U) / field_alignment *
                          field_alignment;
            next = offset + size;
            end = std::max(end, next);
            alignment = std::max(alignment, field_alignment);
        }
        if (!properties.contains("variadic_va_list_bytes") &&
            !abi.variadic_states.empty()) {
            abi.variadic_va_list_bytes =
                (end + alignment - 1U) / alignment * alignment;
        }
        // A record_address state's record holds the other states it names,
        // each at the next offset its type's alignment allows.
        for (std::size_t index = 0; index < abi.variadic_states.size();
             ++index) {
            auto& state = abi.variadic_states[index];
            if (state.kind != AbiVariadicStateKind::RecordAddress) continue;
            const auto line = blocks.variadic_states[index].line;
            auto data_layout = target.data_layout;
            if (abi.natural_alignment_limit != 0) {
                data_layout.natural_alignment_limit =
                    abi.natural_alignment_limit;
            }
            unsigned offset{};
            state.record_alignment = state.alignment;
            for (const auto& name : state.field_names) {
                const auto field = std::find_if(
                    abi.variadic_states.begin(), abi.variadic_states.end(),
                    [&](const AbiVariadicState& candidate) {
                        const auto includes = [](const auto& features, const auto& needed) {
                            return std::ranges::all_of(needed, [&](const auto& feature) {
                                return std::ranges::find(features, feature) != features.end();
                            });
                        };
                        return candidate.canonical_name == name &&
                               includes(state.required_features, candidate.required_features) &&
                               includes(state.forbidden_features, candidate.forbidden_features);
                    });
                if (field == abi.variadic_states.end() ||
                    field->kind == AbiVariadicStateKind::RecordAddress ||
                    std::count(state.field_names.begin(),
                               state.field_names.end(), name) > 1) {
                    fail(line, "ABI variadic state '" + state.canonical_name +
                                   "' fields must each name a distinct non-record state "
                                   "available under the same features");
                    return false;
                }
                const auto [size, field_alignment] = *variadic_state_layout(
                    field->type, abi.address_bits, data_layout);
                offset = (offset + field_alignment - 1U) / field_alignment *
                         field_alignment;
                state.fields.push_back(
                    {AbiStateId{static_cast<std::uint16_t>(
                         field - abi.variadic_states.begin())},
                     offset});
                offset += size;
                state.record_alignment =
                    std::max(state.record_alignment, field_alignment);
            }
            state.record_bytes = (offset + state.record_alignment - 1U) /
                                 state.record_alignment *
                                 state.record_alignment;
        }
        return true;
    }

    // Checks an ABI entry against its architecture and the references among
    // its banks, rules, cursors, and stack regions.
    bool check_abi(const TargetInfo& target, const AbiEntry& abi,
                   const ModelProperties& properties, const AbiBlocks& blocks,
                   unsigned line) {
        const auto model =
            "ABI model '" + abi.canonical_name + "'" +
            (abi.address_bits_from_triple
                 ? " with " + std::to_string(abi.address_bits) +
                       "-bit addresses"
                 : std::string{});
        const auto property_line = [](const ModelProperties& owner,
                                      std::string_view name) {
            return owner.at(std::string(name)).line;
        };
        if (!abi.elf_abi_tag.empty()) {
            const auto tag = std::find_if(
                target.elf_abi_tags.begin(), target.elf_abi_tags.end(),
                [&](const ElfAbiTagEntry& entry) {
                    return entry.name == abi.elf_abi_tag;
                });
            const auto tag_line = property_line(properties, "elf_abi_tag");
            if (tag == target.elf_abi_tags.end()) {
                fail(tag_line, model + " requests ELF ABI tag '" +
                                   abi.elf_abi_tag + "', which " +
                                   std::string(target.architecture) +
                                   " does not define");
                return false;
            }
            if (tag->address_bits != 0 &&
                tag->address_bits != abi.address_bits) {
                fail(tag_line, model + " requests ELF ABI tag '" +
                                   abi.elf_abi_tag + "', which requires " +
                                   std::to_string(tag->address_bits) +
                                   "-bit addresses");
                return false;
            }
        }
        for (std::size_t index = 0; index < abi.banks.size(); ++index) {
            const auto& bank = abi.banks[index];
            const auto& block = blocks.banks[index];
            const auto registers_valid =
                [&](const std::vector<std::string>& names,
                    std::string_view property) {
                    for (const auto& name : names) {
                        const auto* entry = find_register(target, name);
                        if (entry &&
                            entry->register_class == bank.register_class &&
                            entry->bits >= bank.register_bits) {
                            continue;
                        }
                        fail(property_line(block.properties, property),
                             model + " bank '" + bank.canonical_name +
                                 "' property '" + std::string(property) +
                                 "' contains an incompatible register '" +
                                 name + "'");
                        return false;
                    }
                    return true;
                };
            if (!registers_valid(bank.arguments, "arguments") ||
                !registers_valid(bank.results, "results")) {
                return false;
            }
        }
        for (const auto* list : {&abi.call_clobbers, &abi.pic_call_clobbers}) {
            const auto* property =
                list == &abi.call_clobbers ? "call_clobbers" : "pic_call_clobbers";
            for (const auto& clobber : *list) {
                if (clobber != "memory" && clobber != "flags" &&
                    !find_register(target, clobber)) {
                    fail(property_line(properties, property),
                         model + " contains unknown call clobber '" + clobber +
                             "'");
                    return false;
                }
            }
        }
        for (const auto& name : abi.reserved_registers) {
            if (!find_register(target, name)) {
                fail(property_line(properties, "reserved_registers"),
                     model + " reserved_registers names unknown register '" + name + "'");
                return false;
            }
        }
        // A preserved view is part of a register that a call keeps, once.
        std::unordered_set<std::string_view> preserved_storage;
        for (const auto& name : abi.call_preserved_views) {
            const auto* view = find_register(target, name);
            if (!view ||
                !preserved_storage.insert(view->storage).second) {
                fail(property_line(properties, "call_preserved_views"),
                     model + " call_preserved_views names '" + name +
                         "', which is not a register view, or a second view "
                         "of one register");
                return false;
            }
        }
        const auto has_stack_region = [&](AbiStackRegion sought) {
            return std::find(abi.stack_order.begin(), abi.stack_order.end(),
                             sought) != abi.stack_order.end();
        };
        std::unordered_set<std::string_view> slot_cursors;
        bool needs_argument_stack{};
        bool needs_result_stack{};
        const auto validate_features = [&](const auto& item, const std::string& description,
                                           unsigned source_line) {
            for (const auto* features :
                 {&item.required_features, &item.forbidden_features}) {
                for (const auto& feature : *features) {
                    if (target_extension(target, feature)) continue;
                    fail(source_line, description + " names unknown " +
                                        std::string(target.architecture) +
                                        " feature '" + feature + "'");
                    return false;
                }
            }
            std::unordered_set<std::string_view> required_features;
            for (const auto& feature : item.required_features) {
                if (!required_features.insert(feature).second) {
                    fail(source_line, description + " contains a duplicate required feature");
                    return false;
                }
            }
            std::unordered_set<std::string_view> forbidden_features;
            for (const auto& feature : item.forbidden_features) {
                if (!forbidden_features.insert(feature).second ||
                    required_features.contains(feature)) {
                    fail(source_line, description + " contains a duplicate or contradictory forbidden feature");
                    return false;
                }
            }
            return true;
        };
        for (std::size_t index = 0; index < abi.rules.size(); ++index) {
            const auto& rule = abi.rules[index];
            const auto rule_line = blocks.rules[index].line;
            const auto rule_model = model + " rule '" + rule.canonical_name + "'";
            if (!validate_features(rule, rule_model, rule_line)) return false;
            const bool needs_bank =
                rule.action == AbiRuleAction::Direct ||
                rule.action == AbiRuleAction::Split ||
                rule.action == AbiRuleAction::Coerce ||
                rule.action == AbiRuleAction::Indirect;
            if (rule.extension != AbiExtensionKind::None &&
                rule.action != AbiRuleAction::Direct &&
                rule.action != AbiRuleAction::Split &&
                rule.action != AbiRuleAction::Coerce) {
                fail(rule_line,
                     rule_model +
                         " uses extension without a direct register transport");
                return false;
            }
            if (rule.promotion != AbiPromotionKind::None &&
                rule.action != AbiRuleAction::Direct &&
                rule.action != AbiRuleAction::Split &&
                rule.action != AbiRuleAction::Coerce) {
                fail(rule_line,
                     rule_model +
                         " uses promotion without a direct transport");
                return false;
            }
            const auto rule_failure = [&](bool arguments) {
                if (rule.failure_override) return rule.failure;
                return arguments ? abi.argument_register_failure
                                 : abi.result_register_failure;
            };
            if (rule.arguments &&
                (rule.action == AbiRuleAction::Stack ||
                 (needs_bank &&
                  rule_failure(true) != AbiRegisterFailure::Error))) {
                needs_argument_stack = true;
            }
            if (rule.results &&
                (rule.action == AbiRuleAction::Stack ||
                 (needs_bank && rule.action != AbiRuleAction::Indirect &&
                  rule_failure(false) != AbiRegisterFailure::Error))) {
                needs_result_stack = true;
            }
            const auto bank = std::find_if(
                abi.banks.begin(), abi.banks.end(),
                [&](const AbiRegisterBank& candidate) {
                    return candidate.canonical_name == rule.bank;
                });
            if (needs_bank && bank == abi.banks.end()) {
                fail(rule_line,
                     rule_model + " names unknown bank '" + rule.bank + "'");
                return false;
            }
            if (rule.extension != AbiExtensionKind::None &&
                bank != abi.banks.end() &&
                bank->register_class != "integer") {
                fail(rule_line,
                     rule_model +
                         " uses extension with a non-integer register bank");
                return false;
            }
            if (rule.promotion != AbiPromotionKind::None &&
                bank != abi.banks.end() &&
                bank->register_class != "integer") {
                fail(rule_line,
                     rule_model +
                         " uses promotion with a non-integer register bank");
                return false;
            }
            if (!needs_bank && !rule.bank.empty()) {
                fail(rule_line, rule_model + " supplies a bank to an action "
                                             "that does not use one");
                return false;
            }
            if (needs_bank) {
                if (rule.arguments && bank->arguments.empty()) {
                    fail(rule_line,
                         rule_model + " applies to arguments but its bank "
                                      "has no argument registers");
                    return false;
                }
                const auto& result_registers =
                    rule.action == AbiRuleAction::Indirect ? bank->arguments
                                                           : bank->results;
                if (rule.results && result_registers.empty()) {
                    fail(rule_line,
                         rule_model + " applies to results but its bank has "
                                      "no compatible result channel");
                    return false;
                }
                if (abi.stack_layout == AbiStackLayout::Slots &&
                    rule.arguments) {
                    slot_cursors.insert(bank->cursor);
                }
            }
            if (rule.max_bits != 0 && rule.min_bits > rule.max_bits) {
                fail(rule_line,
                     rule_model + " has min_bits greater than max_bits");
                return false;
            }
            if ((rule.action == AbiRuleAction::Split ||
                 rule.action == AbiRuleAction::Coerce) &&
                rule.unit_bits == 0 &&
                (bank == abi.banks.end() || bank->register_bits == 0)) {
                fail(rule_line, rule_model + " requires a nonzero unit_bits "
                                             "or bank register_bits");
                return false;
            }
            if (rule.stack_low_bytes &&
                (!rule.arguments || std::any_of(rule.matches.begin(), rule.matches.end(),
                    [&](AbiValueKind kind) {
                        if (rule.action == AbiRuleAction::Direct &&
                            (kind == AbiValueKind::Integer || kind == AbiValueKind::Pointer)) return false;
                        return kind != AbiValueKind::Aggregate && kind != AbiValueKind::Structure &&
                               kind != AbiValueKind::Union && kind != AbiValueKind::Array &&
                               kind != AbiValueKind::Vector && kind != AbiValueKind::Pair;
                    }))) {
                fail(rule_line, rule_model + " uses stack_low_bytes outside direct integer, pointer, record or vector arguments");
                return false;
            }
            if ((!rule.merge_banks.empty() || !rule.member_banks.empty() ||
                 rule.require_natural_alignment) &&
                rule.action != AbiRuleAction::Flatten) {
                fail(rule_line,
                     rule_model +
                         " uses flatten-only merge/alignment properties");
                return false;
            }
            if (!rule.required_member_bank.empty() && (rule.action != AbiRuleAction::Flatten ||
                std::ranges::find(rule.member_banks, rule.required_member_bank) == rule.member_banks.end())) {
                fail(rule_line, rule_model + " requires a bank outside member_banks");
                return false;
            }
            if (rule.require_result_bank_capacity &&
                (rule.action != AbiRuleAction::Flatten || !rule.results)) {
                fail(rule_line, rule_model + " uses require_result_bank_capacity without flattening results");
                return false;
            }
            if ((rule.uniform_members || rule.max_members != ~0U) &&
                rule.action != AbiRuleAction::Flatten) {
                fail(rule_line, rule_model + " uses uniform_members or "
                                             "max_members without flatten");
                return false;
            }
            if (rule.uniform_members && !rule.merge_banks.empty()) {
                fail(rule_line, rule_model + " cannot merge uniform members");
                return false;
            }
            std::unordered_set<std::string_view> member_names;
            for (const auto& member_name : rule.member_banks) {
                if (member_name.empty() ||
                    std::none_of(abi.banks.begin(), abi.banks.end(),
                                 [&](const AbiRegisterBank& candidate) {
                                     return candidate.canonical_name ==
                                            member_name;
                                 }) ||
                    !member_names.insert(member_name).second) {
                    fail(rule_line, rule_model + " has an empty, duplicate, "
                                                 "or unknown member bank");
                    return false;
                }
            }
            if (!rule.merge_banks.empty() && rule.unit_bits == 0) {
                fail(rule_line, rule_model + " requires nonzero unit_bits "
                                             "when merge_banks is present");
                return false;
            }
            if (!rule.padding_bank.empty() &&
                (rule.merge_banks.empty() ||
                 std::none_of(abi.banks.begin(), abi.banks.end(),
                              [&](const AbiRegisterBank& candidate) {
                                  return candidate.canonical_name ==
                                         rule.padding_bank;
                              }))) {
                fail(rule_line, rule_model + " names a padding bank without "
                                             "merge_banks or an unknown one");
                return false;
            }
            std::unordered_set<std::string_view> full_chunk_names;
            for (const auto& name : rule.merge_full_chunk_banks) {
                if (rule.padding_bank.empty() ||
                    !full_chunk_names.insert(name).second ||
                    std::ranges::find(rule.merge_banks, name) == rule.merge_banks.end()) {
                    fail(rule_line, rule_model + " requires merge_full_chunk_banks "
                                    "to name distinct merge banks and a padding_bank");
                    return false;
                }
            }
            std::unordered_set<std::string_view> merge_names;
            for (const auto& merge_name : rule.merge_banks) {
                const auto merge_bank = std::find_if(
                    abi.banks.begin(), abi.banks.end(),
                    [&](const AbiRegisterBank& candidate) {
                        return candidate.canonical_name == merge_name;
                    });
                if (merge_name.empty() || merge_bank == abi.banks.end() ||
                    !merge_names.insert(merge_name).second) {
                    fail(rule_line, rule_model + " has an empty, duplicate, "
                                                 "or unknown merge bank");
                    return false;
                }
                if (merge_bank->register_bits < rule.unit_bits) {
                    fail(rule_line, rule_model + " has a merge bank narrower "
                                                 "than unit_bits");
                    return false;
                }
            }
            if (bank != abi.banks.end() &&
                (rule.action == AbiRuleAction::Split ||
                 rule.action == AbiRuleAction::Coerce) &&
                rule.unit_bits > bank->register_bits) {
                fail(rule_line, rule_model + " has unit_bits wider than its "
                                             "register bank");
                return false;
            }
            if ((rule.cursor_alignment != 1 || rule.cursor_alignment_value ||
                 rule.cursor_advance != 0) &&
                !needs_bank && rule.action != AbiRuleAction::Flatten) {
                fail(rule_line, rule_model + " uses cursor policy without a "
                                             "register bank");
                return false;
            }
            std::unordered_set<std::string_view> required_unused_names;
            for (const auto& required : rule.requires_unused_banks) {
                const auto known = std::find_if(
                    abi.banks.begin(), abi.banks.end(),
                    [&](const AbiRegisterBank& candidate) {
                        return candidate.canonical_name == required;
                    });
                if (required.empty() || known == abi.banks.end() ||
                    !required_unused_names.insert(required).second) {
                    fail(rule_line,
                         rule_model + " has an empty, duplicate, or unknown "
                                      "required-unused bank");
                    return false;
                }
            }
            if (bank != abi.banks.end() &&
                rule.carrier_bits > bank->register_bits) {
                fail(rule_line, rule_model + " has carrier_bits wider than "
                                             "its register bank");
                return false;
            }
            if (bank != abi.banks.end() &&
                rule.action == AbiRuleAction::Indirect &&
                bank->register_bits < abi.address_bits) {
                fail(rule_line, rule_model + " uses an indirect bank narrower "
                                             "than address_bits");
                return false;
            }
            if (rule.action == AbiRuleAction::Indirect &&
                rule.unit_bits != 0 && rule.unit_bits % 8U != 0) {
                fail(rule_line, rule_model + " indirect unit_bits must be "
                                             "byte-addressable");
                return false;
            }
        }
        if (abi.stack_layout == AbiStackLayout::Slots &&
            slot_cursors.size() > 1) {
            fail(line, model + " uses positional stack slots but its "
                               "argument banks do not share one cursor");
            return false;
        }
        if (needs_argument_stack &&
            !has_stack_region(AbiStackRegion::Arguments)) {
            fail(line, model + " can place arguments on the stack but "
                               "stack_order omits 'arguments'");
            return false;
        }
        if (needs_result_stack &&
            !has_stack_region(AbiStackRegion::Results)) {
            fail(line, model + " can place results on the stack but "
                               "stack_order omits 'results'");
            return false;
        }
        const auto bank_named = [&](std::string_view name)
            -> const AbiRegisterBank* {
            const auto found = std::find_if(
                abi.banks.begin(), abi.banks.end(),
                [&](const AbiRegisterBank& bank) {
                    return bank.canonical_name == name;
                });
            return found == abi.banks.end() ? nullptr : &*found;
        };
        const auto cursor_known = [&](std::string_view cursor) {
            return std::any_of(
                abi.banks.begin(), abi.banks.end(),
                [&](const AbiRegisterBank& bank) {
                    return bank.cursor == cursor;
                });
        };
        if (!abi.variadic_count_cursor.empty()) {
            const auto* count_register =
                find_register(target, abi.variadic_count_register);
            if (!cursor_known(abi.variadic_count_cursor) || !count_register ||
                count_register->bits < abi.variadic_count_bits) {
                fail(property_line(properties, "variadic_count_register"),
                     model + " has an invalid variadic count "
                             "cursor/register");
                return false;
            }
        }
        for (std::size_t index = 0; index < abi.variadic_shadows.size();
             ++index) {
            const auto& shadow = abi.variadic_shadows[index];
            const auto* source = bank_named(shadow.source_bank);
            const auto* destination = bank_named(shadow.target_bank);
            if (!source || !destination ||
                source->cursor != destination->cursor ||
                destination->arguments.size() < source->arguments.size()) {
                fail(blocks.variadic_shadows[index].line,
                     model + " variadic shadow '" + shadow.canonical_name +
                         "' requires compatible banks sharing one cursor");
                return false;
            }
        }
        for (const auto& bank_name : abi.variadic_save_banks) {
            const auto* bank = bank_named(bank_name);
            if (!bank || bank->arguments.empty()) {
                fail(property_line(properties, "variadic_save_banks"),
                     model + " variadic_save_banks contains unknown or "
                             "empty bank '" + bank_name + "'");
                return false;
            }
        }
        if (!abi.variadic_home_bank.empty()) {
            const auto* bank = bank_named(abi.variadic_home_bank);
            if (!bank || bank->arguments.empty()) {
                fail(property_line(properties, "variadic_home_bank"),
                     model + " has an invalid variadic home bank");
                return false;
            }
            // A callee home area lies wholly below the incoming arguments.
            if (abi.variadic_home_base < 0 &&
                abi.variadic_home_base +
                        static_cast<std::int64_t>(bank->arguments.size()) *
                            abi.variadic_home_stride >
                    0) {
                fail(property_line(properties, "variadic_home_base"),
                     model + " places variadic home slots on both sides of "
                             "the incoming arguments");
                return false;
            }
        }
        for (std::size_t index = 0; index < abi.variadic_states.size();
             ++index) {
            const auto& state = abi.variadic_states[index];
            const auto declared = blocks.variadic_states[index].line;
            if (!validate_features(state, model + " variadic state '" + state.canonical_name + "'", declared))
                return false;
            const auto disjoint = [](const auto& lhs, const auto& rhs) {
                return std::ranges::any_of(lhs.required_features, [&](const auto& feature) {
                    return std::ranges::find(rhs.forbidden_features, feature) !=
                           rhs.forbidden_features.end();
                });
            };
            for (const auto& previous : std::span(abi.variadic_states).first(index)) {
                if (previous.canonical_name == state.canonical_name &&
                    !disjoint(previous, state) && !disjoint(state, previous)) {
                    fail(declared, "duplicate ABI variadic state '" + state.canonical_name +
                               "' with overlapping features");
                    return false;
                }
            }
            if ((!state.cursor.empty() && !cursor_known(state.cursor)) ||
                (state.kind == AbiVariadicStateKind::RegisterSaveAddress &&
                 abi.variadic_save_banks.empty()) ||
                (state.llvm_va_list_offset &&
                 (*state.llvm_va_list_offset >= abi.variadic_va_list_bytes ||
                  abi.variadic_va_list_bytes == 0))) {
                fail(blocks.variadic_states[index].line,
                     model + " has invalid variadic state '" +
                         state.canonical_name + "'");
                return false;
            }
        }
        return true;
    }

    std::optional<OptionValue> option_value(
        const std::string& name, const ModelProperty& property) {
        switch (property.value.kind) {
        case ModelValue::Kind::Boolean: return property.value.boolean;
        case ModelValue::Kind::Integer:
            if (property.value.negative) {
                fail(property.line, "compiler option property '" + name +
                                        "' cannot be negative");
                return std::nullopt;
            }
            return property.value.integer;
        case ModelValue::Kind::Text: return property.value.text;
        case ModelValue::Kind::List:
        case ModelValue::Kind::Groups:
            fail(property.line,
                 "compiler option property '" + name +
                     "' cannot have a list value");
            return std::nullopt;
        }
        return std::nullopt;
    }

    bool collect_option_properties(
        const ModelProperties& properties,
        std::initializer_list<std::string_view> reserved,
        std::vector<OptionAssignment>& result) {
        for (const auto& [name, property] : properties) {
            if (std::find(reserved.begin(), reserved.end(), name) !=
                reserved.end()) {
                continue;
            }
            if (!name.starts_with("f.") && !name.starts_with("m.") &&
                !name.starts_with("w.")) {
                fail(property.line, "unknown model property '" + name + "'");
                return false;
            }
            auto value = option_value(name, property);
            if (!value) return false;
            result.push_back(
                {name, std::move(*value),
                 position(property.line)});
        }
        std::sort(result.begin(), result.end(),
                  [](const OptionAssignment& left,
                     const OptionAssignment& right) {
                      return left.name < right.name;
                  });
        return true;
    }

    std::optional<OptimizationEntry> make_optimization(
        std::string name, const ModelProperties& properties, unsigned) {
        OptimizationEntry result;
        result.canonical_name = std::move(name);
        result.inherits = names_property(properties, "inherits");
        if (const auto it = properties.find("targets"); it != properties.end() &&
            it->second.value.kind == ModelValue::Kind::Text && it->second.value.text == "none") {
            result.no_targets = true;
        } else if (const auto targets = list_property(properties, "targets")) {
            result.targets = *targets;
        }
        if (!collect_option_properties(
                properties, {"inherits", "targets"}, result.options)) {
            return std::nullopt;
        }
        if (!error_.empty()) return std::nullopt;
        return result;
    }

    std::optional<ProfileEntry> make_profile(
        std::string name, const ModelProperties& properties, unsigned) {
        ProfileEntry result;
        result.canonical_name = std::move(name);
        if (const auto value = list_property(properties, "default_for")) {
            result.default_for = *value;
        }
        if (const auto value = list_property(properties, "reserved_registers")) {
            result.reserved_registers = *value;
        }
        if (const auto unit = unsigned_property(properties, "minimum_protection_unit")) {
            if (!std::has_single_bit(*unit)) {
                fail(properties.at("minimum_protection_unit").line,
                     "minimum_protection_unit must be a power of two in bytes");
                return std::nullopt;
            }
            result.minimum_protection_unit = *unit;
        }
        result.tls_models = list_property(properties, "tls_models");
        if (result.tls_models) {
            for (const auto& model : *result.tls_models) {
                if (model != "local-exec" && model != "initial-exec" &&
                    model != "local-dynamic" && model != "global-dynamic") {
                    fail(properties.at("tls_models").line, "unknown TLS model '" + model + "'");
                    return std::nullopt;
                }
            }
        }
        if (const auto entries = list_property(properties, "known_registers")) {
            const auto line = properties.at("known_registers").line;
            for (const auto& entry : *entries) {
                const auto equal = entry.find('=');
                auto digits = std::string_view(entry).substr(equal == std::string::npos ? entry.size() : equal + 1);
                const bool hex = digits.starts_with("0x") || digits.starts_with("0X");
                if (hex) digits.remove_prefix(2);
                std::uint64_t value{};
                const auto [end, error] =
                    std::from_chars(digits.data(), digits.data() + digits.size(), value, hex ? 16 : 10);
                if (equal == 0 || error != std::errc{} || end != digits.data() + digits.size()) {
                    fail(line, "known_registers expects 'register=value' with an unsigned value of up to 64 bits, got '" +
                                   entry + "'");
                    return std::nullopt;
                }
                auto reg = entry.substr(0, equal);
                if (std::ranges::find(result.known_registers, reg, &ProfileEntry::KnownRegister::name) !=
                    result.known_registers.end()) {
                    fail(line, "duplicate known_registers entry for '" + reg + "'");
                    return std::nullopt;
                }
                result.known_registers.push_back({std::move(reg), value});
            }
        }
        result.target = text_property(properties, "target");
        result.abi = text_property(properties, "abi");
        result.mangling = text_property(properties, "mangling");
        result.optimization = text_property(properties, "optimization");
        result.debug = text_property(properties, "debug");
        result.unwind = text_property(properties, "unwind");
        result.constructors = text_property(properties, "constructors");
        result.destructors = text_property(properties, "destructors");
        if (!floating_environment(properties, result.floating_environment) ||
            !collect_option_properties(
                properties,
                {"default_for", "reserved_registers", "known_registers", "target", "abi", "mangling", "optimization",
                 "debug", "unwind", "data_bases", "minimum_protection_unit", "tls_models", "fp_traps", "fp_denormal_operand",
                 "fp_denormal_result", "constructors", "destructors"},
                result.options)) {
            return std::nullopt;
        }
        // data_bases is the profile spelling of -mdata-bases.
        if (const auto names = list_property(properties, "data_bases")) {
            const auto line = properties.at("data_bases").line;
            if (properties.contains("m.data-bases")) {
                fail(line, "profile sets both data_bases and m.data-bases");
                return std::nullopt;
            }
            std::string value;
            for (const auto& entry : *names) {
                if (entry.empty() || entry.find(',') != std::string::npos) {
                    fail(line, "profile data_bases must list entry names");
                    return std::nullopt;
                }
                value += (value.empty() ? "" : ",") + entry;
            }
            result.options.push_back({"m.data-bases",
                                      value.empty() ? "none" : value,
                                      position(line)});
            std::sort(result.options.begin(), result.options.end(),
                      [](const OptionAssignment& left,
                         const OptionAssignment& right) {
                          return left.name < right.name;
                      });
        }
        if (!error_.empty()) return std::nullopt;
        return result;
    }

    std::optional<UnwindEntry> make_unwind(
        const std::string& name, const ModelProperties& properties,
        const std::vector<AbiNestedBlock>& fields, unsigned line) {
        UnwindEntry result;
        result.canonical_name = name;
        const auto format = text_property(properties, "format", line);
        if (!format) return std::nullopt;
        if (*format == "cfi" || *format == "seh" || *format == "ehabi") {
            result.format = *format == "cfi" ? UnwindFormat::Cfi :
                            *format == "ehabi" ? UnwindFormat::Ehabi : UnwindFormat::Seh;
            if (!fields.empty()) fail(fields.front().line, "unwind fields require format 'records'");
            if (!known_properties(properties, {"format"})) return std::nullopt;
            return result;
        }
        if (*format != "records") {
            fail(properties.at("format").line, "unknown unwind format '" + *format + "'");
            return std::nullopt;
        }
        result.format = UnwindFormat::Records;
        if (!known_properties(properties, {"format", "section", "granularity", "cfa_registers",
                "frame_registers", "registers", "all_saves", "save_order", "save_stride"}))
            return std::nullopt;
        const auto section = text_property(properties, "section", line);
        if (!section) return std::nullopt;
        if (section->empty() || section->find_first_of("\"\\\n\r") != std::string::npos)
            fail(line, "invalid unwind section name");
        result.section = *section;
        if (const auto granularity = text_property(properties, "granularity")) {
            result.ranges = *granularity == "range";
            if (!result.ranges && *granularity != "function")
                fail(line, "unwind granularity must be 'function' or 'range'");
        }
        result.cfa_registers = list_property(properties, "cfa_registers");
        if (auto list = list_property(properties, "frame_registers")) result.frame_registers = std::move(*list);
        if (auto list = list_property(properties, "registers")) result.registers = std::move(*list);
        result.all_saves = bool_property(properties, "all_saves").value_or(true);
        const auto order = text_property(properties, "save_order");
        const auto stride = unsigned_property(properties, "save_stride");
        if (order) {
            if (*order != "ascending" && *order != "descending")
                fail(line, "unwind save_order must be 'ascending' or 'descending'");
            if (!stride || !*stride) fail(line, "unwind save_order requires a positive save_stride");
            else result.stride = *order == "ascending" ? *stride : -std::int64_t{*stride};
        } else if (stride) fail(line, "unwind save_stride requires save_order");

        using enum UnwindFact;
        static constexpr std::pair<std::string_view, UnwindFact> facts[] = {
            {"start", Start}, {"end", End}, {"length", Length}, {"cfa_register", CfaRegister},
            {"cfa_offset", CfaOffset}, {"frame_register", FrameRegister}, {"frame_offset", FrameOffset},
            {"ra_offset", ReturnAddress}, {"saved_mask", SavedMask}, {"save_base", SaveBase},
        };
        std::set<std::string> names;
        for (const auto& block : fields) {
            if (!names.insert(block.name).second) fail(block.line, "duplicate unwind field '" + block.name + "'");
            const auto& props = block.properties;
            if (!known_properties(props, {"value", "width", "signed", "scale", "absent", "address"}))
                return std::nullopt;
            auto& field = result.fields.emplace_back();
            field.name = block.name;
            const auto value = text_property(props, "value", block.line);
            if (!value) return std::nullopt;
            if (value->starts_with("save:") && value->size() > 5) {
                field.fact = Save;
                field.reg = value->substr(5);
            } else {
                const auto it = std::ranges::find_if(facts, [&](auto pair) { return pair.first == *value; });
                if (it == std::end(facts)) fail(block.line, "unknown unwind fact '" + *value + "'");
                else field.fact = it->second;
            }
            const auto width = unsigned_property(props, "width");
            if (!width) fail(block.line, "missing required model property 'width'");
            else if (*width != 1 && *width != 2 && *width != 4 && *width != 8)
                fail(block.line, "unwind field width must be 1, 2, 4, or 8");
            if (!error_.empty()) return std::nullopt;
            field.width = *width;
            field.is_signed = bool_property(props, "signed").value_or(false);
            field.scale = unsigned_property(props, "scale").value_or(1);
            if (!field.scale) fail(block.line, "unwind field scale must be positive");
            if (const auto address = text_property(props, "address")) {
                field.pc_relative = *address == "pc_relative";
                if (field.fact != Start && field.fact != End)
                    fail(block.line, "address requires a start or end field");
                if (!field.pc_relative && *address != "absolute")
                    fail(block.line, "unwind field address must be 'absolute' or 'pc_relative'");
            }
            if (props.contains("absent")) {
                const auto& absent = props.at("absent").value;
                const auto bits = 8 * field.width - unsigned(field.is_signed);
                if (absent.kind != ModelValue::Kind::Integer ||
                    (absent.negative ? !field.is_signed || absent.integer > (std::uint64_t{1} << bits)
                                     : bits < 64 && absent.integer >= (std::uint64_t{1} << bits)))
                    fail(block.line, "absent value does not fit unwind field '" + field.name + "'");
                field.absent = absent.negative ? -absent.integer : absent.integer;
            }
        }
        if (fields.empty()) fail(line, "unwind records require at least one field");
        return result;
    }

    std::optional<DebugEntry> make_debug(
        std::string name, const ModelProperties& properties, unsigned line) {
        if (!known_properties(properties,
                              {"format", "version", "frame_section", "lines",
                               "frames", "variables", "types"})) {
            return std::nullopt;
        }
        DebugEntry result;
        result.canonical_name = std::move(name);
        const auto line_of = [&](const char* property) {
            return properties.at(property).line;
        };
        const auto format = text_property(properties, "format", line);
        if (!format) return std::nullopt;
        if (*format != "dwarf") {
            fail(line_of("format"), "unknown debug format '" + *format +
                                        "'; the implemented format is 'dwarf'");
            return std::nullopt;
        }
        if (const auto version = unsigned_property(properties, "version")) {
            if (*version != 5) {
                fail(line_of("version"),
                     "the dwarf debug format implements version 5");
                return std::nullopt;
            }
            result.version = *version;
        }
        if (const auto section = text_property(properties, "frame_section")) {
            if (*section != "debug_frame" && *section != "eh_frame") {
                fail(line_of("frame_section"),
                     "debug frame_section must be 'debug_frame' or 'eh_frame'");
                return std::nullopt;
            }
            result.eh_frame = *section == "eh_frame";
        }
        const std::pair<const char*, bool*> contents[] = {
            {"lines", &result.lines},
            {"frames", &result.frames},
            {"variables", &result.variables},
            {"types", &result.types},
        };
        for (const auto& [property, flag] : contents) {
            if (const auto value = bool_property(properties, property)) {
                *flag = *value;
            }
        }
        if (!error_.empty()) return std::nullopt;
        return result;
    }

    std::optional<DataBaseEntry> make_data_base(
        std::string name, const ModelProperties& properties, unsigned line) {
        if (!known_properties(properties,
                              {"base", "sections", "max_size", "kinds",
                               "external"})) {
            return std::nullopt;
        }
        DataBaseEntry result;
        result.canonical_name = std::move(name);
        const auto line_of = [&](const char* property) {
            return properties.at(property).line;
        };
        const auto base = text_property(properties, "base", line);
        if (!base) return std::nullopt;
        if (std::none_of(all_targets().begin(), all_targets().end(),
                         [&](const TargetInfo* target) {
                             return find_register(*target, *base) != nullptr;
                         })) {
            fail(line_of("base"), "unknown register '" + *base + "'");
            return std::nullopt;
        }
        result.base = *base;
        result.base_source = position(line_of("base"));
        if (!properties.contains("sections")) {
            fail(line, "missing required model property 'sections'");
            return std::nullopt;
        }
        auto sections = list_property(properties, "sections");
        if (!sections) return std::nullopt;
        if (sections->empty() || sections->size() > 2) {
            fail(line_of("sections"),
                 "data_base sections must name one or two sections");
            return std::nullopt;
        }
        for (const auto& section : *sections) {
            if (section.empty()) {
                fail(line_of("sections"),
                     "data_base section names cannot be empty");
                return std::nullopt;
            }
        }
        if (sections->size() == 2 && sections->front() == sections->back()) {
            fail(line_of("sections"),
                 "data_base sections list '" + sections->front() + "' twice");
            return std::nullopt;
        }
        result.sections = std::move(*sections);
        if (const auto size = unsigned_property(properties, "max_size")) {
            result.max_size = *size;
        }
        if (const auto kinds = list_property(properties, "kinds")) {
            result.writable = false;
            for (const auto& kind : *kinds) {
                bool* flag = kind == "writable" ? &result.writable
                             : kind == "readonly" ? &result.readonly
                             : kind == "literal"  ? &result.literal
                                                  : nullptr;
                if (!flag) {
                    fail(line_of("kinds"),
                         "unknown data_base kind '" + kind +
                             "'; the kinds are writable, readonly, and "
                             "literal");
                    return std::nullopt;
                }
                if (*flag) {
                    fail(line_of("kinds"),
                         "data_base kinds list '" + kind + "' twice");
                    return std::nullopt;
                }
                *flag = true;
            }
        }
        if (const auto external = bool_property(properties, "external")) {
            result.external = *external;
        }
        if (!error_.empty()) return std::nullopt;
        return result;
    }

    std::optional<AddressSpaceEntry> make_address_space(
        std::string name, const ModelProperties& properties, unsigned line) {
        if (!known_properties(properties, {"bits", "base", "base_object", "byte_order"}))
            return std::nullopt;
        const auto width = properties.find("bits");
        const auto* bits = width == properties.end() ? nullptr : &width->second.value;
        if (!bits || bits->kind != ModelValue::Kind::Integer || bits->negative ||
            (bits->integer != 8 && bits->integer != 16 && bits->integer != 32 && bits->integer != 64)) {
            fail(bits ? width->second.line : line,
                 "address_space '" + name + "' requires a stored width of 8, 16, 32, or 64 bits");
            return std::nullopt;
        }
        AddressSpaceEntry result;
        result.canonical_name = std::move(name);
        result.pointer_bits = static_cast<unsigned>(bits->integer);
        result.readable = result.writable = result.executable = true;
        result.abi_transport = result.native_lowering = true;
        if (const auto base = properties.find("base"); base != properties.end()) {
            if (base->second.value.kind != ModelValue::Kind::Integer || base->second.value.negative) {
                fail(base->second.line, "address_space base must be an unsigned integer");
                return std::nullopt;
            }
            result.base = base->second.value.integer;
        }
        if (properties.contains("base_object")) {
            const auto object = text_property(properties, "base_object", line);
            if (!object || object->empty() || properties.contains("base")) {
                fail(line, "address_space base_object requires a nonempty link name and excludes base");
                return std::nullopt;
            }
            result.base_object = *object;
        }
        if (properties.contains("byte_order")) {
            const auto order = text_property(properties, "byte_order", line);
            if (order == "big") result.byte_order = ByteOrder::Big;
            else if (order == "little") result.byte_order = ByteOrder::Little;
            else {
                fail(line, "address_space byte_order must be big or little");
                return std::nullopt;
            }
        }
        return result;
    }

    std::optional<InitTableEntry> make_init_table(
        std::string name, const ModelProperties& properties, unsigned line) {
        if (!known_properties(properties,
                              {"section", "priority_section",
                               "invert_priority", "abi"})) {
            return std::nullopt;
        }
        InitTableEntry result;
        result.canonical_name = std::move(name);
        const auto section = text_property(properties, "section", line);
        if (!section) return std::nullopt;
        result.section = *section;
        result.priority_section = text_property(properties, "priority_section");
        result.invert_priority =
            bool_property(properties, "invert_priority").value_or(false);
        result.abi = text_property(properties, "abi");
        if (!error_.empty()) return std::nullopt;
        if (result.section.empty() ||
            (result.priority_section && result.priority_section->empty()) ||
            (result.abi && result.abi->empty())) {
            fail(line, "init_table section, priority_section, and abi "
                       "cannot be empty");
            return std::nullopt;
        }
        if (result.invert_priority && !result.priority_section) {
            fail(properties.at("invert_priority").line,
                 "init_table invert_priority requires priority_section");
            return std::nullopt;
        }
        return result;
    }

    std::optional<CpuEntry> finish_cpu(std::string name, const ModelBody& body, unsigned line) {
        const auto& caches = body.caches;
        const auto& memories = body.memories;
        auto result = make_cpu(std::move(name), body.properties, body.instructions, line);
        if (!result) return std::nullopt;
        for (const auto& block : caches) {
            auto cache = make_cache(block);
            if (!cache) return std::nullopt;
            for (const auto& previous : result->caches) {
                if (previous.name == cache->name) {
                    fail(block.line, "duplicate cache '" + block.name + "'");
                    return std::nullopt;
                }
                if (previous.level == cache->level && previous.kind == cache->kind) {
                    fail(block.line, "cache '" + block.name + "' duplicates level " +
                         std::to_string(cache->level) + " kind '" +
                         std::string(cache_kind_name(cache->kind)) + "' of cache '" +
                         previous.name + "'");
                    return std::nullopt;
                }
            }
            result->caches.push_back(std::move(*cache));
        }
        for (const auto& block : memories) {
            auto memory = make_memory(block);
            if (!memory) return std::nullopt;
            if (std::ranges::any_of(result->memories, [&](const auto& previous) {
                    return previous.name == memory->name;
                })) {
                fail(block.line, "duplicate memory '" + block.name + "'");
                return std::nullopt;
            }
            result->memories.push_back(std::move(*memory));
        }
        return result;
    }

    std::optional<std::uint64_t> geometry_integer(
        const ModelProperties& properties, std::string_view name,
        unsigned required_at = 0, bool positive = true) {
        const auto found = properties.find(name);
        if (found == properties.end()) {
            if (required_at) fail(required_at, "missing required model property '" +
                                 std::string(name) + "'");
            return std::nullopt;
        }
        const auto& value = found->second.value;
        if (value.kind != ModelValue::Kind::Integer || value.negative ||
            (positive && value.integer == 0)) {
            fail(found->second.line, "model property '" + std::string(name) +
                 (positive ? "' must be a positive unsigned integer"
                           : "' must be an unsigned integer"));
            return std::nullopt;
        }
        return value.integer;
    }

    std::optional<CpuCache> make_cache(const AbiNestedBlock& block) {
        const auto& properties = block.properties;
        if (!known_properties(properties, {"level", "kind", "size", "line",
                                          "ways", "fully_associative",
                                          "replacement"})) return std::nullopt;
        CpuCache result;
        result.name = block.name;
        result.source_line = block.line;
        const auto level = geometry_integer(properties, "level", block.line);
        const auto kind = text_property(properties, "kind", block.line);
        const auto size = geometry_integer(properties, "size", block.line);
        const auto line = geometry_integer(properties, "line", block.line);
        if (!level || !kind || !size || !line) return std::nullopt;
        if (*level > std::numeric_limits<unsigned>::max()) {
            fail(properties.at("level").line, "cache level exceeds 4294967295");
            return std::nullopt;
        }
        result.level = static_cast<unsigned>(*level);
        if (*kind == "instruction") result.kind = CacheKind::Instruction;
        else if (*kind == "data") result.kind = CacheKind::Data;
        else if (*kind == "unified") result.kind = CacheKind::Unified;
        else {
            fail(properties.at("kind").line,
                 "cache kind must be 'instruction', 'data', or 'unified'");
            return std::nullopt;
        }
        if (!std::has_single_bit(*line) ||
            *line > std::numeric_limits<unsigned>::max()) {
            fail(properties.at("line").line,
                 "cache line must be a power of two from 1 to 2147483648");
            return std::nullopt;
        }
        result.size = *size;
        result.line = static_cast<unsigned>(*line);
        result.fully_associative =
            bool_property(properties, "fully_associative").value_or(false);
        if (properties.contains("ways") == properties.contains("fully_associative") ||
            (properties.contains("fully_associative") && !result.fully_associative)) {
            fail(block.line, "cache requires either ways or fully_associative = true");
            return std::nullopt;
        }
        const auto ways = result.fully_associative
            ? std::optional<std::uint64_t>{*size / *line}
            : geometry_integer(properties, "ways", block.line);
        if (!ways) return std::nullopt;
        result.ways = *ways;
        if (*ways == 0 || *size % *line != 0 || (*size / *line) % *ways != 0) {
            fail(properties.at("size").line,
                 "cache size must be a multiple of line times ways");
            return std::nullopt;
        }
        if (const auto replacement = text_property(properties, "replacement")) {
            bool found = false;
            for (auto policy : {CacheReplacement::Unknown, CacheReplacement::Lru,
                                CacheReplacement::PseudoLru, CacheReplacement::Fifo,
                                CacheReplacement::Random, CacheReplacement::Lrf}) {
                if (*replacement == cache_replacement_name(policy)) {
                    result.replacement = policy;
                    found = true;
                }
            }
            if (!found) {
                fail(properties.at("replacement").line,
                     "cache replacement must be 'unknown', 'lru', 'pseudo-lru', "
                     "'fifo', 'random', or 'lrf'");
                return std::nullopt;
            }
        }
        if (!error_.empty()) return std::nullopt;
        return result;
    }

    std::optional<CpuMemory> make_memory(const AbiNestedBlock& block) {
        const auto& properties = block.properties;
        if (!known_properties(properties, {"size", "address", "holds"})) {
            return std::nullopt;
        }
        CpuMemory result;
        result.name = block.name;
        result.source_line = block.line;
        const auto size = geometry_integer(properties, "size", block.line);
        if (!size) return std::nullopt;
        result.size = *size;
        result.address = geometry_integer(properties, "address", 0, false);
        const auto holds = list_property(properties, "holds");
        if (!holds || holds->empty()) {
            fail(block.line, "memory holds must be a nonempty list of 'code' and 'data'");
            return std::nullopt;
        }
        for (const auto& kind : *holds) {
            if (kind == "code" && !result.code) result.code = true;
            else if (kind == "data" && !result.data) result.data = true;
            else {
                fail(properties.at("holds").line,
                     "memory holds must list 'code' or 'data', each at most once");
                return std::nullopt;
            }
        }
        if (result.address && result.size - 1 >
            std::numeric_limits<std::uint64_t>::max() - *result.address) {
            fail(properties.at("address").line,
                 "memory address range exceeds unsigned 64-bit addresses");
            return std::nullopt;
        }
        if (!error_.empty()) return std::nullopt;
        return result;
    }

    // An integer cost from `minimum` through max_cpu_cost.
    std::optional<unsigned> cost_property(const ModelProperties& properties,
                                          std::string_view name,
                                          unsigned minimum) {
        const auto value = unsigned_property(properties, name);
        if (value && (*value < minimum || *value > max_cpu_cost)) {
            fail(properties.at(std::string(name)).line,
                 "model property '" + std::string(name) + "' must be from " +
                     std::to_string(minimum) + " to " +
                     std::to_string(max_cpu_cost));
            return std::nullopt;
        }
        return value;
    }

    std::optional<CpuEntry> make_cpu(
        std::string name, const ModelProperties& properties,
        const std::vector<AbiNestedBlock>& blocks, unsigned line) {
        if (!known_properties(properties,
                              {"architecture", "inherits", "features",
                               "feature_spelling", "address_bits", "issue_width", "in_order", "per_site_indirect_prediction",
                               "indirect_miss_cost", "switch_dispatch_cost", "switch_dispatch_growth",
                               "function_alignment", "hazard_stages", "operand_names", "schedule"})) {
            return std::nullopt;
        }
        CpuEntry result;
        result.canonical_name = std::move(name);
        const auto architecture =
            text_property(properties, "architecture", line);
        if (!architecture) return std::nullopt;
        const auto* target = architecture_target(*architecture);
        if (!target) {
            fail(properties.at("architecture").line,
                 "unknown architecture '" + *architecture + "'");
            return std::nullopt;
        }
        result.architecture = *architecture;
        result.inherits = names_property(properties, "inherits");
        if (auto features = list_property(properties, "features")) {
            if (auto problem = feature_problem(*target, *features)) {
                fail(properties.at("features").line, std::move(*problem));
                return std::nullopt;
            }
            result.features = std::move(*features);
        }
        result.address_bits = unsigned_property(properties, "address_bits").value_or(0);
        if (auto spelling = list_property(properties, "feature_spelling")) {
            std::set<std::string_view> names;
            bool base = false;
            for (std::string_view token : *spelling) {
                const bool initial = token.starts_with('!');
                if (initial) token.remove_prefix(1);
                base |= initial;
                const auto extension = token.substr(0, token.find(':'));
                bool valid = names.insert(extension).second && (!initial || extension.size() == 1) &&
                    std::ranges::any_of(target->subtargets->features, [&](const auto& f) {
                        return f.name == extension && f.selectable;
                    });
                while (valid && token.find(':') != token.npos) {
                    token.remove_prefix(token.find(':') + 1);
                    auto v = token.substr(0, token.find(':'));
                    const auto p = v.find('p');
                    valid = !v.empty() && p != 0 && p != v.size()-1 &&
                        v.substr(0, p).find_first_not_of("0123456789") == v.npos &&
                        (p == v.npos || v.substr(p+1).find_first_not_of("0123456789") == v.npos);
                }
                if (!valid) {
                    fail(properties.at("feature_spelling").line, "invalid feature spelling for '" + std::string(extension) + "'");
                    return std::nullopt;
                }
            }
            if (!base) {
                fail(properties.at("feature_spelling").line, "a feature spelling needs a base marked with '!'");
                return std::nullopt;
            }
            result.feature_spelling = std::move(*spelling);
        }
        for (const std::string property : {"hazard_stages", "operand_names"}) {
            auto values = list_property(properties, property);
            if (!values) continue;
            const bool names = property == "operand_names";
            const unsigned limit = names ? 65535 : 255;
            auto& settings = names ? result.operand_names : result.hazard_stages;
            for (const auto& text : *values) {
                const auto eq = text.find('=');
                const auto key = text.substr(0, eq);
                unsigned value{};
                const auto end = text.data() + text.size();
                const auto [last, error] = std::from_chars(text.data() +
                    (eq == text.npos ? text.size() : eq + 1), end, value);
                if (key.empty() || !std::isalpha(static_cast<unsigned char>(key.front())) ||
                    !std::ranges::all_of(key, [](unsigned char c) {
                        return std::isalnum(c) || c == '_' || c == '-' || c == '.';
                    }) || error != std::errc{} || last != end || value > limit ||
                    !settings.emplace(key, value).second) {
                    fail(properties.at(property).line, std::string("expected a distinct ") +
                         (names ? "operand name" : "hazard stage") + " 'NAME=0.." +
                         std::to_string(limit) + "', got '" + text + "'");
                    return std::nullopt;
                }
            }
        }
        if (auto values = list_property(properties, "schedule")) {
            auto& schedule = result.schedule.emplace();
            const auto* table = subtarget_table_for(*target);
            const auto at = properties.at("schedule").line;
            if (!values->empty()) {
                if (!table || values->size() > table->schedule_parameters.size()) {
                    fail(at, "expected one schedule setting for each target parameter");
                    return std::nullopt;
                }
                const auto& fields = table->schedule_parameters;
                schedule.resize(fields.size());
                std::vector<bool> seen(fields.size());
                for (const auto& text : *values) {
                    const auto eq = text.find('=');
                    const auto key = std::string_view(text).substr(0, eq);
                    const auto field = std::ranges::find(fields, key, &ScheduleParameter::name);
                    const auto index = static_cast<std::size_t>(field - fields.begin());
                    const auto end = text.data() + text.size();
                    unsigned value{};
                    const auto [last, error] = std::from_chars(
                        eq == text.npos ? end : text.data() + eq + 1, end, value);
                    if (field == fields.end() || seen[index] || error != std::errc{} ||
                        last != end || value < field->minimum || value > field->maximum) {
                        fail(at, "invalid or duplicate schedule setting '" + text + "'");
                        return std::nullopt;
                    }
                    seen[index] = true;
                    schedule[index] = value;
                }
                for (std::size_t i = 0; i < fields.size(); ++i) {
                    if (!seen[i] && !fields[i].optional) {
                        fail(at, "expected one schedule setting for each target parameter");
                        return std::nullopt;
                    }
                }
            }
        }
        result.issue_width = cost_property(properties, "issue_width", 1);
        result.in_order = bool_property(properties, "in_order");
        result.per_site_indirect_prediction = bool_property(properties, "per_site_indirect_prediction");
        result.switch_dispatch_cost = cost_property(properties, "switch_dispatch_cost", 0);
        result.switch_dispatch_growth = cost_property(properties, "switch_dispatch_growth", 0);
        result.indirect_miss_cost = cost_property(properties, "indirect_miss_cost", 1);
        result.function_alignment =
            unsigned_property(properties, "function_alignment");
        if (result.function_alignment &&
            (*result.function_alignment == 0 ||
             *result.function_alignment > 65536 ||
             !std::has_single_bit(*result.function_alignment))) {
            fail(properties.at("function_alignment").line,
                 "model property 'function_alignment' must be a power of two "
                 "from 1 to 65536");
            return std::nullopt;
        }
        for (const auto& block : blocks) {
            if (std::any_of(result.instructions.begin(),
                            result.instructions.end(),
                            [&](const CpuInstructionEntry& entry) {
                                return entry.name == block.name;
                            })) {
                fail(block.line,
                     "duplicate instruction '" + block.name + "'");
                return std::nullopt;
            }
            if (!known_properties(block.properties,
                                  {"latency", "issue", "available",
                                   "minimum_latency", "minimum_issue"})) {
                return std::nullopt;
            }
            const auto latency = cost_property(block.properties, "latency", 0);
            const auto issue = cost_property(block.properties, "issue", 1);
            const auto minimum_latency = cost_property(block.properties, "minimum_latency", 0);
            const auto minimum_issue = cost_property(block.properties, "minimum_issue", 1);
            if ((minimum_latency && (!latency || *minimum_latency > *latency)) ||
                (minimum_issue && (!issue || *minimum_issue > *issue))) {
                fail(block.line, "an instruction cost minimum needs an equal or greater upper bound");
                return std::nullopt;
            }
            result.instructions.push_back(
                {block.name, block.line, {}, latency, issue,
                 bool_property(block.properties, "available"), minimum_latency, minimum_issue});
        }
        if (!error_.empty()) return std::nullopt;
        return result;
    }

    bool floating_environment(const ModelProperties& properties,
                              floating::Environment& result) {
        using floating::Exception;
        if (const auto traps = list_property(properties, "fp_traps")) {
            const auto line = properties.find("fp_traps")->second.line;
            for (const auto& name : *traps) {
                std::optional<Exception> found;
                for (const auto exception :
                     {Exception::Invalid, Exception::DivideByZero,
                      Exception::Overflow, Exception::Underflow,
                      Exception::Inexact}) {
                    if (floating::exception_name(exception) == name) {
                        found = exception;
                    }
                }
                if (!found) {
                    fail(line, "profile fp_traps names unknown exception '" +
                                   name + "'");
                    return false;
                }
                if ((result.traps & floating::exception_set(*found)) != 0) {
                    fail(line, "profile fp_traps lists '" + name + "' twice");
                    return false;
                }
                result.traps |= floating::exception_set(*found);
            }
        }
        if (const auto value = text_property(properties, "fp_denormal_operand")) {
            if (*value == "trap") {
                result.traps |=
                    floating::exception_set(Exception::DenormalOperand);
            } else if (*value != "ieee") {
                fail(properties.find("fp_denormal_operand")->second.line,
                     "profile fp_denormal_operand must be 'ieee' or 'trap'");
                return false;
            }
        }
        if (const auto value = text_property(properties, "fp_denormal_result")) {
            if (*value == "flush") {
                result.flush_denormal_results = true;
            } else if (*value != "ieee") {
                fail(properties.find("fp_denormal_result")->second.line,
                     "profile fp_denormal_result must be 'ieee' or 'flush'");
                return false;
            }
        }
        return error_.empty();
    }

    std::string_view text_;
    std::span<const ModelEntrySource* const> entries_;
    std::size_t next_entry_{};
    ModelLexer lexer_;
    const std::string& origin_;
    ModelToken current_;
    const AbiNestedBlock* current_block_{};
    std::string_view block_kind_;
    std::string error_position_;
    std::string error_;
};

// The costs of an instruction block; omitted properties have the table's.
InstructionCost block_cost(std::span<const InstructionCostEntry> costs,
                           const CpuInstructionEntry& block) {
    const auto& defaults = costs[block.instruction.value];
    return {block.latency.value_or(defaults.latency),
            block.issue.value_or(defaults.issue),
            block.available.value_or(true), block.minimum_latency, block.minimum_issue};
}

std::string normalized(const std::filesystem::path& path) {
    std::error_code error;
    const auto canonical = std::filesystem::weakly_canonical(path, error);
    return (error ? path.lexically_normal() : canonical).generic_string();
}

bool glob_matches(std::string_view pattern, std::string_view text) {
    std::size_t pattern_index{};
    std::size_t text_index{};
    std::size_t star = std::string_view::npos;
    std::size_t retry{};
    while (text_index < text.size()) {
        if (pattern_index < pattern.size() &&
            pattern[pattern_index] == text[text_index]) {
            ++pattern_index;
            ++text_index;
        } else if (pattern_index < pattern.size() &&
                   pattern[pattern_index] == '*') {
            star = pattern_index++;
            retry = text_index;
        } else if (star != std::string_view::npos) {
            pattern_index = star + 1;
            text_index = ++retry;
        } else {
            return false;
        }
    }
    while (pattern_index < pattern.size() && pattern[pattern_index] == '*') {
        ++pattern_index;
    }
    return pattern_index == pattern.size();
}

} // namespace

ModelRegistry::ModelRegistry(bool load_shipped) {
    if (!load_shipped) return;
    std::ostringstream errors;
    Diagnostics diagnostics(errors);
    std::vector<IndexedModel> sources;
    for (const auto& shipped : shipped_model_sources()) {
        auto& source = sources.emplace_back();
        source.origin = shipped.name;
        for (const auto piece : shipped.text) source.text += piece;
        index_model(source);
    }
    if (!load_sources(sources, diagnostics)) {
        throw std::logic_error("invalid shipped Cross model: " + errors.str());
    }
    for (const auto& source : sources) loaded_files_.insert(source.origin);
    if (!complete_instructions(diagnostics)) {
        throw std::logic_error("invalid shipped Cross model: " + errors.str());
    }
}

const TargetInfo* architecture_target(std::string_view architecture) {
    for (const auto* target : all_targets()) {
        if (target->architecture == architecture) return target;
    }
    return nullptr;
}

static bool index_abi_architectures(std::span<IndexedModel> sources,
                                    std::span<const std::shared_ptr<ModelDeclaration>> loaded,
                                    Diagnostics& diagnostics, bool require_unique = true) {
    // Infer the architecture before filtering, including forward references
    // to declarations in files that mix several architectures.
    using Architectures = std::set<std::string>;
    std::map<std::string, Architectures> known;
    const auto record = [&](const auto& name, const auto& aliases, const Architectures& arches) {
        const auto add = [&](const std::string& spelling) {
            auto& values = known[spelling];
            const auto size = values.size();
            values.insert(arches.begin(), arches.end());
            return values.size() != size;
        };
        bool changed = add(name);
        for (const auto& alias : aliases) changed |= add(alias);
        return changed;
    };
    for (const auto& entry : loaded) {
        if (entry->domain != "abi") continue;
        const auto& properties = entry->body.properties;
        const auto aliases = properties.find("aliases");
        const std::vector<std::string> none;
        record(entry->canonical_name, aliases == properties.end() ? none : aliases->second.value.list,
               {entry->architecture});
    }
    std::vector<std::pair<ModelEntrySource*, const std::string*>> unspecified;
    for (auto& source : sources) {
        for (auto& entry : source.entries) {
            if (entry.domain != "abi" || entry.superseded) continue;
            if (entry.architecture.empty()) unspecified.emplace_back(&entry, &source.origin);
            else record(entry.name, entry.aliases, {entry.architecture});
        }
    }
    const auto common = [&](const ModelEntrySource& entry) {
        Architectures result;
        if (entry.inherits.empty()) return entry.replaces ? known[entry.name] : result;
        result = known[entry.inherits.front()];
        for (const auto& base : entry.inherits) {
            std::erase_if(result, [&](const auto& arch) { return !known[base].contains(arch); });
        }
        return result;
    };
    bool changed;
    do {
        changed = false;
        for (const auto& [entry, origin] : unspecified)
            changed |= record(entry->name, entry->aliases, common(*entry));
    } while (changed);
    for (const auto& [entry, origin] : unspecified) {
        const auto choices = common(*entry);
        if (choices.size() == 1) {
            entry->architecture = *choices.begin();
        } else if (require_unique && (choices.size() > 1 || (!entry->inherits.empty() &&
                   std::ranges::all_of(entry->inherits, [&](const auto& base) { return !known[base].empty(); })))) {
            std::string names;
            for (const auto& name : entry->inherits) names += (names.empty() ? "'" : ", '") + name + "'";
            diagnostics.file_error(*origin + ':' + std::to_string(entry->line),
                                   "abi '" + entry->name + "' needs a common architecture for bases " + names);
            return false;
        }
    }
    return true;
}

static bool keep_identity(ModelDeclaration& entry, Diagnostics& diagnostics) {
    const auto& previous = *entry.previous;
    entry.architecture = previous.architecture;
    auto& properties = entry.body.properties;
    if (!entry.architecture.empty() && !properties.contains("architecture")) {
        ModelValue value;
        value.text = entry.architecture;
        properties.add("architecture", {std::move(value), entry.line});
    }
    const bool tunes = std::ranges::find(entry.inherits, entry.canonical_name) != entry.inherits.end();
    for (const auto key : {"aliases", "private_carrier_bits", "elf_abi_tag", "bare_elf_traditional_format",
                           "function_selectable", "compilation_selectable"}) {
        if (!tunes && std::string_view(key) != "aliases" && std::string_view(key) != "private_carrier_bits")
            continue;
        const auto old = previous.body.properties.find(key);
        if (properties.contains(key)) {
            if (!properties.at(key).removed) continue;
            if (old == previous.body.properties.end()) {
                diagnostics.file_error(entry.origin + ':' + std::to_string(properties.at(key).line),
                                       "cannot remove missing replacement property '" + std::string(key) + "'");
                return false;
            }
            properties.erase(key);
        } else if (old != previous.body.properties.end()) {
            properties.add(key, {old->second.value, entry.line});
        }
    }
    return true;
}

static bool finish_version(ModelDocument& document, const ModelDeclaration& entry, Diagnostics& diagnostics) {
    ModelParser parser({}, entry.origin, {});
    if (!parser.finish(document, entry)) {
        diagnostics.file_error(parser.error_position(), parser.error());
        return false;
    }
    if (entry.previous && (entry.domain == "cpu" || entry.domain == "optimization") &&
        std::ranges::find(entry.inherits, entry.canonical_name) != entry.inherits.end()) {
        ModelDocument prior;
        if (!finish_version(prior, *entry.previous, diagnostics)) return false;
        if (entry.domain == "cpu")
            document.cpus.back().previous = std::make_shared<CpuEntry>(std::move(prior.cpus.back()));
        else
            document.optimizations.back().previous = std::make_shared<OptimizationEntry>(std::move(prior.optimizations.back()));
    }
    return true;
}

using DeclarationSlots = std::map<std::pair<std::string_view, std::size_t>, std::size_t>;

// Cross-architecture references use the index even when a declaration's
// body is deferred. Bind those names in exactly the model file order.
static bool index_replacements(std::span<IndexedModel> sources,
                               std::span<const std::shared_ptr<ModelDeclaration>> loaded,
                               bool profiles_only, DeclarationSlots& slots, Diagnostics& diagnostics) {
    using Key = std::pair<std::string_view, std::string_view>;
    struct Version {
        const std::string* origin;
        ModelEntrySource* entry;
    };
    std::map<Key, std::vector<Version>> names;
    for (const auto& source : sources) {
        for (const auto index : source.replacements) {
            const auto& entry = source.entries[index];
            if (!profiles_only || entry.domain == "profile") names[{entry.domain, entry.name}];
        }
    }
    if (names.empty()) return true;
    std::deque<ModelEntrySource> prior;
    for (std::size_t i = 0; i < loaded.size(); ++i) {
        const auto& item = loaded[i];
        if (!names.contains({item->domain, item->canonical_name})) continue;
        slots.emplace(std::pair{std::string_view(item->origin), item->offset}, i);
        if (std::ranges::any_of(sources, [&](const auto& file) { return file.origin == item->origin; })) continue;
        auto& entry = prior.emplace_back();
        entry.offset = item->offset;
        names[{item->domain, item->canonical_name}].push_back({&item->origin, &entry});
        entry.domain = item->domain;
        entry.name = item->canonical_name;
        entry.architecture = item->architecture;
        const auto& props = item->resolved_body().properties;
        if (entry.domain == "abi") entry.address_bits = props.contains("address_bits")
            ? static_cast<unsigned>(props.at("address_bits").value.integer) : 0U;
        if (props.contains("aliases")) entry.aliases = props.at("aliases").value.list;
        if (props.contains("function_selectable")) entry.function_selectable = props.at("function_selectable").value.boolean;
    }
    std::vector<const ModelEntrySource*> abis;
    std::map<const ModelEntrySource*, const ModelEntrySource*> previous;
    // Width may itself be inherited. A valid ABI without a local width
    // has unambiguous bases and agreeing nearest definitions of the width.
    const auto width = [&](const ModelEntrySource& root) {
        if (abis.empty()) {
            for (const auto& entry : prior)
                if (entry.domain == "abi") abis.push_back(&entry);
            for (const auto& source : sources)
                for (const auto& entry : source.entries)
                    if (entry.domain == "abi") abis.push_back(&entry);
        }
        const auto graph = inheritance_graph(root, [&](const ModelEntrySource& item, std::string_view name)
                -> const ModelEntrySource* {
            const auto self = previous.find(&item);
            if (self != previous.end() && name == item.name) return self->second;
            for (const auto* abi : abis)
                if (!abi->superseded && (!abi->replaces || previous.contains(abi)) &&
                    abi->architecture == item.architecture && indexed_name(*abi, name)) return abi;
            return nullptr;
        });
        for (const auto& [item, depth] : graph)
            if (item->address_bits) return *item->address_bits;
        return 0U;
    };
    for (auto& source : sources) {
        if (source.instruction_catalog && source.text.empty() && std::ranges::any_of(names, [](const auto& pair) {
                return pair.first.first == "instruction";
            })) {
            for (const auto piece : source.instruction_catalog->text) source.text += piece;
            index_model(source);
        }
        for (auto& entry : source.entries) {
            const auto key = names.find({entry.domain, entry.name});
            if (key == names.end()) continue;
            auto& versions = key->second;
            if (!entry.replaces) {
                versions.push_back({&source.origin, &entry});
                continue;
            }
            auto matches = versions;
            if (!entry.architecture.empty())
                std::erase_if(matches, [&](auto prev) { return entry.architecture != prev.entry->architecture; });
            if (matches.size() > 1 && entry.domain == "abi" && entry.address_bits)
                std::erase_if(matches, [&](auto prev) { return width(*prev.entry) != *entry.address_bits; });
            if (matches.size() != 1) {
                diagnostics.file_error(source.origin + ':' + std::to_string(entry.line),
                    entry.domain + " '" + entry.name + (matches.empty() ? "' replaces no loaded entry" :
                    "' has an ambiguous replacement") +
                    (entry.architecture.empty() ? "" : " for architecture '" + entry.architecture + "'"));
                return false;
            }
            auto* prev = matches.front().entry;
            if (entry.domain == "abi") previous[&entry] = prev;
            entry.previous_origin = matches.front().origin;
            entry.previous_offset = prev->offset;
            entry.architecture = prev->architecture;
            if (!entry.explicit_aliases) entry.aliases = prev->aliases;
            if (std::ranges::find(entry.inherits, entry.name) != entry.inherits.end() &&
                !entry.explicit_function_selectable) entry.function_selectable = prev->function_selectable;
            prev->superseded = true;
            *std::ranges::find(versions, prev, &Version::entry) = {&source.origin, &entry};
        }
    }
    return true;
}

bool ModelRegistry::load_sources(std::span<IndexedModel> sources, Diagnostics& diagnostics,
                                 bool profiles_only,
                                 std::optional<std::string_view> architecture,
                                 ModelRegistry* prepared) {
    auto* catalog = prepared ? &prepared->instruction_tables_.front() : nullptr;
    // Locating versions may need a derived ABI's architecture. Infer it
    // provisionally, then resolve ordinary references using the final aliases.
    std::vector<ModelEntrySource*> inferred;
    bool abi_replaced = false;
    if (!profiles_only) {
        abi_replaced = std::ranges::any_of(sources, [](const auto& source) {
            return std::ranges::any_of(source.replacements, [&](auto index) {
                return source.entries[index].domain == "abi";
            });
        });
        if (abi_replaced) {
            for (auto& source : sources)
                for (auto& entry : source.entries)
                    if (entry.domain == "abi" && entry.architecture.empty()) inferred.push_back(&entry);
        }
        if (!index_abi_architectures(sources, declarations_, diagnostics, !abi_replaced)) return false;
    }
    DeclarationSlots slots;
    if (catalog) {
        std::unordered_set<std::string_view> replaced;
        for (const auto& source : sources) {
            for (auto i : source.replacements)
                if (source.entries[i].domain == "instruction") replaced.insert(source.entries[i].name);
        }
        for (auto& source : sources) {
            const auto* file = source.instruction_catalog;
            if (!file) continue;
            source.instruction_catalog = nullptr;
            if (replaced.empty()) continue;
            ModelImage<false> index;
            index.input = shipped_model_image(source.origin);
            while (!index.input.empty()) {
                std::string_view name;
                std::size_t offset{};
                unsigned line{};
                index(name, offset, line);
                if (!replaced.contains(name)) continue;
                auto& entry = source.entries.emplace_back();
                entry.domain = "instruction";
                entry.name = name;
                entry.offset = offset;
                entry.line = line;
                entry.size = std::string_view::npos;
                entry.architecture = file->instruction_architecture;
            }
            if (!source.entries.empty() && file->instruction_architecture == catalog->architecture)
                for (auto piece : file->text) source.text += piece;
        }
    }
    if (!index_replacements(sources, declarations_, profiles_only, slots, diagnostics)) return false;
    if (abi_replaced) {
        for (auto* entry : inferred)
            if (!entry->replaces && !entry->superseded) entry->architecture.clear();
        if (!index_abi_architectures(sources, declarations_, diagnostics)) return false;
    }
    auto active = declarations_;
    std::vector<std::pair<const std::string*, std::size_t>> parsed;
    for (auto& source : sources) {
        if (const auto* file = source.instruction_catalog) {
            if (profiles_only || (architecture && file->instruction_architecture != *architecture)) continue;
            if (source.text.empty()) {
                for (const auto piece : file->text) source.text += piece;
                index_model(source);
            }
        }
        const auto& loaded = loaded_entries_[source.origin];
        std::vector<const ModelEntrySource*> selected;
        for (const auto& entry : source.entries) {
            if (loaded.contains(entry.offset) || (profiles_only && entry.domain != "profile")) continue;
            if (architecture && !entry.architecture.empty() && entry.architecture != *architecture &&
                architecture_target(entry.architecture)) continue;
            selected.push_back(&entry);
            parsed.emplace_back(&source.origin, entry.offset);
        }
        ModelParser parser(source.text, source.origin, selected);
        auto declarations = parser.parse(source.may_inherit_or_replace);
        if (!declarations) {
            diagnostics.file_error(parser.error_position(), parser.error());
            return false;
        }
        for (std::size_t i = 0; i < selected.size(); ++i) {
            auto& entry = (*declarations)[i];
            const auto& indexed = *selected[i];
            if (!entry->replaces) {
                if (indexed.superseded) slots[{source.origin, indexed.offset}] = active.size();
                active.push_back(std::move(entry));
                continue;
            }
            const auto slot = indexed.previous_origin
                ? slots.find({*indexed.previous_origin, indexed.previous_offset}) : slots.end();
            if (slot == slots.end()) {
                diagnostics.file_error(entry->origin + ':' + std::to_string(entry->line),
                                       entry->description() + " replaces no loaded entry");
                return false;
            }
            const auto index = slot->second;
            entry->previous = active[index];
            if (!keep_identity(*entry, diagnostics)) return false;
            active[index] = std::move(entry);
            if (indexed.superseded) slots[{source.origin, indexed.offset}] = index;
        }
    }
    if (parsed.empty() && !catalog) return true;
    // Rebinding a name can change an already resolved descendant. Stage
    // the new registry, keeping the old one usable if validation fails.
    for (auto& item : active) {
        if (item->domain == "cpu" || item->domain == "optimization") continue;
        auto* link = &item;
        while (*link) {
            if ((*link)->bases.empty() && !(*link)->previous) break;
            auto copy = std::make_shared<ModelDeclaration>(**link);
            copy->bases.clear();
            copy->resolved.reset();
            *link = std::move(copy);
            link = &(*link)->previous;
        }
    }
    if (!resolve_declarations(active, diagnostics)) return false;
    // Install in the original slots, including same-file width-specific
    // alias precedence. Diagnostics refer to the replacement's actual file.
    ModelRegistry next(false);
    if (catalog) {
        prepare_edits(*catalog, active);
        next = std::move(*prepared);
    }
    for (auto group = active.begin(); group != active.end();) {
        const auto& origin = (*group)->first_definition().origin;
        const auto end = std::find_if(group, active.end(), [&](const auto& entry) {
            return entry->first_definition().origin != origin;
        });
        ModelDocument document;
        const auto instructions = std::count_if(group, end, [](const auto& entry) {
            return entry->domain == "instruction";
        });
        document.instructions.reserve(static_cast<std::size_t>(instructions));
        for (; group != end; ++group)
            if (!finish_version(document, **group, diagnostics)) return false;
        if (catalog && origin.starts_with("shipped:") && !document.instructions.empty()) {
            auto& table = next.instruction_tables_.front();
            for (auto& replacement : document.instructions)
                replace_instruction(table, std::move(replacement));
            document.instructions.clear();
            if (!table.prepared) next.instructions_pending_ = true;
        }
        if (!next.install_document(document, origin, diagnostics)) return false;
    }
    if (!instruction_tables_.empty() && !instructions_pending_) {
        // Rebuilding also invalidates costs and pointers into the previous
        // tables. Finish their successors before handing the registry over.
        if (!next.complete_instructions(diagnostics, instruction_tables_.front().architecture)) return false;
        if (instruction_tables_installed_) next.install_instruction_tables();
    }
    next.declarations_ = std::move(active);
    next.loaded_files_ = std::move(loaded_files_);
    next.loaded_entries_ = std::move(loaded_entries_);
    next.origins_ = std::move(origins_);
    for (const auto& [origin, offset] : parsed) next.loaded_entries_[*origin].insert(offset);
    for (const auto& source : sources) {
        if (std::ranges::find(next.origins_, source.origin) == next.origins_.end())
            next.origins_.push_back(source.origin);
    }
    *this = std::move(next);
    return true;
}

bool ModelRegistry::install_document(ModelDocument& document, const std::string& origin,
                                     Diagnostics& diagnostics) {
    // Names and private-call candidates are unique per architecture and
    // address width; find_abi resolves a name shared by address widths. An
    // entry that takes its width from the triple uses its names at each
    // width, except an alias that an entry of the same file states for that
    // width.
    const auto abi_key = [](const AbiEntry& entry, std::string_view item) {
        return entry.architecture + '\n' +
               std::to_string(entry.address_bits) + '\n' + std::string(item);
    };
    std::unordered_set<std::string> abi_names;
    std::unordered_set<std::string> private_conventions;
    for (const auto& entry : abis_) {
        abi_names.insert(abi_key(entry, entry.canonical_name));
        for (const auto& alias : entry.aliases) {
            abi_names.insert(abi_key(entry, alias));
        }
        if (entry.private_carrier_bits != 0) {
            private_conventions.insert(abi_key(
                entry, std::to_string(entry.private_carrier_bits)));
        }
    }
    std::unordered_set<std::string> stated_names;
    const auto claim = [&](const AbiEntry& entry) {
        const auto model = " for " + entry.architecture + " with " +
                           std::to_string(entry.address_bits) +
                           "-bit addresses";
        const auto add_name = [&](std::string_view name, bool alias) {
            const auto key = abi_key(entry, name);
            if (entry.address_bits_from_triple && alias &&
                stated_names.contains(key)) {
                return true;
            }
            if (!entry.address_bits_from_triple) stated_names.insert(key);
            if (abi_names.insert(key).second) return true;
            diagnostics.file_error(entry.source,
                                   "duplicate ABI model name or alias '" +
                                       std::string(name) + "'" + model);
            return false;
        };
        if (!add_name(entry.canonical_name, false)) return false;
        for (const auto& alias : entry.aliases) {
            if (!add_name(alias, true)) return false;
        }
        if (entry.private_carrier_bits != 0 &&
            !private_conventions
                 .insert(abi_key(entry,
                                 std::to_string(entry.private_carrier_bits)))
                 .second) {
            diagnostics.file_error(
                entry.source,
                "ABI model '" + entry.canonical_name +
                    "' duplicates the private convention for " +
                    std::to_string(entry.private_carrier_bits) +
                    "-bit carriers" + model);
            return false;
        }
        return true;
    };
    for (const bool from_triple : {false, true}) {
        for (const auto& entry : document.abis) {
            if (entry.address_bits_from_triple == from_triple && !claim(entry)) {
                return false;
            }
        }
    }

    // Mangling, optimization, profile, debug, and data_base names are unique
    // within their kind.
    const auto unique_names = [&](const auto& loaded, const auto& added,
                                  std::string_view kind) {
        std::unordered_set<std::string_view> names;
        for (const auto& entry : loaded) names.insert(entry.canonical_name);
        for (const auto& entry : added) {
            if (names.insert(entry.canonical_name).second) continue;
            diagnostics.file_error(entry.source,
                                   "duplicate " + std::string(kind) +
                                       " model '" + entry.canonical_name +
                                       "'");
            return false;
        }
        return true;
    };
    if (!unique_names(manglings_, document.manglings, "mangling") ||
        !unique_names(optimizations_, document.optimizations,
                      "optimization") ||
        !unique_names(profiles_, document.profiles, "profile") ||
        !unique_names(unwinds_, document.unwinds, "unwind") ||
        !unique_names(debugs_, document.debugs, "debug") ||
        !unique_names(data_bases_, document.data_bases, "data_base") ||
        !unique_names(init_tables_, document.init_tables, "init_table") ||
        !unique_names(address_spaces_, document.address_spaces, "address_space")) {
        return false;
    }
    // CPU names are unique per architecture.
    std::unordered_set<std::string> cpu_names;
    for (const auto& entry : cpus_) {
        cpu_names.insert(entry.architecture + '\n' + entry.canonical_name);
    }
    for (const auto& entry : document.cpus) {
        if (cpu_names.insert(entry.architecture + '\n' + entry.canonical_name)
                .second) {
            continue;
        }
        diagnostics.file_error(entry.source,
                               "duplicate " + entry.architecture +
                                   " cpu model '" + entry.canonical_name +
                                   "'");
        return false;
    }

    const auto abi_capacity = static_cast<std::size_t>(AbiId::invalid_value);
    if (abis_.size() > abi_capacity ||
        document.abis.size() > abi_capacity - abis_.size()) {
        diagnostics.file_error(
            origin, "ABI model count exceeds the typed registry limit");
        return false;
    }
    for (const auto& entry : document.abis) {
        if (entry.variadic_states.size() >
            static_cast<std::size_t>(AbiStateId::invalid_value)) {
            diagnostics.file_error(entry.source,
                                   "ABI model '" + entry.canonical_name +
                                       "' has too many variadic-state "
                                       "entries");
            return false;
        }
    }

    for (auto& entry : document.abis) {
        entry.id = {static_cast<std::uint32_t>(abis_.size())};
        for (std::size_t index = 0; index < entry.variadic_states.size();
             ++index) {
            entry.variadic_states[index].id = {
                static_cast<std::uint16_t>(index)};
        }
        abis_.push_back(std::move(entry));
    }
    for (auto& entry : document.manglings) {
        manglings_.push_back(std::move(entry));
    }
    for (auto& entry : document.optimizations) {
        optimizations_.push_back(std::move(entry));
    }
    for (auto& entry : document.profiles) {
        profiles_.push_back(std::move(entry));
    }
    for (auto& entry : document.unwinds) unwinds_.push_back(std::move(entry));
    for (auto& entry : document.debugs) {
        debugs_.push_back(std::move(entry));
    }
    for (auto& entry : document.cpus) {
        cpus_.push_back(std::move(entry));
    }
    for (auto& entry : document.data_bases) {
        data_bases_.push_back(std::move(entry));
    }
    for (auto& entry : document.init_tables) {
        init_tables_.push_back(std::move(entry));
    }
    for (auto& space : document.address_spaces) {
        space.number = first_model_address_space + static_cast<std::uint32_t>(address_spaces_.size());
        address_spaces_.push_back(std::move(space));
    }
    std::unordered_map<std::string, std::size_t> instruction_counts;
    for (const auto& entry : document.instructions) ++instruction_counts[entry.architecture];
    for (const auto& [architecture, count] : instruction_counts) {
        auto table = std::find_if(instruction_tables_.begin(), instruction_tables_.end(),
            [&](const InstructionTable& item) { return item.architecture == architecture; });
        if (table == instruction_tables_.end()) {
            InstructionTable added;
            added.architecture = architecture;
            instruction_tables_.push_back(std::move(added));
            table = std::prev(instruction_tables_.end());
        }
        if (table->entries.empty() && count == document.instructions.size()) {
            table->entries = std::move(document.instructions);
            instructions_pending_ = true;
            return true;
        }
        table->entries.reserve(table->entries.size() + count);
    }
    for (auto& entry : document.instructions) {
        auto table = std::find_if(instruction_tables_.begin(),
                                  instruction_tables_.end(),
                                  [&](const InstructionTable& item) {
                                      return item.architecture ==
                                             entry.architecture;
                                  });
        table->entries.push_back(std::move(entry));
        instructions_pending_ = true;
    }
    return true;
}

bool ModelRegistry::load_file(const std::filesystem::path& path, Diagnostics& diagnostics) {
    return load_files({&path, 1}, diagnostics);
}

bool ModelRegistry::load_files(std::span<const std::filesystem::path> paths, Diagnostics& diagnostics) {
    std::vector<IndexedModel> sources;
    std::unordered_set<std::string> names;
    for (const auto& path : paths) {
        const auto identity = normalized(path);
        if (loaded_files_.contains(identity) || !names.insert(identity).second) continue;
        std::ifstream input(path, std::ios::binary);
        if (!input) {
            diagnostics.command_error("cannot read Cross model file '" + path.string() + "'");
            return false;
        }
        std::ostringstream contents;
        contents << input.rdbuf();
        auto& source = sources.emplace_back();
        source.origin = identity;
        source.text = contents.str();
        if (!validate_model_text(source, diagnostics)) return false;
        index_model(source, true);
    }
    if (!expand_shipped(diagnostics) || !load_sources(sources, diagnostics)) return false;
    loaded_files_.insert(names.begin(), names.end());
    return true;
}

std::vector<const ProfileEntry*> ModelRegistry::default_profiles(
    std::string_view triple) const {
    std::vector<const ProfileEntry*> best;
    std::size_t best_score{};
    for (const auto& profile : profiles_) {
        std::optional<std::size_t> score;
        for (const auto& pattern : profile.default_for) {
            if (!glob_matches(pattern, triple)) continue;
            const auto specificity = static_cast<std::size_t>(std::count_if(
                pattern.begin(), pattern.end(),
                [](char ch) { return ch != '*'; }));
            score = std::max(score.value_or(0), specificity);
        }
        if (!score || (!best.empty() && *score < best_score)) continue;
        if (best.empty() || *score > best_score) best.clear();
        best.push_back(&profile);
        best_score = *score;
    }
    return best;
}

const ProfileEntry* ModelRegistry::default_profile(
    std::string_view triple) const {
    const auto profiles = default_profiles(triple);
    return profiles.size() == 1 ? profiles.front() : nullptr;
}

std::string_view ModelRegistry::default_abi(
    std::string_view architecture, std::string_view triple) const {
    const auto* profile = default_profile(triple);
    if (!profile || !profile->abi) return {};
    const auto* abi = find_abi(architecture, *profile->abi, triple);
    return abi ? std::string_view(abi->canonical_name) : std::string_view{};
}

const AbiEntry* ModelRegistry::find_abi(
    std::string_view architecture, std::string_view name,
    std::string_view triple) const {
    if (name.empty() || name == "default") {
        name = default_abi(architecture, triple);
    }
    // The entries of `architecture` that `name` names, at the address width
    // `address_bits` or, when it is zero, at any width.
    const auto named = [&](unsigned address_bits) {
        std::vector<const AbiEntry*> result;
        for (const auto& entry : abis_) {
            if (entry.architecture == architecture &&
                (address_bits == 0 || entry.address_bits == address_bits) &&
                (entry.canonical_name == name ||
                 std::find(entry.aliases.begin(), entry.aliases.end(),
                           name) != entry.aliases.end())) {
                result.push_back(&entry);
            }
        }
        return result;
    };
    if (const auto entries = named(0); entries.size() == 1) {
        return entries.front();
    }
    // A name shared by several address widths, such as each MIPS width's
    // `x`, names the entry of the triple's width; there an entry that states
    // its width takes precedence over one that takes it from the triple.
    const auto* target = target_for_triple(triple);
    if (!target || target->architecture != architecture) return nullptr;
    const auto entries = named(target->address_bits(triple));
    const auto stated = std::find_if(
        entries.begin(), entries.end(), [](const AbiEntry* entry) {
            return !entry->address_bits_from_triple;
        });
    if (stated != entries.end()) return *stated;
    return entries.size() == 1 ? entries.front() : nullptr;
}

const AbiEntry* ModelRegistry::find_abi(AbiId id) const {
    return id.valid() && id.value < abis_.size() ? &abis_[id.value]
                                                 : nullptr;
}

const ManglingEntry* ModelRegistry::find_mangling(
    std::string_view name) const {
    if (name.empty() || name == "default") {
        return manglings_.empty() ? nullptr : &manglings_.front();
    }
    for (const auto& entry : manglings_) {
        if (entry.canonical_name == name) return &entry;
    }
    return nullptr;
}

const ProfileEntry* ModelRegistry::find_profile(std::string_view name) const {
    for (const auto& entry : profiles_) {
        if (entry.canonical_name == name) return &entry;
    }
    return nullptr;
}

const OptimizationEntry* ModelRegistry::find_optimization(
    std::string_view name) const {
    for (const auto& entry : optimizations_) {
        if (entry.canonical_name == name) return &entry;
    }
    return nullptr;
}

const UnwindEntry* ModelRegistry::find_unwind(std::string_view name) const {
    for (const auto& entry : unwinds_) {
        if (entry.canonical_name == name) return &entry;
    }
    return nullptr;
}

const DebugEntry* ModelRegistry::find_debug(std::string_view name) const {
    for (const auto& entry : debugs_) {
        if (entry.canonical_name == name) return &entry;
    }
    return nullptr;
}

const CpuEntry* ModelRegistry::find_cpu(std::string_view architecture,
                                        std::string_view name) const {
    for (const auto& entry : cpus_) {
        if (entry.architecture == architecture && entry.canonical_name == name) {
            return &entry;
        }
    }
    return nullptr;
}

const DataBaseEntry* ModelRegistry::find_data_base(
    std::string_view name) const {
    for (const auto& entry : data_bases_) {
        if (entry.canonical_name == name) return &entry;
    }
    return nullptr;
}

const InitTableEntry* ModelRegistry::find_init_table(
    std::string_view name) const {
    for (const auto& entry : init_tables_) {
        if (entry.canonical_name == name) return &entry;
    }
    return nullptr;
}

static const CpuEntry* model_base(const ModelRegistry& registry, const CpuEntry& item,
                                  std::string_view name) {
    if (item.previous && name == item.canonical_name) return item.previous.get();
    return registry.find_cpu(item.architecture, name);
}

static const OptimizationEntry* model_base(const ModelRegistry& registry, const OptimizationEntry& item,
                                           std::string_view name) {
    if (item.previous && name == item.canonical_name) return item.previous.get();
    return registry.find_optimization(name);
}

using CpuGraph = std::vector<std::pair<const CpuEntry*, unsigned>>;

static ResolvedCpu resolve_cpu_properties(const ModelRegistry& registry, const CpuEntry& entry,
                                          const CpuGraph& graph) {
    ResolvedCpu result;
    // The features are the entry's own or the union of its bases', in order.
    std::vector<const CpuEntry*> visited;
    const auto collect = [&](const auto& self, const CpuEntry& item) -> void {
        if (std::find(visited.begin(), visited.end(), &item) != visited.end()) {
            return;
        }
        visited.push_back(&item);
        if (!item.features) {
            for (const auto& name : item.inherits) {
                if (const auto* next = model_base(registry, item, name)) self(self, *next);
            }
            return;
        }
        append_set_members(result.features, *item.features);
    };
    collect(collect, entry);
    for (const auto& [cpu, depth] : graph) {
        if (!cpu->operand_names.empty()) result.operand_names.push_back(&cpu->operand_names);
    }
    // Other values come from the nearest entry that sets them, and loading
    // rejected nearest entries that disagree, so deeper entries apply first.
    for (auto item = graph.rbegin(); item != graph.rend(); ++item) {
        const auto& cpu = *item->first;
        for (const auto& [name, stage] : cpu.hazard_stages) result.hazard_stages[name] = stage;
        if (cpu.schedule) result.schedule = *cpu.schedule;
        if (cpu.issue_width) result.issue_width = *cpu.issue_width;
        if (cpu.in_order) result.in_order = *cpu.in_order;
        if (cpu.per_site_indirect_prediction)
            result.per_site_indirect_prediction = *cpu.per_site_indirect_prediction;
        if (cpu.switch_dispatch_cost) result.switch_dispatch_cost = *cpu.switch_dispatch_cost;
        if (cpu.switch_dispatch_growth) result.switch_dispatch_growth = *cpu.switch_dispatch_growth;
        if (cpu.indirect_miss_cost) result.indirect_miss_cost = cpu.indirect_miss_cost;
        if (cpu.function_alignment) {
            result.function_alignment = cpu.function_alignment;
        }
        const auto merge = [](auto& destination, const auto& entries) {
            for (const auto& value : entries) {
                const auto found = std::ranges::find(destination, value.name,
                                                     &std::decay_t<decltype(value)>::name);
                if (found == destination.end()) destination.push_back(value);
                else *found = value;
            }
        };
        merge(result.caches, cpu.caches);
        merge(result.memories, cpu.memories);
    }
    std::ranges::sort(result.caches, [](const auto& a, const auto& b) {
        return std::tie(a.level, a.kind, a.name) < std::tie(b.level, b.kind, b.name);
    });
    std::ranges::sort(result.memories, {}, &CpuMemory::name);
    return result;
}

ResolvedCpu ModelRegistry::resolve_cpu(const TargetInfo& target, const CpuEntry& entry) const {
    const auto graph = inheritance_graph(entry, [&](const CpuEntry& item, std::string_view name) {
        return model_base(*this, item, name);
    });
    auto result = resolve_cpu_properties(*this, entry, graph);
    const auto costs = instruction_costs(target);
    result.instructions.reserve(costs.size());
    for (const auto& instruction : costs) {
        result.instructions.push_back(
            {instruction.latency, instruction.issue, true, {}, {}});
    }
    for (auto item = graph.rbegin(); item != graph.rend(); ++item) {
        for (const auto& block : item->first->instructions)
            result.instructions[block.instruction.value] = block_cost(costs, block);
    }
    return result;
}

std::vector<OptionAssignment> ModelRegistry::resolve_optimization(
    const OptimizationEntry& entry) const {
    // Each option comes from the nearest entry that sets it, and loading
    // rejected nearest entries that disagree, so deeper entries apply first.
    const auto graph = inheritance_graph(
        entry, [&](const OptimizationEntry& item, std::string_view name) {
            return model_base(*this, item, name);
        });
    std::map<std::string, OptionAssignment> settings;
    for (auto item = graph.rbegin(); item != graph.rend(); ++item) {
        for (const auto& setting : item->first->options) {
            settings.insert_or_assign(setting.name, setting);
        }
    }
    std::vector<OptionAssignment> result;
    for (auto& [name, setting] : settings) result.push_back(std::move(setting));
    return result;
}

ModelRegistry& model_registry(bool load_shipped) {
    static ModelRegistry registry(load_shipped);
    static const bool installed = (registry.install_instruction_tables(), true);
    (void)installed;
    return registry;
}

namespace {

const OptionDefinition* option_definition(
    std::span<const OptionDefinition> definitions, std::string_view name) {
    const auto found = std::find_if(
        definitions.begin(), definitions.end(),
        [&](const OptionDefinition& definition) {
            return definition.name == name;
        });
    return found == definitions.end() ? nullptr : &*found;
}

// Why an f.* or m.* property does not suit `definitions`, or nothing.
std::optional<std::string> option_problem(
    const OptionAssignment& option,
    std::span<const OptionDefinition> definitions, bool preset) {
    const auto* definition = option_definition(definitions, option.name);
    if (!definition) return "unknown option '" + option.name + "'";
    if (preset && !definition->presettable) {
        return "optimization presets cannot set option '" + option.name +
               "'";
    }
    std::string reason;
    if (!checked_option_value(*definition, option.value, reason)) {
        return "invalid value for option '" + option.name + "': " + reason;
    }
    return std::nullopt;
}

// Checks the f.*, m.*, and w.* properties of a preset or profile. An m.* property
// must suit each of `targets`, or, when `targets` is empty, some compiled-in
// target that defines it.
bool check_options(std::span<const OptionAssignment> options,
                   std::span<const TargetInfo* const> targets, bool preset,
                   Diagnostics& diagnostics) {
    for (const auto& option : options) {
        std::optional<std::string> problem;
        if (option.name.starts_with("f.") || option.name.starts_with("w.") ||
            option_definition(common_option_definitions(), option.name)) {
            problem =
                option_problem(option, common_option_definitions(), preset);
        } else if (!targets.empty()) {
            for (const auto* target : targets) {
                problem = option_problem(option, target->options, preset);
                if (problem) {
                    *problem += " for " + std::string(target->architecture);
                    break;
                }
            }
        } else {
            problem = "unknown option '" + option.name + "'";
            for (const auto* target : all_targets()) {
                if (!option_definition(target->options, option.name)) continue;
                problem = option_problem(option, target->options, preset);
                if (!problem) break;
            }
        }
        if (problem) {
            diagnostics.file_error(option.source, *problem);
            return false;
        }
    }
    return true;
}

// An m.arch or m.tune property names a cpu entry of each of `targets`, or,
// when `targets` is empty, of some compiled-in target; m.arch may add
// feature modifiers.
bool check_cpu_options(const ModelRegistry& registry,
                       std::span<const OptionAssignment> options,
                       std::span<const TargetInfo* const> targets,
                       Diagnostics& diagnostics,
                       std::span<const IndexedModel> sources,
                       std::optional<std::string_view> architecture) {
    for (const auto& option : options) {
        const auto* name = std::get_if<std::string>(&option.value);
        if ((option.name != "m.arch" && option.name != "m.tune") || !name) {
            continue;
        }
        std::string problem;
        const auto known = [&](const TargetInfo* target) {
            if (architecture && target->architecture != *architecture) {
                return indexed_cpu(sources, target->architecture, *name,
                                   option.name == "m.arch");
            }
            if (option.name == "m.tune") {
                return registry.find_cpu(target->architecture, *name) != nullptr;
            }
            return parse_cpu_selection(*target, *name, problem).has_value();
        };
        const auto candidates =
            targets.empty() ? std::span<const TargetInfo* const>(all_targets())
                            : targets;
        if (targets.empty() ? std::none_of(candidates.begin(),
                                           candidates.end(), known)
                            : !std::all_of(candidates.begin(),
                                           candidates.end(), known)) {
            diagnostics.file_error(
                option.source,
                !problem.empty() ? problem + " for option '" + option.name + "'"
                                 : "unknown cpu '" + *name + "' for option '" +
                                       option.name + "'");
            return false;
        }
    }
    return true;
}

template<class Entry>
std::vector<const Entry*> model_versions(const std::vector<Entry>& entries, std::size_t first = 0) {
    std::vector<const Entry*> versions;
    for (const auto& entry : std::span(entries).subspan(first))
        for (const Entry* item = &entry; item; item = item->previous.get()) versions.push_back(item);
    return versions;
}

bool check_cpus(const ModelRegistry& registry, Diagnostics& diagnostics,
                std::span<const IndexedModel> sources, std::size_t first);

// Checks the names that presets and profiles use, once every file is loaded:
// parents, architectures, targets, ABIs, manglings, presets, and options.
bool check_entries(const ModelRegistry& registry, Diagnostics& diagnostics,
                   std::span<const std::shared_ptr<ModelDeclaration>> declarations,
                   std::span<const IndexedModel> sources,
                   std::optional<std::string_view> architecture) {
    for (const auto& table : registry.init_tables()) {
        if (table.abi && !indexed_abi(sources, {}, *table.abi, true) &&
            std::none_of(registry.abis().begin(), registry.abis().end(),
                         [&](const AbiEntry& abi) {
                             return abi.function_selectable &&
                                    (abi.canonical_name == *table.abi ||
                                     std::find(abi.aliases.begin(),
                                               abi.aliases.end(),
                                               *table.abi) !=
                                         abi.aliases.end());
                         })) {
            diagnostics.file_error(table.source,
                                   "init_table '" + table.canonical_name +
                                       "' names unknown or not "
                                       "function-selectable ABI '" +
                                       *table.abi + "'");
            return false;
        }
    }
    const auto presets = model_versions(registry.optimizations());
    const auto preset_base = [&](const OptimizationEntry& item,
                                 std::string_view name) {
        return model_base(registry, item, name);
    };
    const auto preset_failure = [&](const OptimizationEntry& preset,
                                    std::string message) {
        diagnostics.file_error(preset.source, "optimization preset '" +
                                                  preset.canonical_name +
                                                  "' " + std::move(message));
        return false;
    };
    for (const auto* version : presets) {
        const auto& preset = *version;
        const auto fail = [&](std::string message) {
            return preset_failure(preset, std::move(message));
        };
        for (const auto& name : preset.inherits) {
            if (!registry.find_optimization(name)) {
                return fail("inherits unknown preset '" + name + "'");
            }
        }
        if (const auto cycle = inheritance_cycle(preset, preset_base)) {
            diagnostics.file_error(preset.source,
                                   "optimization inheritance cycle: " + *cycle);
            return false;
        }
        std::vector<const TargetInfo*> targets;
        for (const auto& name : preset.targets) {
            const auto* target = architecture_target(name);
            if (!target) {
                return fail("names unknown architecture '" + name +
                            "'");
            }
            targets.push_back(target);
        }
        if (!check_options(preset.options, targets, true, diagnostics) ||
            !check_cpu_options(registry, preset.options, targets,
                               diagnostics, sources, architecture)) {
            return false;
        }
    }
    // The nearest bases that set an option agree, unless the entry sets it.
    for (const auto* version : presets) {
        const auto& preset = *version;
        const auto problem = inheritance_conflict(
            inheritance_graph(preset, preset_base),
            [](const OptimizationEntry& entry) {
                std::map<std::string, OptionValue> result;
                for (const auto& setting : entry.options) {
                    result.emplace("'" + setting.name + "'", setting.value);
                }
                return result;
            });
        if (problem) return preset_failure(preset, *problem);
    }
    for (const auto& profile : registry.profiles()) {
        const auto context = [&]() {
            for (const auto& entry : declarations) {
                if (entry->domain == "profile" && entry->canonical_name == profile.canonical_name)
                    return entry->description();
            }
            return "profile '" + profile.canonical_name + "'";
        };
        const auto fail = [&](std::string message) {
            diagnostics.file_error(profile.source, context() + " " + message);
            return false;
        };
        const TargetInfo* target{};
        if (profile.target) {
            target = target_for_triple(*profile.target);
            if (!target) {
                return fail("names unimplemented target '" +
                            *profile.target + "'");
            }
        }
        if (target) {
            for (const auto& known : profile.known_registers) {
                const auto* view = find_register(*target, known.name);
                if (!view) return fail("known_registers names unknown register '" + known.name + "'");
                if (std::bit_width(known.value) > static_cast<int>(view->bits))
                    return fail("known_registers value does not fit '" + known.name + "'");
            }
        }
        if (profile.abi &&
            !indexed_abi(sources, target ? target->architecture : std::string_view{},
                         *profile.abi) &&
            std::none_of(registry.abis().begin(), registry.abis().end(),
                         [&](const AbiEntry& abi) {
                             return (!target || abi.architecture ==
                                                    target->architecture) &&
                                    (abi.canonical_name == *profile.abi ||
                                     std::find(abi.aliases.begin(),
                                               abi.aliases.end(),
                                               *profile.abi) !=
                                         abi.aliases.end());
                         })) {
            return fail("names unknown ABI '" + *profile.abi + "'" +
                        (target ? " for " + std::string(target->architecture)
                                : std::string{}));
        }
        if (profile.mangling &&
            std::none_of(registry.manglings().begin(),
                         registry.manglings().end(),
                         [&](const ManglingEntry& mangling) {
                             return mangling.canonical_name ==
                                    *profile.mangling;
                         })) {
            return fail("names unknown mangling '" + *profile.mangling + "'");
        }
        if (profile.optimization &&
            !registry.find_optimization(*profile.optimization)) {
            return fail("names unknown optimization preset '" +
                        *profile.optimization + "'");
        }
        if (profile.unwind && !registry.find_unwind(*profile.unwind)) {
            return fail("names unknown unwind entry '" + *profile.unwind + "'");
        }
        if (profile.debug && !registry.find_debug(*profile.debug)) {
            return fail("names unknown debug entry '" + *profile.debug + "'");
        }
        for (const auto* name : {&profile.constructors, &profile.destructors}) {
            if (!*name) continue;
            const auto* table = registry.find_init_table(**name);
            if (!table) {
                return fail("names unknown init_table '" + **name + "'");
            }
            if (table->abi && target &&
                !(architecture && target->architecture != *architecture &&
                  indexed_abi(sources, target->architecture, *table->abi)) &&
                !registry.find_abi(target->architecture, *table->abi,
                                   *profile.target)) {
                return fail("names init_table '" + **name +
                            "', whose ABI '" + *table->abi +
                            "' is not an ABI of " +
                            std::string(target->architecture));
            }
        }
        const std::span<const TargetInfo* const> targets =
            target ? std::span<const TargetInfo* const>(&target, 1)
                   : std::span<const TargetInfo* const>{};
        if (!check_options(profile.options, targets, false, diagnostics) ||
            !check_cpu_options(registry, profile.options, targets,
                               diagnostics, sources, architecture)) {
            diagnostics.command_note("while checking " + context());
            return false;
        }
    }
    return check_cpus(registry, diagnostics, sources, 0);
}

bool check_cpus(const ModelRegistry& registry, Diagnostics& diagnostics,
                std::span<const IndexedModel> sources, std::size_t first) {
    const auto cpu_base = [&](const CpuEntry& item, std::string_view name) {
        return model_base(registry, item, name);
    };
    const auto cpus = model_versions(registry.cpus(), first);
    const auto cpu_failure = [&](const CpuEntry& cpu, std::string message) {
        diagnostics.file_error(cpu.source, "cpu '" + cpu.canonical_name +
                                               "' " + std::move(message));
        return false;
    };
    for (const auto* version : cpus) {
        const auto& cpu = *version;
        for (const auto& name : cpu.inherits) {
            if (registry.find_cpu(cpu.architecture, name)) continue;
            for (const auto& other : registry.cpus()) {
                if (other.canonical_name == name) {
                    return cpu_failure(cpu, "inherits '" + name +
                                                "' of architecture " +
                                                other.architecture + ", not " +
                                                cpu.architecture);
                }
            }
            for (const auto& source : sources) {
                for (const auto& other : source.entries) {
                    if (other.domain == "cpu" && other.name == name) {
                        return cpu_failure(cpu, "inherits '" + name +
                                                    "' of architecture " +
                                                    other.architecture + ", not " +
                                                    cpu.architecture);
                    }
                }
            }
            return cpu_failure(cpu, "inherits unknown cpu '" + name + "'");
        }
        if (const auto cycle = inheritance_cycle(cpu, cpu_base)) {
            diagnostics.file_error(cpu.source, "cpu inheritance cycle: " + *cycle);
            return false;
        }
    }
    // The nearest bases that set the same tuning property or
    // describe an instruction agree unless the entry sets it, and the union
    // of the bases' features is consistent.
    for (const auto* version : cpus) {
        const auto& cpu = *version;
        if (cpu.inherits.empty()) continue;
        const auto& target = *architecture_target(cpu.architecture);
        const auto graph = inheritance_graph(cpu, cpu_base);
        auto problem = inheritance_conflict(graph, [](const CpuEntry& entry) {
            std::map<std::string, unsigned> result;
            for (const auto& [name, number] : entry.operand_names)
                result.emplace("operand name '" + name + "'", number);
            for (const auto& [name, stage] : entry.hazard_stages)
                result.emplace("hazard stage '" + name + "'", stage);
            if (entry.issue_width) result.emplace("'issue_width'", *entry.issue_width);
            if (entry.in_order) result.emplace("'in_order'", *entry.in_order);
            if (entry.per_site_indirect_prediction)
                result.emplace("'per_site_indirect_prediction'", *entry.per_site_indirect_prediction);
            if (entry.switch_dispatch_cost)
                result.emplace("'switch_dispatch_cost'", *entry.switch_dispatch_cost);
            if (entry.switch_dispatch_growth)
                result.emplace("'switch_dispatch_growth'", *entry.switch_dispatch_growth);
            if (entry.indirect_miss_cost)
                result.emplace("'indirect_miss_cost'", *entry.indirect_miss_cost);
            if (entry.function_alignment) {
                result.emplace("'function_alignment'", *entry.function_alignment);
            }
            return result;
        });
        if (!problem) {
            problem = inheritance_conflict(graph, [](const CpuEntry& entry) {
                std::map<std::string, std::vector<unsigned>> result;
                if (entry.schedule) result.emplace("'schedule'", *entry.schedule);
                return result;
            });
        }
        if (!problem) {
            const auto costs = registry.instruction_costs(target);
            problem = inheritance_conflict(graph, [&](const CpuEntry& entry) {
                std::map<std::string, std::tuple<unsigned, unsigned, bool,
                                                 std::optional<unsigned>,
                                                 std::optional<unsigned>>> result;
                for (const auto& block : entry.instructions) {
                    const auto cost = block_cost(costs, block);
                    result.emplace("instruction '" + block.name + "'",
                                   std::tuple{cost.latency, cost.issue, cost.available,
                                              cost.minimum_latency, cost.minimum_issue});
                }
                return result;
            });
        }
        if (!problem) {
            problem = inheritance_conflict(graph, [](const CpuEntry& entry) {
                std::map<std::string, CpuCache> result;
                for (const auto& cache : entry.caches) {
                    result.emplace("cache '" + cache.name + "'", cache);
                }
                return result;
            });
        }
        if (!problem) {
            problem = inheritance_conflict(graph, [](const CpuEntry& entry) {
                std::map<std::string, CpuMemory> result;
                for (const auto& memory : entry.memories) {
                    result.emplace("memory '" + memory.name + "'", memory);
                }
                return result;
            });
        }
        if (problem) return cpu_failure(cpu, *problem);
        const auto resolved = resolve_cpu_properties(registry, cpu, graph);
        for (std::size_t index = 1; index < resolved.caches.size(); ++index) {
            const auto& previous = resolved.caches[index - 1];
            const auto& cache = resolved.caches[index];
            if (previous.level == cache.level && previous.kind == cache.kind) {
                return cpu_failure(cpu, "has caches '" + previous.name + "' and '" +
                    cache.name + "' at level " + std::to_string(cache.level) +
                    " with kind '" + std::string(cache_kind_name(cache.kind)) + "'");
            }
        }
        if (cpu.features) continue;
        if (const auto features = feature_problem(
                target, resolved.features)) {
            return cpu_failure(cpu, "inherits conflicting features: " + *features);
        }
    }
    return true;
}

// Resolves -mdata-bases into the contents of the entries it selects.
bool select_data_bases(const ModelRegistry& registry, const TargetInfo& target,
                       const AbiEntry& abi, CompilerOptions& options,
                       Diagnostics& diagnostics) {
    options.data_bases.clear();
    const auto value = std::string(resolved_text(options, "m.data-bases"));
    if (value == "none") return true;
    const auto* resolved = find_resolved_option(options, "m.data-bases");
    const auto fail = [&](const std::string& message) {
        diagnostics.command_error(message + " from " + resolved->source);
        return false;
    };
    std::vector<const DataBaseEntry*> entries;
    for (std::size_t begin = 0; begin <= value.size();) {
        const auto end = std::min(value.find(',', begin), value.size());
        const auto name = value.substr(begin, end - begin);
        begin = end + 1;
        if (name.empty() || name == "none") {
            return fail("-mdata-bases expects 'none' or data_base entry "
                        "names separated by commas");
        }
        const auto* entry = registry.find_data_base(name);
        if (!entry) return fail("unknown data_base entry '" + name + "'");
        for (const auto* other : entries) {
            if (other == entry) {
                return fail("-mdata-bases lists '" + name + "' twice");
            }
            for (const auto& section : entry->sections) {
                if (std::find(other->sections.begin(), other->sections.end(),
                              section) != other->sections.end()) {
                    return fail("data_base entries '" + other->canonical_name +
                                "' and '" + name + "' both name section '" +
                                section + "'");
                }
            }
        }
        if (target.data_base_registers.empty()) {
            return fail("target " + std::string(target.architecture) +
                        " has no base-relative data addressing; data_base '" +
                        name + "'");
        }
        const auto& bases = target.data_base_registers;
        if (std::find(bases.begin(), bases.end(), entry->base) ==
            bases.end()) {
            std::string names;
            for (const auto base : bases) {
                names += (names.empty() ? "'" : ", '") + std::string(base) +
                         "'";
            }
            diagnostics.file_error(
                entry->base_source,
                "data_base '" + name + "' base register '" + entry->base +
                    "' cannot hold a data base on " +
                    std::string(target.architecture) + "; it uses " + names);
            return false;
        }
        if (abi_carries_register(target, abi, entry->base)) {
            diagnostics.file_error(
                entry->base_source,
                "data_base '" + name + "' base register '" + entry->base +
                    "' carries arguments or results in ABI '" +
                    abi.canonical_name + "'");
            return false;
        }
        entries.push_back(entry);
    }
    for (const auto* entry : entries) {
        options.data_bases.push_back(
            {entry->canonical_name, entry->base, entry->sections,
             entry->max_size, entry->writable, entry->readonly,
             entry->literal, entry->external});
    }
    return true;
}

} // namespace

static std::vector<IndexedModel> shipped_sources(bool instructions_only = false) {
    std::vector<IndexedModel> sources;
    for (const auto& shipped : shipped_model_sources()) {
        IndexedModel source;
        source.origin = shipped.name;
        if (!shipped.instruction_architecture.empty()) {
            source.instruction_catalog = &shipped;
        } else if (!instructions_only) {
            for (const auto piece : shipped.text) source.text += piece;
            index_model(source);
        }
        sources.push_back(std::move(source));
    }
    return sources;
}

// The image omits syntax trees. Recreate the original declaration order
// before adding another architecture or rebinding a name.
bool ModelRegistry::expand_shipped(Diagnostics& diagnostics) {
    if (prepared_architecture_.empty()) return true;
    auto sources = shipped_sources();
    ModelRegistry full(false);
    for (const auto& [origin, text] : prepared_files_) {
        auto& source = sources.emplace_back();
        source.origin = origin;
        source.text = text;
        index_model(source, true);
    }
    if (!full.load_sources(sources, diagnostics, true) ||
        !full.load_sources(sources, diagnostics, false, prepared_architecture_) ||
        !full.complete_instructions(diagnostics, prepared_architecture_)) return false;
    full.loaded_files_ = std::move(loaded_files_);
    full.install_instruction_tables();
    *this = std::move(full);
    return true;
}

std::optional<std::string_view> selected_model_architecture(
    const ModelRegistry& registry, const CompilerOptions& options) {
    const auto* requested_profile =
        options.profile_explicit && options.profile != "default"
            ? registry.find_profile(options.profile) : nullptr;
    const auto triple = !options.target_explicit && requested_profile && requested_profile->target
                            ? std::string_view(*requested_profile->target)
                            : std::string_view(options.target);
    const auto* requested_target = target_for_triple(triple);
    const bool all = options.print_targets || options.print_models || options.print_profiles ||
                     options.print_manglings || options.print_optimizations ||
                     options.print_data_bases || options.print_init_tables ||
                     (options.print_cpus && !options.target_explicit);
    return all ? std::nullopt : std::optional<std::string_view>(
                                requested_target ? requested_target->architecture : std::string_view{});
}

bool ModelRegistry::load_text(CompilerOptions& options, Diagnostics& diagnostics) {
    if (!expand_shipped(diagnostics)) return false;
    const bool initial = origins_.empty();
    std::vector<IndexedModel> user;
    for (const auto& path : options.model_paths) {
        std::error_code error;
        if (!std::filesystem::is_directory(path, error)) {
            diagnostics.command_error(
                "Cross model search path is not a directory: '" +
                path.string() + "'");
            return false;
        }
    }
    std::unordered_set<std::string> files;
    options.model_text.clear();
    for (const auto& file : options.model_files) {
        std::error_code error;
        std::optional<std::filesystem::path> resolved;
        if (std::filesystem::is_regular_file(file, error)) {
            resolved = file;
        } else if (!file.is_absolute()) {
            for (const auto& path : options.model_paths) {
                const auto candidate = path / file;
                error.clear();
                if (std::filesystem::is_regular_file(candidate, error)) {
                    resolved = candidate;
                    break;
                }
            }
        }
        if (!resolved) {
            diagnostics.command_error(
                "cannot find Cross model file '" + file.string() + "'");
            return false;
        }
        const auto identity = normalized(*resolved);
        if (!files.insert(identity).second) continue;
        std::ifstream input(*resolved, std::ios::binary);
        if (!input) {
            diagnostics.command_error("cannot read Cross model file '" + resolved->string() + "'");
            return false;
        }
        std::ostringstream contents;
        contents << input.rdbuf();
        auto text = std::move(contents).str();
        options.model_text += std::to_string(text.size()) + ':' + text;
        if (loaded_files_.contains(identity)) continue;
        IndexedModel source{std::move(text), identity, {}};
        if (!validate_model_text(source, diagnostics)) return false;
        index_model(source, true);
        user.push_back(std::move(source));
    }

    // Adding a CPU or editing instructions cannot rebind a profile,
    // ABI or existing CPU. Start with the checked registry in that case.
    const bool can_prepare = initial && options.print_model_entries.empty() &&
                             !shipped_model_image({}).empty();
    ModelRegistry defaults(false);
    bool extend = false;
    if (can_prepare && !user.empty() && std::ranges::all_of(user, [](const auto& source) {
            return std::ranges::all_of(source.entries, [](const auto& e) {
                return e.domain == "instruction" || (e.domain == "cpu" && !e.replaces);
            });
        })) {
        ModelImage<false> common;
        common.input = shipped_model_image({});
        common.common(defaults);
        const auto selected = selected_model_architecture(defaults, options);
        extend = selected && !selected->empty() && !shipped_model_image(*selected).empty();
    }
    auto sources = shipped_sources(extend);
    const auto shipped = sources.size();
    for (auto& source : user) sources.push_back(std::move(source));
    if (!extend && !load_sources(sources, diagnostics, true)) return false;
    const auto architecture = selected_model_architecture(extend ? defaults : *this, options);
    ModelImage<false> image;
    if (can_prepare && architecture && !architecture->empty())
        image.input = shipped_model_image(*architecture);
    const bool prepared = !image.input.empty();
    if (prepared) {
        image(defaults.abis_, defaults.cpus_);
        if (!extend) defaults = ModelRegistry(false);
        read_catalog(defaults.instruction_tables_.emplace_back(), image.input);
    }
    const auto prior_cpus = defaults.cpus_.size();
    if (!load_sources(sources, diagnostics, false, architecture, prepared ? &defaults : nullptr)) return false;
    if (prepared) {
        prepared_architecture_ = *architecture;
        for (std::size_t i = shipped; i < sources.size(); ++i)
            prepared_files_.emplace_back(sources[i].origin, std::move(sources[i].text));
    }
    if (!complete_instructions(diagnostics, architecture)) return false;
    install_instruction_tables();
    if (!extend) return check_entries(*this, diagnostics, declarations_, sources, architecture);
    // Unknown bases can name CPUs from another architecture. Recover
    // their indexed names only when needed to distinguish the diagnostics.
    for (const auto& cpu : std::span(cpus_).subspan(prior_cpus)) {
        for (const auto& name : cpu.inherits) {
            if (find_cpu(cpu.architecture, name)) continue;
            auto all = shipped_sources();
            for (std::size_t i = shipped; i < sources.size(); ++i) all.push_back(std::move(sources[i]));
            return check_cpus(*this, diagnostics, all, prior_cpus);
        }
    }
    return check_cpus(*this, diagnostics, sources, prior_cpus);
}

bool configure_models(CompilerOptions& options, Diagnostics& diagnostics) {
    auto& registry = model_registry(false);
    if (!registry.restore_shipped(options)) {
        if (!registry.load_text(options, diagnostics)) return false;
    } else {
        options.model_text.clear();
    }

    const ProfileEntry* profile{};
    if (options.profile_explicit && options.profile != "default") {
        profile = registry.find_profile(options.profile);
        if (!profile) {
            diagnostics.command_error("unknown Cross model profile '" +
                                      options.profile + "'");
            return false;
        }
        if (!options.target_explicit && profile->target) {
            options.target = *profile->target;
        }
    }
    // The default profile also fixes the triple's default ABI, so an
    // ambiguous default is an error even when -mprofile names a profile.
    const auto defaults = registry.default_profiles(options.target);
    if (defaults.size() > 1) {
        std::string names;
        for (std::size_t index = 0; index < defaults.size(); ++index) {
            if (index != 0) {
                names += index + 1 < defaults.size() ? ", "
                         : defaults.size() > 2      ? ", and "
                                                    : " and ";
            }
            names += "'" + defaults[index]->canonical_name + "' (" +
                     defaults[index]->source + ")";
        }
        diagnostics.command_error("profiles " + names +
                                  " are equally specific defaults for "
                                  "target '" + options.target + "'");
        return false;
    }
    if (!profile && !defaults.empty()) profile = defaults.front();
    if (!profile && options.profile_explicit) {
        diagnostics.command_error(
            "no default Cross model profile matches target '" +
            options.target + "'");
        return false;
    }
    if (profile) {
        options.reserved_registers = profile->reserved_registers;
        options.profile = profile->canonical_name;
        options.minimum_protection_unit = profile->minimum_protection_unit;
        options.floating_environment = profile->floating_environment;
        if (!options.abi_explicit && profile->abi) options.abi = *profile->abi;
        if (!options.mangling_explicit && profile->mangling) {
            options.mangling = *profile->mangling;
        }
        if (!options.optimization_explicit && profile->optimization) {
            options.optimization = *profile->optimization;
        }
    }

    const auto* selected_target = target_for_triple(options.target);
    const auto* optimization =
        registry.find_optimization(options.optimization);
    if (!optimization) {
        diagnostics.command_error("unknown optimization preset '" +
                                  options.optimization + "'");
        return false;
    }

    // The targets of the preset and of each base restrict its use, and its
    // m.* settings need such a restriction.
    bool restricted{};
    for (const auto& [entry, depth] : inheritance_graph(
             *optimization,
             [&](const OptimizationEntry& item, std::string_view name) {
                 return model_base(registry, item, name);
             })) {
        const auto& targets = entry->targets;
        if (targets.empty() && !entry->no_targets) continue;
        restricted = true;
        if (!selected_target ||
            std::find(targets.begin(), targets.end(),
                      selected_target->architecture) == targets.end()) {
            diagnostics.command_error(
                "optimization preset '" + entry->canonical_name +
                "' is unavailable for target '" + options.target + "'");
            return false;
        }
    }
    const auto preset_options = registry.resolve_optimization(*optimization);
    for (const auto& setting : preset_options) {
        if (!restricted && setting.name.starts_with("m.")) {
            diagnostics.file_error(
                optimization->source,
                "optimization preset '" + optimization->canonical_name +
                    "' sets '" + setting.name +
                    "', so it or a base needs a targets restriction");
            return false;
        }
    }

    const std::span<const OptionDefinition> target_definitions =
        selected_target
            ? std::span<const OptionDefinition>(selected_target->options)
            : std::span<const OptionDefinition>{};
    const std::span<const OptionAssignment> profile_options =
        profile ? std::span<const OptionAssignment>(profile->options)
                : std::span<const OptionAssignment>{};
    for (auto& option : options.command_options) {
        if (option.name != "g") continue;
        if (const auto* enabled = std::get_if<bool>(&option.value)) {
            option.value = !*enabled ? std::string()
                           : profile && profile->debug ? *profile->debug
                                                       : std::string("dwarf");
        }
    }
    if (!resolve_registered_options(
            options, target_definitions, preset_options, profile_options,
            diagnostics)) {
        return false;
    }
    const auto object = format_for_triple(options.target);
    auto& setting = options.resolved_options.at("f.unwind-format");
    if (setting.origin == OptionOrigin::Default) {
        if (profile && profile->unwind) setting = {*profile->unwind, OptionOrigin::Profile, profile->source};
        else setting.value = std::string(object == ObjectFormat::Coff ? "seh" : "cfi");
    }
    const auto unwind_name = resolved_text(options, "f.unwind-format");
    const auto* unwind = registry.find_unwind(unwind_name);
    if (!unwind) {
        diagnostics.command_error("unknown unwind entry '" + std::string(unwind_name) + "' from " + setting.source);
        return false;
    }
    if (unwind->format == UnwindFormat::Ehabi) {
        if (object != ObjectFormat::Elf || !selected_target || selected_target->architecture != "arm") {
            diagnostics.command_error("EHABI unwind tables require 32-bit ARM ELF");
            return false;
        }
        if (options.asynchronous_unwind_tables) {
            diagnostics.command_error("EHABI describes call sites, use cfi for asynchronous unwind tables");
            return false;
        }
    }
    if ((unwind->format == UnwindFormat::Cfi && object == ObjectFormat::Coff) ||
        (unwind->format == UnwindFormat::Seh && object != ObjectFormat::Coff)) {
        diagnostics.command_error("unwind entry '" + unwind->canonical_name + "' requires " +
            (unwind->format == UnwindFormat::Cfi ? "ELF or Mach-O" : "COFF"));
        return false;
    }
    if (selected_target) {
        for (const auto& entry : registry.unwinds()) {
            const auto check = [&](const std::string& name) {
                const auto* reg = find_register(*selected_target, name);
                if (!reg) diagnostics.file_error(entry.source, "unwind entry '" + entry.canonical_name +
                    "' names unknown register '" + name + "' for " + options.target);
                return reg;
            };
            const auto check_list = [&](const auto& list) {
                std::set<std::string_view> seen;
                for (const auto& name : list) {
                    const auto* reg = check(name);
                    if (!reg) return false;
                    if (!seen.insert(reg->storage).second) {
                        diagnostics.file_error(entry.source, "duplicate unwind register '" + name + "'");
                        return false;
                    }
                }
                return true;
            };
            if ((entry.cfa_registers && !check_list(*entry.cfa_registers)) ||
                !check_list(entry.frame_registers) || !check_list(entry.registers)) return false;
            for (const auto& field : entry.fields)
                if (field.fact == UnwindFact::Save && !check(field.reg)) return false;
        }
    }
    options.unwind_records.reset();
    if ((unwind->format == UnwindFormat::Records || unwind->format == UnwindFormat::Ehabi) &&
        (options.unwind_tables || options.asynchronous_unwind_tables))
        options.unwind_records = std::make_shared<UnwindEntry>(*unwind);
    if (const auto debug = resolved_text(options, "g"); !debug.empty()) {
        const auto* entry = registry.find_debug(debug);
        if (!entry) {
            diagnostics.command_error("unknown debug entry '" +
                                      std::string(debug) + "' from " +
                                      find_resolved_option(options, "g")->source);
            return false;
        }
        options.debug_info = DebugInfoOptions{
            entry->eh_frame, entry->lines, entry->frames, entry->variables,
            entry->types};
    }
    if (selected_target &&
        !normalize_subtarget_options(
            *selected_target, options, diagnostics)) {
        return false;
    }

    const auto* mangling = registry.find_mangling(options.mangling);
    if (!mangling) {
        diagnostics.command_error("unknown name-mangling model '" +
                                  options.mangling + "'");
        return false;
    }
    options.mangling = mangling->canonical_name;
    if (const auto* target = target_for_triple(options.target)) {
        const auto* abi = registry.find_abi(
            target->architecture, options.abi, options.target);
        if (!abi) {
            diagnostics.command_error("unknown ABI model '" + options.abi +
                                      "' for target '" + options.target + "'");
            return false;
        }
        options.abi = abi->canonical_name;
        if (!select_data_bases(registry, *target, *abi, options,
                               diagnostics)) {
            return false;
        }
        // The profile's initializer tables, which check_entries found, with
        // their ABIs resolved for the target.
        const auto select_table = [&](const std::optional<std::string>& name,
                                      std::optional<InitTableOptions>& selected) {
            selected.reset();
            if (!profile || !name) return true;
            const auto& table = *registry.find_init_table(*name);
            InitTableOptions result{table.canonical_name, table.section,
                                    table.priority_section.value_or(""),
                                    table.invert_priority, {}};
            if (table.abi) {
                const auto* call_abi = registry.find_abi(
                    target->architecture, *table.abi, options.target);
                if (!call_abi || !call_abi->function_selectable) {
                    diagnostics.file_error(
                        table.source,
                        "init_table '" + table.canonical_name + "' names ABI '" +
                            *table.abi + "', which is not a function-selectable "
                            "ABI of target '" + options.target + "'");
                    return false;
                }
                result.abi = call_abi->canonical_name;
            }
            selected = std::move(result);
            return true;
        };
        if (!select_table(profile ? profile->constructors : std::nullopt,
                          options.constructor_table) ||
            !select_table(profile ? profile->destructors : std::nullopt,
                          options.destructor_table)) {
            return false;
        }
    }
    return true;
}

namespace {

enum class ManglingRuntimeType { Text, Integer, Boolean };

struct ManglingValue {
    ManglingRuntimeType type{ManglingRuntimeType::Text};
    std::string text;
    std::uint64_t integer{};
    bool boolean{};
};

struct ManglingEvaluationState {
    std::unordered_map<std::string, std::uint64_t> substitutions;
    std::uint64_t next_substitution{};
    bool failed{};
};

struct ManglingEvaluationContext {
    ManglingEntityDescriptor descriptor;
    const ManglingEntry* mangling{};
    ManglingEvaluationState* state{};
    std::string_view entity;
    std::string_view text;
    std::string_view mode;
    std::span<const ManglingArgument> arguments;
    std::uint64_t index{};
    std::uint64_t count{};
    std::optional<std::uint64_t> substitution_index;
    std::unordered_map<std::string, ManglingValue> variables;
    unsigned helper_depth{};
};

std::string ascii_case(std::string text, bool upper) {
    for (char& character : text) {
        if (upper && character >= 'a' && character <= 'z') {
            character = static_cast<char>(character - ('a' - 'A'));
        } else if (!upper && character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character + ('a' - 'A'));
        }
    }
    return text;
}

std::string render_radix(std::uint64_t value, std::uint64_t radix) {
    if (radix < 2 || radix > 36) return {};
    static constexpr std::string_view digits =
        "0123456789abcdefghijklmnopqrstuvwxyz";
    char buffer[65]{};
    auto* current = std::end(buffer);
    do {
        *--current = digits[static_cast<std::size_t>(value % radix)];
        value /= radix;
    } while (value != 0);
    return {current, std::end(buffer)};
}

ManglingValue evaluate_mangling_expression(
    const ManglingExpression& expression,
    const ManglingEvaluationContext& context) {
    switch (expression.kind) {
    case ManglingExpressionKind::Literal:
        return {.text = expression.literal};
    case ManglingExpressionKind::IntegerLiteral:
        return {.type = ManglingRuntimeType::Integer,
                .text = {},
                .integer = expression.integer};
    case ManglingExpressionKind::BooleanLiteral:
        return {.type = ManglingRuntimeType::Boolean,
                .text = {},
                .integer = 0,
                .boolean = expression.boolean};
    case ManglingExpressionKind::Name:
        return {.text = std::string(context.descriptor.qualified_name)};
    case ManglingExpressionKind::Entity:
        return {.text = std::string(context.entity)};
    case ManglingExpressionKind::Kind:
        return {.text = std::string(context.descriptor.kind)};
    case ManglingExpressionKind::Result:
        return {.text = std::string(context.descriptor.result)};
    case ManglingExpressionKind::Variadic:
        return {.type = ManglingRuntimeType::Boolean,
                .text = {},
                .integer = 0,
                .boolean = context.descriptor.variadic};
    case ManglingExpressionKind::ParameterCount:
        return {.type = ManglingRuntimeType::Integer,
                .text = {},
                .integer = static_cast<std::uint64_t>(
                    context.descriptor.parameters.size())};
    case ManglingExpressionKind::Text:
        return {.text = std::string(context.text)};
    case ManglingExpressionKind::Mode:
        return {.text = std::string(context.mode)};
    case ManglingExpressionKind::Index:
        return {.type = ManglingRuntimeType::Integer,
                .text = {},
                .integer = context.index};
    case ManglingExpressionKind::Count:
        return {.type = ManglingRuntimeType::Integer,
                .text = {},
                .integer = context.count};
    case ManglingExpressionKind::SubstitutionIndex:
        return {.type = ManglingRuntimeType::Integer,
                .text = {},
                .integer = context.substitution_index.value_or(0)};
    case ManglingExpressionKind::Variable: {
        const auto found = context.variables.find(expression.literal);
        return found == context.variables.end() ? ManglingValue{}
                                                : found->second;
    }
    case ManglingExpressionKind::HelperCall: {
        if (!context.mangling || !context.state ||
            context.helper_depth >= 128) {
            if (context.state) context.state->failed = true;
            return {};
        }
        const auto helper = std::find_if(
            context.mangling->helpers.begin(),
            context.mangling->helpers.end(),
            [&](const ManglingHelper& candidate) {
                return candidate.name == expression.literal;
            });
        if (helper == context.mangling->helpers.end() ||
            helper->parameters.size() != expression.operands.size()) {
            context.state->failed = true;
            return {};
        }
        std::vector<ManglingValue> arguments;
        arguments.reserve(expression.operands.size());
        for (const auto& operand : expression.operands) {
            arguments.push_back(
                evaluate_mangling_expression(operand, context));
        }
        auto nested = context;
        nested.variables.clear();
        nested.helper_depth = context.helper_depth + 1;
        for (std::size_t index = 0; index < arguments.size(); ++index) {
            nested.variables.emplace(
                helper->parameters[index].name,
                std::move(arguments[index]));
        }
        return evaluate_mangling_expression(
            helper->expression, nested);
    }
    case ManglingExpressionKind::Concat: {
        ManglingValue result;
        for (const auto& operand : expression.operands) {
            result.text +=
                evaluate_mangling_expression(operand, context).text;
        }
        return result;
    }
    case ManglingExpressionKind::Decimal:
        return {
            .text = std::to_string(
                evaluate_mangling_expression(
                    expression.operands.front(), context)
                    .integer)};
    case ManglingExpressionKind::Hex: {
        char buffer[17]{};
        const auto integer =
            evaluate_mangling_expression(
                expression.operands.front(), context)
                .integer;
        const auto converted =
            std::to_chars(std::begin(buffer), std::end(buffer), integer, 16);
        return {.text = std::string(buffer, converted.ptr)};
    }
    case ManglingExpressionKind::Radix:
        return {.text = render_radix(
                    evaluate_mangling_expression(
                        expression.operands[0], context)
                        .integer,
                    evaluate_mangling_expression(
                        expression.operands[1], context)
                        .integer)};
    case ManglingExpressionKind::Bytes:
    case ManglingExpressionKind::Length:
        return {
            .type = ManglingRuntimeType::Integer,
            .text = {},
            .integer = static_cast<std::uint64_t>(
                evaluate_mangling_expression(
                    expression.operands.front(), context)
                    .text.size())};
    case ManglingExpressionKind::Path: {
        ManglingValue result;
        const auto separator =
            evaluate_mangling_expression(expression.operands[0], context).text;
        std::vector<std::string_view> components;
        const auto name = context.descriptor.qualified_name;
        for (std::size_t begin = 0; begin < name.size();) {
            const auto end = name.find("::", begin);
            components.push_back(name.substr(
                begin, end == std::string_view::npos
                           ? name.size() - begin
                           : end - begin));
            if (end == std::string_view::npos) break;
            begin = end + 2;
        }
        if (expression.operands.size() == 3 &&
            evaluate_mangling_expression(
                expression.operands[2], context)
                .boolean) {
            std::reverse(components.begin(), components.end());
        }
        for (std::size_t index = 0; index < components.size(); ++index) {
            if (index != 0) result.text += separator;
            auto item = context;
            item.text = components[index];
            item.index = static_cast<std::uint64_t>(index);
            item.count = static_cast<std::uint64_t>(components.size());
            result.text +=
                evaluate_mangling_expression(expression.operands[1], item)
                    .text;
        }
        return result;
    }
    case ManglingExpressionKind::Arguments: {
        ManglingValue result;
        const auto separator =
            evaluate_mangling_expression(expression.operands[0], context).text;
        for (std::size_t index = 0; index < context.arguments.size();
             ++index) {
            if (index != 0) result.text += separator;
            const auto& argument = context.arguments[index];
            auto item = context;
            item.text = argument.spelling;
            item.index = static_cast<std::uint64_t>(index);
            item.count =
                static_cast<std::uint64_t>(context.arguments.size());
            const auto operand =
                argument.kind == ManglingArgument::Kind::Type ? 1U : 2U;
            result.text +=
                evaluate_mangling_expression(
                    expression.operands[operand], item)
                    .text;
        }
        return result;
    }
    case ManglingExpressionKind::Parameters: {
        ManglingValue result;
        const auto separator =
            evaluate_mangling_expression(expression.operands[0], context).text;
        for (std::size_t index = 0;
             index < context.descriptor.parameters.size(); ++index) {
            if (index != 0) result.text += separator;
            const auto& parameter = context.descriptor.parameters[index];
            auto item = context;
            item.text = parameter.spelling;
            item.mode = parameter.mode;
            item.index = static_cast<std::uint64_t>(index);
            item.count = static_cast<std::uint64_t>(
                context.descriptor.parameters.size());
            result.text +=
                evaluate_mangling_expression(expression.operands[1], item)
                    .text;
        }
        return result;
    }
    case ManglingExpressionKind::Select:
        return evaluate_mangling_expression(
            expression.operands[
                evaluate_mangling_expression(
                    expression.operands[0], context)
                        .boolean
                    ? 1U
                    : 2U],
            context);
    case ManglingExpressionKind::Equal: {
        const auto left =
            evaluate_mangling_expression(expression.operands[0], context);
        const auto right =
            evaluate_mangling_expression(expression.operands[1], context);
        bool equal{};
        switch (left.type) {
        case ManglingRuntimeType::Integer:
            equal = left.integer == right.integer;
            break;
        case ManglingRuntimeType::Boolean:
            equal = left.boolean == right.boolean;
            break;
        case ManglingRuntimeType::Text:
            equal = left.text == right.text;
            break;
        }
        return {.type = ManglingRuntimeType::Boolean,
                .text = {},
                .integer = 0,
                .boolean = equal};
    }
    case ManglingExpressionKind::Not:
        return {
            .type = ManglingRuntimeType::Boolean,
            .text = {},
            .integer = 0,
            .boolean = !evaluate_mangling_expression(
                            expression.operands[0], context)
                            .boolean};
    case ManglingExpressionKind::And: {
        for (const auto& operand : expression.operands) {
            if (!evaluate_mangling_expression(operand, context).boolean) {
                return {.type = ManglingRuntimeType::Boolean,
                        .text = {},
                        .integer = 0,
                        .boolean = false};
            }
        }
        return {.type = ManglingRuntimeType::Boolean,
                .text = {},
                .integer = 0,
                .boolean = true};
    }
    case ManglingExpressionKind::Or: {
        for (const auto& operand : expression.operands) {
            if (evaluate_mangling_expression(operand, context).boolean) {
                return {.type = ManglingRuntimeType::Boolean,
                        .text = {},
                        .integer = 0,
                        .boolean = true};
            }
        }
        return {.type = ManglingRuntimeType::Boolean,
                .text = {},
                .integer = 0,
                .boolean = false};
    }
    case ManglingExpressionKind::Add: {
        const auto left =
            evaluate_mangling_expression(expression.operands[0], context)
                .integer;
        const auto right =
            evaluate_mangling_expression(expression.operands[1], context)
                .integer;
        const auto maximum = std::numeric_limits<std::uint64_t>::max();
        return {.type = ManglingRuntimeType::Integer,
                .text = {},
                .integer = right > maximum - left ? maximum : left + right};
    }
    case ManglingExpressionKind::Subtract: {
        const auto left =
            evaluate_mangling_expression(expression.operands[0], context)
                .integer;
        const auto right =
            evaluate_mangling_expression(expression.operands[1], context)
                .integer;
        return {.type = ManglingRuntimeType::Integer,
                .text = {},
                .integer = left < right ? 0 : left - right};
    }
    case ManglingExpressionKind::Slice: {
        const auto text =
            evaluate_mangling_expression(expression.operands[0], context).text;
        const auto begin =
            evaluate_mangling_expression(expression.operands[1], context)
                .integer;
        const auto count =
            evaluate_mangling_expression(expression.operands[2], context)
                .integer;
        if (begin >= text.size()) return {};
        const auto available =
            static_cast<std::uint64_t>(text.size()) - begin;
        return {.text = text.substr(
                    static_cast<std::size_t>(begin),
                    static_cast<std::size_t>(std::min(count, available)))};
    }
    case ManglingExpressionKind::Replace: {
        auto text =
            evaluate_mangling_expression(expression.operands[0], context).text;
        const auto sought =
            evaluate_mangling_expression(expression.operands[1], context).text;
        const auto replacement =
            evaluate_mangling_expression(expression.operands[2], context).text;
        if (sought.empty()) return {.text = std::move(text)};
        for (std::size_t offset = 0;
             (offset = text.find(sought, offset)) != std::string::npos;) {
            text.replace(offset, sought.size(), replacement);
            offset += replacement.size();
        }
        return {.text = std::move(text)};
    }
    case ManglingExpressionKind::Lookup: {
        const auto key =
            evaluate_mangling_expression(expression.operands[0], context)
                .text;
        for (std::size_t index = 2; index < expression.operands.size();
             index += 2) {
            if (evaluate_mangling_expression(
                    expression.operands[index], context)
                    .text == key) {
                return evaluate_mangling_expression(
                    expression.operands[index + 1], context);
            }
        }
        return evaluate_mangling_expression(
            expression.operands[1], context);
    }
    case ManglingExpressionKind::Lower:
    case ManglingExpressionKind::Upper:
        return {.text = ascii_case(
                    evaluate_mangling_expression(
                        expression.operands[0], context)
                        .text,
                    expression.kind == ManglingExpressionKind::Upper)};
    case ManglingExpressionKind::StartsWith:
    case ManglingExpressionKind::EndsWith:
    case ManglingExpressionKind::Contains: {
        const auto text =
            evaluate_mangling_expression(expression.operands[0], context).text;
        const auto fragment =
            evaluate_mangling_expression(expression.operands[1], context).text;
        const bool result =
            expression.kind == ManglingExpressionKind::StartsWith
                ? text.starts_with(fragment)
                : expression.kind == ManglingExpressionKind::EndsWith
                      ? text.ends_with(fragment)
                      : text.find(fragment) != std::string::npos;
        return {.type = ManglingRuntimeType::Boolean,
                .text = {},
                .integer = 0,
                .boolean = result};
    }
    case ManglingExpressionKind::Substitute: {
        if (!context.state) return {};
        const auto key =
            evaluate_mangling_expression(
                expression.operands[0], context)
                .text;
        const auto found = context.state->substitutions.find(key);
        if (found != context.state->substitutions.end()) {
            auto reference = context;
            reference.substitution_index = found->second;
            return evaluate_mangling_expression(
                expression.operands[2], reference);
        }
        const auto index = context.state->next_substitution++;
        context.state->substitutions.emplace(key, index);
        return evaluate_mangling_expression(
            expression.operands[1], context);
    }
    }
    return {};
}

std::string evaluate_mangling_rule(
    const ManglingEntry& mangling,
    const ManglingExpression& expression,
    const ManglingEntityDescriptor& descriptor,
    ManglingEvaluationState& state,
    std::string_view entity = {},
    std::span<const ManglingArgument> arguments = {}) {
    ManglingEvaluationContext context;
    context.descriptor = descriptor;
    context.mangling = &mangling;
    context.state = &state;
    context.entity = entity;
    context.arguments = arguments;
    context.count =
        static_cast<std::uint64_t>(arguments.size());
    auto result =
        evaluate_mangling_expression(expression, context).text;
    return state.failed ? std::string{} : result;
}

} // namespace

std::string encode_model_link_name(std::string_view qualified_name, bool label,
                                   std::string_view mangling_name) {
    return encode_model_link_name(
        {.qualified_name = qualified_name,
         .kind = label ? std::string_view{"label"}
                       : std::string_view{"entity"},
         .result = {},
         .parameters = {},
         .variadic = false},
        label, mangling_name);
}

std::string encode_model_link_name(
    const ManglingEntityDescriptor& entity, bool label,
    std::string_view mangling_name) {
    const auto* mangling = model_registry().find_mangling(mangling_name);
    if (!mangling) return {};
    ManglingEvaluationState state;
    return evaluate_mangling_rule(
        *mangling, label ? mangling->label : mangling->entity,
        entity, state);
}

std::optional<std::string> encode_model_local_name(
    const ManglingEntityDescriptor& entity, std::string_view mangling_name) {
    const auto* mangling = model_registry().find_mangling(mangling_name);
    if (!mangling || !mangling->local) return std::nullopt;
    ManglingEvaluationState state;
    return evaluate_mangling_rule(*mangling, *mangling->local, entity, state);
}

std::string encode_model_generic_link_name(
    std::string_view qualified_name,
    std::span<const ManglingArgument> arguments,
    std::string_view mangling_name) {
    return encode_model_generic_link_name(
        {.qualified_name = qualified_name,
         .kind = "function",
         .result = {},
         .parameters = {},
         .variadic = false},
        arguments, mangling_name);
}

std::string encode_model_generic_link_name(
    const ManglingEntityDescriptor& descriptor,
    std::span<const ManglingArgument> arguments,
    std::string_view mangling_name) {
    const auto* mangling = model_registry().find_mangling(mangling_name);
    if (!mangling) return {};
    ManglingEvaluationState entity_state;
    const auto entity =
        evaluate_mangling_rule(
            *mangling, mangling->entity, descriptor, entity_state);
    ManglingEvaluationState generic_state;
    return evaluate_mangling_rule(
        *mangling, mangling->generic, descriptor, generic_state, entity,
        arguments);
}

} // namespace cross
