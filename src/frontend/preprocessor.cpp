// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "frontend/preprocessor.hpp"

#include "frontend/ast.hpp"
#include "frontend/builtin_registry.hpp"
#include "frontend/name.hpp"
#include "frontend/preprocessor_expression.hpp"
#include "frontend/semantic.hpp"
#include "model/model.hpp"
#include "target/subtarget.hpp"
#include "target/target.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <iterator>
#include <sstream>

namespace cross {

struct PreprocessingLine {
    SourceFile* file;
    std::size_t offset;
    unsigned number;
    std::string text;
    std::vector<TextRun> runs;
    unsigned physical_lines{1};

    SourceLocation location() const { return {file, offset, number, 1}; }
};

namespace {

std::string trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) text.remove_suffix(1);
    return std::string(text);
}

bool identifier_start(char ch) {
    return std::isalpha(static_cast<unsigned char>(ch)) != 0 || ch == '_' || ch == '$';
}

bool identifier_continue(char ch) {
    return std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_' || ch == '$';
}

// The end of the possibly qualified name starting at `begin`. Only `::`
// followed by an identifier continues it: labels are a parser concept, so
// `case K:` and `x ? K : y` both expand K.
std::size_t name_end(std::string_view text, std::size_t begin) {
    auto end = begin;
    for (;;) {
        while (end < text.size() && identifier_continue(text[end])) ++end;
        if (end + 2 >= text.size() || text[end] != ':' || text[end + 1] != ':' ||
            !identifier_start(text[end + 2])) return end;
        end += 2;
    }
}

// `start` locates text[0]; `runs` are the later discontinuities, in order.
SourceLocation run_location(SourceLocation start, std::span<const TextRun> runs,
                            std::size_t index) {
    const auto after = std::upper_bound(
        runs.begin(), runs.end(), index,
        [](std::size_t at, const TextRun& run) { return at < run.index; });
    std::size_t base = 0;
    if (after != runs.begin()) {
        start = std::prev(after)->location;
        base = std::prev(after)->index;
    }
    start.column += static_cast<unsigned>(index - base);
    start.offset += index - base;
    return start;
}

// Splicing precedes comment removal. Keep original positions even though
// includes and continued directive lines later form one flattened stream.
std::vector<PreprocessingLine> preprocessing_lines(SourceFile& file,
                                                  std::vector<SourceLocation>& unterminated_comments) {
    std::vector<PreprocessingLine> result;
    PreprocessingLine current{&file, 0, 1, {}, {}};
    unsigned line = 1;
    const auto& text = file.text;
    for (std::size_t i = 0; i < text.size();) {
        const auto ch = text[i];
        const auto next = i + 1 < text.size() ? text[i + 1] : '\0';
        if (ch == '\\' && (next == '\n' ||
            (next == '\r' && i + 2 < text.size() && text[i + 2] == '\n'))) {
            i += next == '\n' ? 2 : 3;
            ++line;
            ++current.physical_lines;
            current.runs.push_back({current.text.size(), {&file, i, line, 1}});
            continue;
        }
        if (ch == '\n' || (ch == '\r' && next == '\n')) {
            i += ch == '\r' && next == '\n' ? 2 : 1;
            result.push_back(std::move(current));
            current = {&file, i, ++line, {}, {}};
            continue;
        }
        current.text.push_back(ch);
        ++i;
    }
    if (!current.text.empty()) result.push_back(std::move(current));
    bool block_comment = false;
    SourceLocation comment_location;
    for (auto& item : result) {
        if (!block_comment && item.runs.empty() && item.text.find('/') == std::string::npos) continue;
        const auto raw = std::move(item.text);
        const auto raw_runs = std::move(item.runs);
        item.text.clear();
        item.runs.clear();
        // The raw index of each kept character; a comment's space keeps the
        // comment's position.
        std::vector<std::size_t> from;
        const auto keep = [&](char ch, std::size_t index) {
            item.text.push_back(ch);
            from.push_back(index);
        };
        char quote = '\0';
        for (std::size_t i = 0; i < raw.size();) {
            const auto ch = raw[i];
            const auto next = i + 1 < raw.size() ? raw[i + 1] : '\0';
            if (block_comment) {
                if (ch == '*' && next == '/') { block_comment = false; i += 2; }
                else ++i;
                continue;
            }
            if (quote != '\0') {
                keep(ch, i);
                ++i;
                if (ch == '\\' && i < raw.size()) { keep(raw[i], i); ++i; }
                else if (ch == quote) quote = '\0';
                continue;
            }
            if (ch == '/' && (next == '/' || next == '*')) {
                keep(' ', i);
                if (next == '/') break;
                block_comment = true;
                comment_location = run_location(item.location(), raw_runs, i);
                i += 2;
                continue;
            }
            if (ch == '\'' || ch == '"') quote = ch;
            keep(ch, i);
            ++i;
        }
        if (raw_runs.empty() && from.size() == raw.size()) continue;
        auto expected = item.location();
        for (std::size_t index = 0; index < from.size(); ++index) {
            const auto written = run_location(item.location(), raw_runs, from[index]);
            if (written.line != expected.line || written.column != expected.column)
                item.runs.push_back({index, written});
            expected = written;
            ++expected.column;
        }
    }
    if (block_comment) unterminated_comments.push_back(comment_location);
    return result;
}

struct Directive {
    std::string name;
    std::string operand;
};

Directive directive(std::string_view text) {
    auto body = trim(text.substr(1));
    std::size_t end = 0;
    while (end < body.size() && identifier_continue(body[end])) ++end;
    return {body.substr(0, end), trim(std::string_view(body).substr(end))};
}

std::optional<std::size_t> top_level_comma(std::string_view text) {
    unsigned parentheses = 0;
    char quote = 0;
    for (std::size_t index = 0; index < text.size(); ++index) {
        const char ch = text[index];
        if (quote) {
            if (ch == '\\' && index + 1 < text.size()) ++index;
            else if (ch == quote) quote = 0;
        } else if (ch == '\'' || ch == '"') {
            quote = ch;
        } else if (ch == '(') {
            ++parentheses;
        } else if (ch == ')' && parentheses != 0) {
            --parentheses;
        } else if (ch == ',' && parentheses == 0) {
            return index;
        }
    }
    return std::nullopt;
}

std::optional<std::string> single_string_literal(std::string_view text) {
    const auto literal = trim(text);
    if (literal.size() < 2 || literal.front() != '"') return std::nullopt;
    for (std::size_t index = 1; index < literal.size(); ++index) {
        if (literal[index] == '\\' && index + 1 < literal.size()) {
            ++index;
        } else if (literal[index] == '"') {
            if (index != literal.size() - 1) return std::nullopt;
            return decode_string_literal(literal);
        }
    }
    return std::nullopt;
}

bool valid_macro_name(std::string_view text, Preprocessor::Dialect dialect) {
    const bool dollars = dialect == Preprocessor::Dialect::LinkerScript;
    if (text.starts_with("$::")) text.remove_prefix(3);
    for (;;) {
        if (text.empty() || !(std::isalpha(static_cast<unsigned char>(text.front())) ||
                              text.front() == '_' || (dollars && text.front() == '$'))) return false;
        std::size_t end = 1;
        while (end < text.size() &&
               (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '_' ||
                (dollars && text[end] == '$'))) ++end;
        text.remove_prefix(end);
        if (text.empty()) return true;
        if (!text.starts_with("::")) return false;
        text.remove_prefix(2);
    }
}

} // namespace

std::optional<LineControl> parse_line_control(std::string_view operand, unsigned maximum) {
    const auto text = trim(operand);
    unsigned number{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    if (error != std::errc{} || number == 0 || number > maximum) return {};
    const auto filename = trim(std::string_view(end, text.data() + text.size()));
    if (filename.empty()) return LineControl{number, {}};
    if (auto name = single_string_literal(filename)) return LineControl{number, std::move(name)};
    return {};
}

std::string quote_source_filename(std::string_view name, bool in_comment) {
    std::string result = "\"";
    for (const char ch : name) {
        switch (ch) {
        case '\n': result += "\\n"; break;
        case '\r': result += "\\r"; break;
        case '\0': result += "\\000"; break;
        case '*': result += in_comment ? "\\052" : "*"; break;
        case '"': case '\\': result += '\\'; [[fallthrough]];
        default: result += ch; break;
        }
    }
    return result + '"';
}

Preprocessor::Preprocessor(SourceManager& sources, Diagnostics& diagnostics,
                           const CompilerOptions& options, Dialect dialect)
    : sources_(sources), diagnostics_(diagnostics), options_(options), dialect_(dialect) {
    install_predefined_macros();
    define_command_line_macros();
}

void Preprocessor::install_predefined_macros() {
    const auto* target = target_for_triple(options_.target);
    const auto* abi = target
        ? find_abi(*target, options_.abi, options_.target)
        : nullptr;
    const auto pointer_bytes = abi && abi->address_bits != 0
                                   ? (abi->address_bits + 7U) / 8U
                                   : 8U;
    macros_["$::language::version"].replacement = "900i64";
    macros_["$::language::version_major"].replacement = "0";
    macros_["$::language::version_minor"].replacement = "9";
    macros_["$::source::file"].replacement = "\"\"";
    macros_["$::source::line"].replacement = "0";
    // Tells a layout from source, so that a header can serve both.
    if (dialect_ == Dialect::LinkerScript) macros_["$::source::layout"].replacement = "1";
    macros_["$::target::triple"].replacement = '"' + options_.target + '"';
    macros_["$::target::abi"].replacement = '"' + options_.abi + '"';
    macros_["$::target::mangling"].replacement =
        '"' + options_.mangling + '"';
    macros_["$::target::profile"].replacement =
        '"' + options_.profile + '"';
    macros_["$::target::byte_bits"].replacement = "8";
    macros_["$::target::pointer_bytes"].replacement =
        std::to_string(pointer_bytes);
    macros_["$::target::order_little"].replacement = "1234";
    macros_["$::target::order_big"].replacement = "4321";
    macros_["$::target::byte_order"].replacement =
        target && target->data_layout.byte_order == ByteOrder::Big
            ? "4321"
            : "1234";
    ResolvedCpu physical;
    if (target) {
        if (const auto* cpu = model_registry().find_cpu(target->architecture,
                                                       options_.cpu)) {
            physical = model_registry().resolve_cpu(*target, *cpu);
        }
    }
    const auto data = std::ranges::find_if(physical.caches, [](const auto& cache) {
        return cache.kind == CacheKind::Data || cache.kind == CacheKind::Unified;
    });
    macros_["$::target::data_cache_line"].replacement =
        data == physical.caches.end() ? "0" : std::to_string(data->line);
    for (const auto* query : {"$::has_builtin", "$::has_intrinsic", "$::has_instruction",
                              "$::has_patch_value", "$::has_patch_operand",
                              "$::has_attribute", "$::has_feature", "$::has_extension",
                              "$::has_abi", "$::has_mangling",
                              "$::has_profile", "$::has_include"}) {
        macros_[query].function_like = true;
    }
}

void Preprocessor::define_command_line_macros() {
    for (const auto& [text, undefine] : options_.macro_options) {
        const auto equals = undefine ? std::string::npos : text.find('=');
        const auto name = text.substr(0, equals);
        if (!valid_macro_name(name, dialect_) || name.starts_with("$::")) {
            diagnostics_.command_error(undefine ? "-U requires a non-builtin macro name"
                                                : "-D requires a non-builtin macro name");
        } else if (undefine) {
            macros_.erase(name);
        } else {
            macros_[name].replacement = equals == std::string::npos ? "1" : text.substr(equals + 1);
        }
    }
}

std::filesystem::path Preprocessor::find_include(
    const std::filesystem::path& including, std::string_view name,
    bool quoted) const {
    if (quoted) {
        auto candidate = including.parent_path() / std::string(name);
        if (sources_.regular_file(candidate)) return candidate;
    }
    for (const auto& directory : options_.include_paths) {
        auto candidate = directory / std::string(name);
        if (sources_.regular_file(candidate)) return candidate;
    }
    for (const auto& directory : options_.system_include_paths) {
        auto candidate = directory / std::string(name);
        if (sources_.regular_file(candidate)) return candidate;
    }
    return {};
}

SourceFile* Preprocessor::load_file(const std::filesystem::path& path, std::vector<PreprocessingLine>& lines,
                                    std::optional<std::string> text) {
    std::string error;
    auto* file = text ? sources_.add(path, std::move(*text)) : sources_.load(path, error);
    if (!file) {
        diagnostics_.command_error(error);
        return nullptr;
    }
    if (!text) {
        const auto& identity = sources_.identity(path);
        already_included_.insert(identity);
        if (dependency_identities_.insert(identity).second) dependencies_.push_back(path);
    }
    auto loaded = preprocessing_lines(*file, unterminated_comments_);
    lines.insert(lines.end(), std::make_move_iterator(loaded.begin()),
                 std::make_move_iterator(loaded.end()));
    return file;
}

struct Preprocessor::MacroScope {
    enum class Header { None, Namespace, Using };
    struct Brace {
        std::size_t namespace_size{};
        std::size_t imports{};
        bool namespace_body{};
    };
    NameLookupContext lookup;
    std::vector<Brace> braces;
    std::size_t scope_imports{};
    Header header{Header::None};
    std::string header_name;
    bool needs_component{};

    // Only expanded source tokens change the lexical target. The parser
    // validates the attribute and owns its diagnostics.
    enum class Position { Source, Bracket, Attribute, Target, Arguments };
    Position position{};
    std::vector<std::string> arguments;
    struct Selection {
        std::size_t depth;
        std::vector<std::string> names;
        std::shared_ptr<CompilerOptions> resolved;
    };
    std::vector<Selection> targets;
    void consume(const Token& token);
    const CompilerOptions& query_options(const CompilerOptions& base, Diagnostics& diagnostics) {
        if (targets.empty()) return base;
        auto& current = targets.back();
        if (!current.resolved) {
            auto local = std::make_shared<CompilerOptions>(base);
            std::size_t index = 0;
            if (!diagnostics.probe([&] {
                    return function_target_options(*local, base, current.names, diagnostics, index);
                })) return base;
            current.resolved = std::move(local);
        }
        return *current.resolved;
    }
};

void Preprocessor::MacroScope::consume(const Token& token) {
    if (token.space) return;
    const auto& text = token.text;
    if (position == Position::Arguments) {
        if (text == ")") {
            targets.push_back({braces.size(), std::move(arguments), {}});
            position = Position::Attribute;
        } else if (auto name = decode_string_literal(text)) arguments.push_back(std::move(*name));
    } else if (position == Position::Target && text == "(") {
        arguments.clear();
        position = Position::Arguments;
    } else if (position == Position::Attribute) {
        if (text == "target") position = Position::Target;
        else if (text == "]") position = Position::Source;
    } else if (text == "[") {
        position = position == Position::Bracket ? Position::Attribute : Position::Bracket;
    } else position = Position::Source;
    if (text == ";" || text == "}")
        while (!targets.empty() && targets.back().depth + (text == "}") >= braces.size())
            targets.pop_back();
    std::string nested;
    if (header != Header::None) {
        if (needs_component && token.identifier && valid_macro_name(text, Dialect::Cross) &&
            !is_reserved_identifier(text)) {
            header_name += text;
            needs_component = false;
            return;
        }
        if (!needs_component && text == "::") {
            header_name += text;
            needs_component = true;
            return;
        }
        if (!needs_component && header == Header::Namespace && text == "{")
            nested = std::move(header_name);
        if (!needs_component && header == Header::Using && text == ";") {
            lookup.imports.insert(lookup.imports.begin() + static_cast<std::ptrdiff_t>(scope_imports),
                                  std::move(header_name));
            ++scope_imports;
        }
        header = Header::None;
        header_name.clear();
    }
    if (text == "{") {
        braces.push_back({lookup.name_space.size(), scope_imports, !nested.empty()});
        scope_imports = 0;
        if (!nested.empty()) {
            if (!lookup.name_space.empty()) lookup.name_space += "::";
            lookup.name_space += nested;
        }
    } else if (text == "}" && !braces.empty()) {
        lookup.imports.erase(lookup.imports.begin(),
                             lookup.imports.begin() + static_cast<std::ptrdiff_t>(scope_imports));
        lookup.name_space.resize(braces.back().namespace_size);
        scope_imports = braces.back().imports;
        braces.pop_back();
    } else if (text == "using" ||
               (text == "namespace" && (braces.empty() || braces.back().namespace_body))) {
        header = text == "namespace" ? Header::Namespace : Header::Using;
        needs_component = true;
    }
}

Preprocessor::MacroTable::const_iterator Preprocessor::find_macro(
    const std::string& name, const MacroScope& scope) const {
    if (name.starts_with("::")) return macros_.find(name.substr(2));
    if ((scope.lookup.name_space.empty() && scope.lookup.imports.empty()) || name.starts_with("$::"))
        return macros_.find(name);
    NameUse use(name);
    use.context = &scope.lookup;
    for (const auto& candidate : namespace_candidates(use))
        if (const auto found = macros_.find(candidate); found != macros_.end()) return found;
    return macros_.end();
}

std::vector<Preprocessor::Token> Preprocessor::tokenize(std::string_view text) const {
    std::vector<Token> tokens;
    for (std::size_t i = 0; i < text.size();) {
        const auto begin = i;
        const bool space = std::isspace(static_cast<unsigned char>(text[i])) != 0;
        const bool identifier = identifier_start(text[i]);
        if (space) {
            while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        } else if (text[i] == '"' || text[i] == '\'') {
            const auto quote = text[i++];
            while (i < text.size()) {
                const auto ch = text[i++];
                if (ch == '\\' && i < text.size()) ++i;
                else if (ch == quote) break;
            }
        } else if (std::isdigit(static_cast<unsigned char>(text[i])) ||
                   (text[i] == '.' && i + 1 < text.size() &&
                    std::isdigit(static_cast<unsigned char>(text[i + 1])))) {
            const bool hexadecimal = text.substr(begin, 2) == "0x" || text.substr(begin, 2) == "0X";
            ++i;
            while (i < text.size()) {
                const auto ch = text[i];
                if (identifier_continue(ch) || ch == '.' || ch == '\'') ++i;
                else if ((ch == '+' || ch == '-') &&
                         (hexadecimal ? text[i - 1] == 'p' || text[i - 1] == 'P'
                                      : text[i - 1] == 'e' || text[i - 1] == 'E')) ++i;
                else break;
            }
        } else if (identifier) {
            i = name_end(text, i);
            if (dialect_ == Dialect::Cross) {
                const auto spelling = text.substr(begin, i - begin);
                const auto separator = spelling.find("::");
                if (separator != std::string_view::npos &&
                    is_reserved_identifier(spelling.substr(0, separator)))
                    i = begin + separator;
            }
        } else {
            static constexpr std::string_view punctuation[] = {
                "<<=", ">>=", "...", "##", "++", "--", "->", "&&", "||", "<=", ">=",
                "==", "!=", "<<", ">>", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "::"
            };
            ++i;
            for (const auto spelling : punctuation)
                if (text.substr(begin).starts_with(spelling)) {
                    i = begin + spelling.size();
                    break;
                }
        }
        tokens.push_back({std::string(text.substr(begin, i - begin)), space, identifier,
                          {begin, false}, {}});
    }
    return tokens;
}

std::string Preprocessor::macro_name_at(std::span<const Token> tokens, std::size_t& at) const {
    if (at >= tokens.size()) return {};
    if (dialect_ == Dialect::LinkerScript)
        return tokens[at].identifier ? tokens[at++].text : std::string{};
    const auto next = [&](std::size_t index) {
        while (index < tokens.size() && tokens[index].space) ++index;
        return index;
    };
    const bool absolute = tokens[at].text == "::";
    auto component = absolute ? next(at + 1) : at;
    if (component >= tokens.size() || !tokens[component].identifier ||
        (absolute && tokens[component].text.starts_with('$'))) return {};
    std::string name = absolute ? "::" : "";
    name += tokens[component].text;
    at = component + 1;
    for (auto separator = next(at); separator < tokens.size() && tokens[separator].text == "::" &&
         !is_reserved_identifier(name); separator = next(at)) {
        component = next(separator + 1);
        if (component >= tokens.size() || !tokens[component].identifier ||
            tokens[component].text.starts_with('$')) break;
        name += "::";
        name += tokens[component].text;
        at = component + 1;
    }
    return name;
}

std::string Preprocessor::directive_macro_name(std::string_view operand) const {
    const auto tokens = tokenize(operand);
    std::size_t at = 0;
    auto name = macro_name_at(tokens, at);
    const std::string_view spelling = name;
    const auto bare = spelling.starts_with("::") ? spelling.substr(2) : spelling;
    return at == tokens.size() && valid_macro_name(bare, dialect_) ? name : std::string{};
}

bool Preprocessor::joins_qualified_name(std::string_view line, std::string_view next) const {
    if (dialect_ != Dialect::Cross || next.empty() || next.front() == '#') return false;
    while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.remove_suffix(1);
    if (line.empty()) return false;
    if (line.ends_with("::")) return identifier_start(next.front());
    if (!next.starts_with("::") || !identifier_continue(line.back())) return false;
    const auto tokens = tokenize(line);
    return !tokens.empty() && tokens.back().identifier && !is_reserved_identifier(tokens.back().text);
}

std::vector<Preprocessor::Token> Preprocessor::substitute(
    const Macro& macro, const std::vector<std::vector<Token>>& arguments,
    MacroScope& scope, unsigned depth, std::optional<SourceLocation> condition,
    std::optional<SourceLocation> origin) const {
    std::unordered_map<std::string, std::vector<Token>> raw;
    for (std::size_t i = 0; i < macro.parameters.size(); ++i)
        raw[macro.parameters[i]] = i < arguments.size() ? arguments[i] : std::vector<Token>{};
    if (macro.variadic) {
        auto& variadic = raw["$::macro::args"];
        for (std::size_t i = macro.parameters.size(); i < arguments.size(); ++i) {
            if (i != macro.parameters.size()) variadic.push_back({",", false, false, {}, {}});
            variadic.insert(variadic.end(), arguments[i].begin(), arguments[i].end());
        }
        raw["__VA_ARGS__"] = raw["$::macro::args"];
    }
    std::unordered_map<std::string, std::vector<Token>> expanded;
    // `::` separates the components of a qualified name as it separates any
    // two tokens, so a component that names a parameter is replaced.
    std::vector<Token> replacement;
    for (auto& token : tokenize(macro.replacement)) {
        std::vector<Token> parts;
        if (token.identifier && !token.text.starts_with("$::")) {
            std::string_view rest = token.text;
            for (;;) {
                const auto separator = rest.find("::");
                parts.push_back(token);
                parts.back().text = rest.substr(0, separator);
                if (separator == std::string_view::npos) break;
                parts.push_back(token);
                parts.back().text = "::";
                parts.back().identifier = false;
                rest.remove_prefix(separator + 2);
            }
        }
        if (parts.size() > 1 && std::ranges::any_of(parts, [&](const Token& part) {
                return part.identifier && raw.contains(part.text);
            }))
            replacement.insert(replacement.end(), parts.begin(), parts.end());
        else replacement.push_back(std::move(token));
    }
    const auto next = [&](std::size_t i) {
        while (i < replacement.size() && replacement[i].space) ++i;
        return i;
    };
    std::vector<Token> output;
    for (std::size_t i = 0; i < replacement.size(); ++i) {
        const auto& token = replacement[i];
        if (token.text == "#") {
            const auto parameter = next(i + 1);
            if (parameter < replacement.size() && raw.contains(replacement[parameter].text)) {
                std::string spelling = "\"";
                bool space = false;
                for (const auto& part : raw.at(replacement[parameter].text)) {
                    if (part.space) { space = spelling.size() > 1; continue; }
                    if (space) spelling += ' ';
                    space = false;
                    for (const char ch : part.text) {
                        if (ch == '\\' || ch == '"') spelling += '\\';
                        spelling += ch;
                    }
                }
                spelling += '"';
                output.push_back({std::move(spelling), false, false, {}, {}});
                i = parameter;
                continue;
            }
        }
        const auto argument = token.identifier ? raw.find(token.text) : raw.end();
        if (argument == raw.end()) {
            output.push_back(token);
            output.back().paste = token.text == "##";
            continue;
        }
        auto before = i;
        while (before && replacement[before - 1].space) --before;
        const auto after = next(i + 1);
        const bool paste = (before && replacement[before - 1].text == "##") ||
                           (after < replacement.size() && replacement[after].text == "##");
        const auto* value = &argument->second;
        if (!paste) {
            auto [cached, inserted] = expanded.try_emplace(token.text);
            if (inserted)
                cached->second = expand_tokens(*value, scope, depth + 1, condition, origin);
            value = &cached->second;
        }
        if (paste && value->empty()) output.push_back({{}, false, false, {}, {}});
        else output.insert(output.end(), value->begin(), value->end());
    }
    // Empty operands are placemarkers; a paste joins only the boundary tokens.
    for (std::size_t i = 0; i < output.size();) {
        if (!output[i].paste) { ++i; continue; }
        auto left = i;
        while (left && output[left - 1].space) --left;
        auto right = i + 1;
        while (right < output.size() && output[right].space) ++right;
        if (!left || right == output.size()) {
            if (origin) diagnostics_.error(*origin, "## requires two operands");
            output.erase(output.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        --left;
        Token pasted = output[left];
        std::vector<Token> joined;
        if (pasted.text.empty()) pasted = output[right];
        else if (!output[right].text.empty()) {
            const auto spelling = pasted.text + output[right].text;
            joined = tokenize(spelling);
            // Identifiers and `::` in turn are part of a qualified name, as
            // `dbg::hook::` and `fn` form `dbg::hook::fn`.
            bool qualified = joined.size() > 1;
            for (std::size_t at = 0; qualified && at < joined.size(); ++at) {
                const bool separator = joined[at].text == "::";
                qualified = (separator || joined[at].identifier) &&
                            (at == 0 || separator != (joined[at - 1].text == "::"));
            }
            if (joined.size() != 1 && !qualified) {
                if (origin) diagnostics_.error(*origin, "## does not form one preprocessing token");
            }
            pasted.text = spelling;
            pasted.identifier = !joined.empty() && joined.front().identifier;
            std::erase_if(pasted.hidden, [&](const auto& name) {
                return std::find(output[right].hidden.begin(), output[right].hidden.end(), name) ==
                       output[right].hidden.end();
            });
            if (!qualified) joined.clear();
        }
        std::vector<Token> parts;
        for (auto& part : joined) {
            parts.push_back(pasted);
            parts.back().text = std::move(part.text);
            parts.back().identifier = part.identifier;
        }
        if (parts.empty()) parts.push_back(std::move(pasted));
        output.erase(output.begin() + static_cast<std::ptrdiff_t>(left),
                     output.begin() + static_cast<std::ptrdiff_t>(right + 1));
        output.insert(output.begin() + static_cast<std::ptrdiff_t>(left), parts.begin(), parts.end());
        i = left + parts.size();
    }
    std::erase_if(output, [](const auto& token) { return token.text.empty(); });
    return output;
}

std::string Preprocessor::evaluate_query(
    const CompilerOptions& options,
    std::string_view name, const std::vector<std::string>& arguments,
    std::optional<SourceLocation> origin) const {
    const auto normalized_argument = [&](std::size_t index) {
        auto result = trim(arguments[index]);
        if (const auto decoded = decode_string_literal(result)) result = *decoded;
        return result;
    };
    const auto* target = target_for_triple(options.target);
    const auto* abi = target
        ? find_abi(*target, options.abi, options.target)
        : nullptr;
    const auto address_bits = abi && abi->address_bits != 0
                                  ? abi->address_bits
                                  : 64U;
    // The -march CPU entry decides which instructions its features allow.
    const auto* cpu = target
        ? model_registry().find_cpu(target->architecture, options.cpu)
        : nullptr;
    std::optional<ResolvedCpu> cpu_model;
    const auto resolved_cpu = [&]() -> const ResolvedCpu& {
        if (!cpu_model) cpu_model = model_registry().resolve_cpu(*target, *cpu);
        return *cpu_model;
    };
    const auto feature_enabled = [&](std::string_view feature) {
        return baseline_registry_feature(target, feature) || resolved_target_feature(options, feature);
    };
    const auto instruction_enabled = [&](const InstructionEntry& instruction) {
        if (instruction_feature_conflict(instruction, feature_enabled)) {
            return false;
        }
        if (!cpu) return true;
        return resolved_cpu()
            .instructions[target->form_instructions[instruction_form_id(
                               *target, instruction).value].value]
            .available;
    };
    const auto scalar_bits = [address_bits](std::string_view type) {
        if (type == "bool" || type == "i8" || type == "u8") return 8u;
        if (type == "i16" || type == "u16") return 16u;
        if (type == "i32" || type == "u32" || type == "f32") return 32u;
        if (type == "i64" || type == "u64" || type == "f64") return 64u;
        if (type == "iptr" || type == "uptr" || type == "fptr") {
            return address_bits;
        }
        if (type == "i128" || type == "u128" || type == "f128") return 128u;
        if (type == "f80") return 80u;
        return 0u;
    };
    if (name == "$::has_patch_value") {
        if (arguments.size() != 1 || !target) return "0";
        const auto type = normalized_argument(0);
        const auto* materializer =
            find_patch_value_materializer(*target, type);
        return materializer && feature_enabled(materializer->feature) ? "1" : "0";
    }
    if (name == "$::has_patch_operand") {
        if (arguments.size() != 3 || !target) return "0";
        const auto instruction_name = normalized_argument(0);
        const auto operand_text = normalized_argument(1);
        const auto type = normalized_argument(2);
        std::size_t operand_index{};
        const auto parsed = std::from_chars(
            operand_text.data(), operand_text.data() + operand_text.size(),
            operand_index);
        if (parsed.ec != std::errc{} ||
            parsed.ptr != operand_text.data() + operand_text.size()) {
            return "0";
        }
        const auto bits = scalar_bits(type);
        if (bits == 0) return "0";
        for (const auto* instruction :
             find_instruction_forms(*target, instruction_name)) {
            if (!instruction_enabled(*instruction) ||
                operand_index >= instruction->operands.size()) continue;
            const auto& operand = instruction->operands[operand_index];
            if (patch_operand_accepts_type(operand, type, bits)) return "1";
        }
        return "0";
    }
    if (arguments.size() != 1) return "0";
    if (name == "$::has_include") {
        const auto operand = trim(arguments.front());
        const bool quoted = operand.size() >= 2 && operand.front() == '"' && operand.back() == '"';
        const bool angled = operand.size() >= 2 && operand.front() == '<' && operand.back() == '>';
        if (!quoted && !angled) return "0";
        const auto written = quoted
            ? decode_string_literal(operand)
            : std::optional<std::string>(operand.substr(1, operand.size() - 2));
        if (!written || written->empty() || written->find('\0') != std::string::npos) return "0";
        const auto including = origin && origin->file
            ? origin->file->path : std::filesystem::path{};
        return find_include(including, *written, quoted).empty() ? "0" : "1";
    }
    auto argument = normalized_argument(0);
    const auto instruction_available = [&](std::string_view instruction) {
        const auto forms = find_instruction_forms(*target, instruction);
        return std::any_of(forms.begin(), forms.end(), [&](const auto* form) {
            return instruction_enabled(*form);
        });
    };
    // A core entry the target lowers through a registry instruction is
    // usable only where a form of that instruction is.
    const auto* core = find_core_expression_builtin(argument);
    // The preprocessor asks about native compilation. A software
    // square root does not require its target instruction.
    const auto software_root = [&] {
        if (argument != "$::sqrt" || !target->software_float_expansion) return false;
        const auto subtarget = resolve_subtarget(*target, options, diagnostics_);
        return subtarget && target->software_float_expansion(*subtarget, true) ==
                                SoftwareFloatExpansion::Binary32_64_128;
    };
    const bool core_usable = core && (!target ||
        std::none_of(target->intrinsic_forms.begin(), target->intrinsic_forms.end(),
            [&](const IntrinsicFormEntry& required) {
                return required.intrinsic == argument &&
                    !instruction_available(required.instruction) && !software_root();
            }));
    if (name == "$::has_intrinsic") {
        return core_usable && core->kind == CoreBuiltinKind::Intrinsic ? "1" : "0";
    }
    if (name == "$::has_instruction") {
        return target && instruction_available(argument) ? "1" : "0";
    }
    if (name == "$::has_builtin") {
        return core_usable || (target && instruction_available(argument)) ? "1" : "0";
    }
    if (name == "$::has_attribute") {
        return is_known_attribute(argument) ? "1" : "0";
    }
    if (name == "$::has_feature") {
        constexpr std::string_view prefix = "$::feature::";
        if (!argument.starts_with(prefix)) return "0";
        const auto feature = std::string_view(argument).substr(prefix.size());
        const auto features = language_features(options);
        return std::find(features.begin(), features.end(), feature) != features.end() ||
                       feature_enabled(feature)
                   ? "1" : "0";
    }
    if (name == "$::has_abi") {
        return target && find_abi(*target, argument, options.target) ? "1" : "0";
    }
    if (name == "$::has_mangling") {
        return model_registry().find_mangling(argument) ? "1" : "0";
    }
    if (name == "$::has_profile") {
        return model_registry().find_profile(argument) ? "1" : "0";
    }
    return "0";
}

std::vector<Preprocessor::Token> Preprocessor::expand_tokens(
    std::vector<Token> tokens, MacroScope& scope, unsigned depth,
    std::optional<SourceLocation> condition, std::optional<SourceLocation> origin,
    std::optional<OpenInvocation>* open_invocation) const {
    if (depth > 100) return tokens;
    const auto next = [&](std::size_t i) {
        while (i < tokens.size() && tokens[i].space) ++i;
        return i;
    };
    // Argument prescan and directive operands share lookup but cannot
    // introduce source scopes of their own.
    const auto advance = [&](std::size_t& i) {
        if (open_invocation && dialect_ == Dialect::Cross) scope.consume(tokens[i]);
        ++i;
    };
    for (std::size_t i = 0; i < tokens.size();) {
        const auto& token = tokens[i];
        if (!token.identifier && token.text != "::") { advance(i); continue; }
        const bool defined = condition && token.text == "defined";
        auto end = defined ? i + 1 : i;
        const auto name = defined ? token.text : macro_name_at(tokens, end);
        if (name.empty()) { advance(i); continue; }
        std::vector<Token> replacement;
        std::vector<std::string> hidden = token.hidden;
        if (defined) {
            auto operand = next(end);
            const bool parenthesized = operand < tokens.size() && tokens[operand].text == "(";
            if (parenthesized) operand = next(operand + 1);
            end = operand;
            const auto tested = macro_name_at(tokens, end);
            const std::string_view spelling = tested;
            const auto bare = spelling.starts_with("::") ? spelling.substr(2) : spelling;
            end = next(end);
            if (!valid_macro_name(bare, dialect_) ||
                (parenthesized && (end == tokens.size() || tokens[end].text != ")"))) {
                diagnostics_.error(*condition, "defined requires a macro name, optionally parenthesized");
                return tokenize("0");
            }
            if (parenthesized) ++end;
            replacement = tokenize(find_macro(tested, scope) != macros_.end() ? "1 " : "0 ");
        } else if (origin && origin->valid() && name == "$::source::file") {
            const auto* file = token.presumed_file ? token.presumed_file : presumed_location(*origin).file;
            replacement = tokenize(quote_source_filename(mapped_source_path(options_, *file)));
        } else if (origin && origin->valid() && name == "$::source::line") {
            const auto line = token.presumed_line ? token.presumed_line : presumed_location(*origin).line;
            replacement = tokenize(std::to_string(line));
        } else {
            const auto found = find_macro(name, scope);
            if (found == macros_.end() ||
                std::find(hidden.begin(), hidden.end(), found->first) != hidden.end()) {
                while (i < end) advance(i);
                continue;
            }
            const auto& macro = found->second;
            if (!macro.function_like) replacement = tokenize(macro.replacement);
            else {
                auto open = next(end);
                if (open == tokens.size() || tokens[open].text != "(") {
                    if (open_invocation && open == tokens.size())
                        *open_invocation = OpenInvocation{name, false};
                    while (i < end) advance(i);
                    continue;
                }
                std::vector<std::vector<Token>> arguments(1);
                unsigned nesting = 1;
                for (end = open + 1; end < tokens.size(); ++end) {
                    const auto& part = tokens[end];
                    if (part.text == "(") ++nesting;
                    else if (part.text == ")" && --nesting == 0) break;
                    if (part.text == "," && nesting == 1) arguments.emplace_back();
                    else arguments.back().push_back(part);
                }
                if (end == tokens.size()) {
                    if (open_invocation) *open_invocation = OpenInvocation{name, true};
                    break;
                }
                for (std::size_t index = 0; index < arguments.size(); ++index) {
                    auto& argument = arguments[index];
                    while (!argument.empty() && argument.back().space) argument.pop_back();
                    const auto first = std::find_if(argument.begin(), argument.end(),
                                                   [](const auto& part) { return !part.space; });
                    // A variadic argument after the first keeps the space
                    // that followed its comma, which stringification shows.
                    const bool spaced = macro.variadic && index > macro.parameters.size() &&
                                        first != argument.begin();
                    argument.erase(argument.begin(), spaced ? first - 1 : first);
                }
                // Only names suppressed at both ends of an invocation remain
                // suppressed after substitution. Argument pre-expansion adds no
                // suppression for the macro being invoked.
                std::erase_if(hidden, [&](const auto& item) {
                    return std::find(tokens[end].hidden.begin(), tokens[end].hidden.end(), item) ==
                           tokens[end].hidden.end();
                });
                ++end;
                if (name.starts_with("$::has_")) {
                    std::vector<std::string> spellings;
                    for (auto& argument : arguments) {
                        std::string spelling;
                        for (const auto& part : expand_tokens(std::move(argument), scope, depth + 1, condition, origin))
                            spelling += part.text;
                        spellings.push_back(std::move(spelling));
                    }
                    replacement = tokenize(evaluate_query(scope.query_options(options_, diagnostics_), name, spellings, origin));
                } else replacement = substitute(macro, arguments, scope, depth + 1, condition, origin);
            }
            hidden.push_back(found->first);
        }
        for (auto& part : replacement) {
            part.origin = {token.origin.input, true};
            part.presumed_line = token.presumed_line;
            part.presumed_file = token.presumed_file;
            for (const auto& item : hidden)
                if (std::find(part.hidden.begin(), part.hidden.end(), item) == part.hidden.end())
                    part.hidden.push_back(item);
        }
        tokens.erase(tokens.begin() + static_cast<std::ptrdiff_t>(i),
                     tokens.begin() + static_cast<std::ptrdiff_t>(end));
        tokens.insert(tokens.begin() + static_cast<std::ptrdiff_t>(i),
                      std::make_move_iterator(replacement.begin()),
                      std::make_move_iterator(replacement.end()));
    }
    return tokens;
}

std::string Preprocessor::expand_text(std::string_view text,
                                      MacroScope& scope,
                                      std::optional<SourceLocation> condition,
                                      std::optional<SourceLocation> origin,
                                      std::optional<OpenInvocation>* open_invocation,
                                      std::vector<ExpandedOrigin>* origins,
                                      std::span<const TextRun> runs, std::size_t text_offset) const {
    auto input = tokenize(text);
    if (origin && !runs.empty()) {
        for (auto& token : input) {
            if (!token.identifier && token.text != "::") continue;
            const auto presumed = presumed_location(
                run_location(*origin, runs, text_offset + token.origin.input));
            token.presumed_line = presumed.line;
            token.presumed_file = presumed.file;
        }
    }
    const auto tokens = expand_tokens(std::move(input), scope, 0, condition, origin, open_invocation);
    std::string output;
    output.reserve(text.size());
    if (origins) origins->reserve(text.size());
    const Token* previous{};
    for (const auto& token : tokens) {
        // Only new neighbors need another lexical check. A comment
        // opener must stay separated even when both tokens were written.
        if (previous && !previous->space && !token.space &&
            ((previous->text == "/" && (token.text == "*" || token.text == "/")) ||
             ((previous->origin.expansion || token.origin.expansion ||
               previous->origin.input + previous->text.size() != token.origin.input) &&
              tokenize(previous->text + token.text).size() != 2))) {
            output += ' ';
            if (origins) origins->push_back(token.origin);
        }
        output += token.text;
        if (origins)
            for (std::size_t at = 0; at < token.text.size(); ++at)
                origins->push_back({token.origin.input + (token.origin.expansion ? 0 : at),
                                    token.origin.expansion});
        previous = &token;
    }
    return output;
}

void Preprocessor::record_columns(const std::vector<ExpandedOrigin>& origins,
                                  SourceLocation location,
                                  const std::vector<TextRun>& runs) {
    const auto line = static_cast<unsigned>(output_line_locations_.size());
    const auto first = output_column_origins_.size();
    SourceLocation previous;
    bool previous_expansion = false;
    for (std::size_t at = 0; at < origins.size(); ++at) {
        const auto written = run_location(location, runs, origins[at].input);
        const bool expansion = origins[at].expansion;
        if (at == 0 || expansion != previous_expansion || written.file != previous.file ||
            written.line != previous.line ||
            written.column != previous.column + (expansion ? 0U : 1U))
            output_column_origins_.push_back(
                {line, static_cast<unsigned>(at + 1), written, expansion});
        previous = written;
        previous_expansion = expansion;
    }
    // Columns that all follow the line's origin need no entry.
    if (output_column_origins_.size() == first + 1) {
        const auto& only = output_column_origins_.back();
        if (!only.expansion && only.origin.file == location.file &&
            only.origin.line == location.line && only.origin.column == location.column)
            output_column_origins_.pop_back();
    }
}

std::string Preprocessor::expand_macros(std::vector<PreprocessingLine> lines) {
    std::ostringstream output;
    MacroScope scope;
    // One past the last line of each file an active #include inserted.
    std::vector<std::size_t> included_ends;
    struct ConditionalGroup {
        SourceLocation location;
        bool parent_active{};
        bool branch_taken{};
        bool active{};
        bool else_seen{};
    };
    std::vector<ConditionalGroup> conditions;
    const auto* target = target_for_triple(options_.target);
    const auto* abi = target ? find_abi(*target, options_.abi, options_.target) : nullptr;
    const auto address_bits = abi && abi->address_bits ? abi->address_bits : 64U;
    std::size_t line_number = 0;
    while (line_number < lines.size()) {
        while (!included_ends.empty() && line_number >= included_ends.back())
            included_ends.pop_back();
        auto item = std::move(lines[line_number++]);
        auto& line = item.text;
        const auto stripped = trim(line);
        const auto location = item.location();
        const bool active = conditions.empty() || conditions.back().active;
        if (!stripped.starts_with('#')) {
            if (active) {
                // An invocation's arguments may span lines; it ends at the
                // matching parenthesis. Its expansion takes the first line.
                auto& runs = item.runs;
                bool joined_qualified_name = false;
                for (;;) {
                    auto next_scope = scope;
                    std::optional<OpenInvocation> open;
                    std::vector<ExpandedOrigin> origins;
                    const auto presumed_runs = joined_qualified_name || !item.file->line_directives.empty()
                        ? std::span<const TextRun>(runs) : std::span<const TextRun>{};
                    const auto next = line_number < lines.size()
                        ? trim(lines[line_number].text) : std::string{};
                    auto name_line = line_number;
                    if (!stripped.empty() && next.empty())
                        while (name_line < lines.size() && trim(lines[name_line].text).empty())
                            ++name_line;
                    const bool join_name = name_line < lines.size() &&
                        joins_qualified_name(line, name_line == line_number ? next : trim(lines[name_line].text));
                    auto expanded = join_name ? std::string{} :
                        expand_text(line, next_scope, {}, location, &open, &origins, presumed_runs);
                    if (join_name || (open && line_number < lines.size() && !next.starts_with('#') &&
                        (open->arguments || next.starts_with('(')))) {
                        joined_qualified_name |= join_name;
                        const auto last_line = join_name ? name_line : line_number;
                        do {
                            const auto& continuation = lines[line_number++];
                            const auto joined = continuation.location();
                            runs.push_back({line.size(), joined});
                            line += ' ';
                            runs.push_back({line.size(), joined});
                            for (auto run : continuation.runs) {
                                run.index += line.size();
                                runs.push_back(run);
                            }
                            line += continuation.text;
                        } while (line_number <= last_line);
                        continue;
                    }
                    if (open && open->arguments)
                        diagnostics_.error(location, "unterminated argument list invoking macro '" +
                                                         open->name + "'");
                    scope = std::move(next_scope);
                    output << expanded << '\n';
                    output_line_locations_.push_back(location);
                    record_columns(origins, location, runs);
                    break;
                }
            }
            continue;
        }
        const auto command = directive(stripped);
        const auto expand_operand = [&](bool condition) {
            const auto runs = command.name == "line" || !item.file->line_directives.empty()
                ? std::span<const TextRun>(item.runs) : std::span<const TextRun>{};
            return expand_text(command.operand, scope, condition ? std::optional(location) : std::nullopt,
                               location, nullptr, nullptr, runs, line.rfind(command.operand));
        };
        const auto evaluate = [&] {
            const auto errors = diagnostics_.errors();
            const auto expanded = expand_operand(true);
            return diagnostics_.errors() == errors &&
                evaluate_preprocessing_condition(expanded, location, diagnostics_, address_bits);
        };
        if (command.name == "if" || command.name == "ifdef" || command.name == "ifndef") {
            bool selected = false;
            if (active) {
                if (command.name == "if") selected = evaluate();
                else if (const auto name = directive_macro_name(command.operand); !name.empty()) {
                    selected = find_macro(name, scope) != macros_.end();
                    if (command.name == "ifndef") selected = !selected;
                } else {
                    diagnostics_.error(location, "#" + command.name + " requires exactly one macro name");
                }
            }
            conditions.push_back({location, active, selected, active && selected, false});
            continue;
        }
        if (command.name == "elif" || command.name == "else" || command.name == "endif") {
            if (conditions.empty()) {
                diagnostics_.error(location, "unmatched #" + command.name);
                continue;
            }
            auto& group = conditions.back();
            if (command.name != "elif" && !command.operand.empty())
                diagnostics_.error(location, "unexpected tokens after #" + command.name);
            if (command.name == "endif") {
                conditions.pop_back();
                continue;
            }
            if (group.else_seen) {
                diagnostics_.error(location, "#" + command.name + " after #else");
                group.active = false;
                continue;
            }
            if (command.name == "else") {
                group.else_seen = true;
                group.active = group.parent_active && !group.branch_taken;
            } else {
                group.active = group.parent_active && !group.branch_taken &&
                    evaluate();
            }
            group.branch_taken = group.branch_taken || group.active;
            continue;
        }
        if (!active) continue;
        if (command.name == "line") {
            auto control = parse_line_control(command.operand);
            if (!control) control = parse_line_control(expand_operand(false));
            if (!control) {
                diagnostics_.error(location, "#line requires a decimal number from 1 to 2147483647"
                                             " and an optional string literal");
            } else {
                const auto next = item.number + item.physical_lines;
                const auto* name = control->filename ? sources_.line_filename(*control->filename)
                                                     : presumed_location(location).file;
                item.file->line_directives.push_back({next, control->number, name});
            }
            continue;
        }
        if (command.name == "pragma" && command.operand == "once") {
            if (location.file) pragma_once_files_.insert(sources_.identity(location.file->path));
            continue;
        }
        if (command.name == "include") {
            auto operand = command.operand;
            const auto enclosed = [&](char open, char close) {
                return operand.size() >= 2 && operand.front() == open && operand.back() == close;
            };
            if (!enclosed('"', '"') && !enclosed('<', '>')) operand = trim(expand_operand(false));
            const bool quoted = enclosed('"', '"');
            if (!quoted && !enclosed('<', '>')) {
                diagnostics_.error(location, "include operand must be a path in quotes or angle brackets, or a macro"
                                             " that expands to one");
                continue;
            }
            operand = operand.substr(1, operand.size() - 2);
            const auto included = find_include(
                location.file ? location.file->path : std::filesystem::path{}, operand, quoted);
            if (included.empty()) {
                diagnostics_.error(location, "include file not found: " + operand);
                continue;
            }
            const auto& identity = sources_.identity(included);
            if (already_included_.contains(identity) &&
                (include_limit_reached_ || pragma_once_files_.contains(identity)))
                continue;
            if (included_ends.size() >= max_include_depth) {
                // A cycle with two includes would reach the limit again without end.
                include_limit_reached_ = true;
                diagnostics_.error(location, "#include nested more than " +
                                                 std::to_string(max_include_depth) +
                                                 " files deep: " + operand);
                continue;
            }
            std::vector<PreprocessingLine> texts;
            if (!load_file(included, texts)) continue;
            const auto at = static_cast<std::ptrdiff_t>(line_number);
            lines.insert(lines.begin() + at, std::make_move_iterator(texts.begin()),
                         std::make_move_iterator(texts.end()));
            for (auto& end : included_ends) end += texts.size();
            included_ends.push_back(line_number + texts.size());
            continue;
        }
        if (command.name == "define") {
            const auto& definition = command.operand;
            auto cursor = name_end(definition, 0);
            const auto name = definition.substr(0, cursor);
            if (!valid_macro_name(name, dialect_) || name.starts_with("$::")) {
                diagnostics_.error(location, "#define requires a non-builtin macro name");
                continue;
            }
            Macro macro;
            if (cursor < definition.size() && definition[cursor] == '(') {
                macro.function_like = true;
                const auto close = definition.find(')', cursor + 1);
                if (close == std::string::npos) {
                    diagnostics_.error(location, "unterminated macro parameter list");
                    continue;
                }
                auto parameters = std::string_view(definition).substr(cursor + 1, close - cursor - 1);
                while (!parameters.empty()) {
                    const auto comma = parameters.find(',');
                    auto parameter = trim(parameters.substr(0, comma));
                    if (parameter == "...") macro.variadic = true;
                    else if (!parameter.empty()) macro.parameters.push_back(std::move(parameter));
                    if (comma == std::string_view::npos) break;
                    parameters.remove_prefix(comma + 1);
                }
                cursor = close + 1;
            }
            macro.replacement = trim(std::string_view(definition).substr(cursor));
            macros_[scope.lookup.name_space.empty() ? name : scope.lookup.name_space + "::" + name] = std::move(macro);
            continue;
        }
        if (command.name == "undef") {
            const auto name = directive_macro_name(command.operand);
            if (name.empty() || name.starts_with("$::"))
                diagnostics_.error(location, "#undef requires a non-builtin macro name");
            else if (const auto found = find_macro(name, scope); found != macros_.end())
                macros_.erase(found);
            continue;
        }
        if (command.name == "error") {
            diagnostics_.error(location, "#error " + command.operand);
            continue;
        }
        if (command.name == "warning") {
            diagnostics_.warning(Warning::Cpp, location, "#warning " + command.operand);
            continue;
        }
        if (command.name == "require") {
            const auto errors = diagnostics_.errors();
            const auto expanded = expand_operand(true);
            if (diagnostics_.errors() != errors) continue;
            const auto separator = top_level_comma(expanded);
            const auto condition = trim(std::string_view(expanded).substr(
                0, separator.value_or(expanded.size())));
            std::optional<std::string> reason;
            if (separator) {
                reason = single_string_literal(
                    std::string_view(expanded).substr(*separator + 1));
                if (!reason) {
                    diagnostics_.error(
                        location, "#require reason must be one string literal");
                    continue;
                }
            }
            const auto expression_errors = diagnostics_.errors();
            const bool satisfied = evaluate_preprocessing_condition(
                condition, location, diagnostics_, address_bits);
            if (diagnostics_.errors() == expression_errors && !satisfied) {
                diagnostics_.error(
                    location, "#require condition is false" +
                                  (reason ? ": " + *reason : std::string{}));
            }
            continue;
        }
        diagnostics_.error(location, "unsupported preprocessing directive");
    }
    for (const auto& group : conditions)
        diagnostics_.error(group.location, "unterminated conditional directive");
    for (const auto comment : unterminated_comments_)
        diagnostics_.error(comment, "unterminated block comment");
    unterminated_comments_.clear();
    return output.str();
}

std::string Preprocessor::process(const std::filesystem::path& input, std::optional<std::string> text) {
    unterminated_comments_.clear();
    output_line_locations_.clear();
    output_column_origins_.clear();
    dependencies_.clear();
    dependency_identities_.clear();
    const auto forced = [&](const std::filesystem::path& name, std::vector<PreprocessingLine>& lines) {
        const auto path = find_include({}, name.string(), true);
        if (path.empty()) {
            diagnostics_.command_error("forced include file not found: " + name.string());
            return;
        }
        load_file(path, lines);
    };
    for (const auto& name : options_.macro_includes) {
        std::vector<PreprocessingLine> lines;
        forced(name, lines);
        expand_macros(std::move(lines));
        output_line_locations_.clear();
        output_column_origins_.clear();
    }
    std::vector<PreprocessingLine> lines;
    for (const auto& name : options_.forced_includes) forced(name, lines);
    const auto* primary = load_file(input, lines, std::move(text));
    if (diagnostics_.errors() != 0) return {};
    auto result = expand_macros(std::move(lines));
    if (primary && !primary->line_directives.empty()) {
        output_line_locations_.push_back({primary, primary->text.size(),
            static_cast<unsigned>(primary->line_starts.size()),
            static_cast<unsigned>(primary->text.size() - primary->line_starts.back() + 1)});
    }
    return result;
}

} // namespace cross
