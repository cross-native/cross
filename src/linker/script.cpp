// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/script.hpp"
#include "linker/sysroot.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <map>
#include <set>
#include <utility>

namespace cross::linker::script {

SourceLocation location_at(const SourceFile& file, std::size_t offset) {
    const auto& starts = file.line_starts;
    const auto line = std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin();
    const auto column = offset - starts[static_cast<std::size_t>(line) - 1] + 1;
    return file.logical_location({&file, offset, static_cast<unsigned>(line), static_cast<unsigned>(column)});
}

namespace {

bool decode_string(std::string& text, SourceLocation at, Diagnostics& diagnostics) {
    std::size_t out = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\') {
            text[out++] = text[i];
            continue;
        }
        switch (text[++i]) {
        case 'n': text[out++] = '\n'; break;
        case 'r': text[out++] = '\r'; break;
        case 't': text[out++] = '\t'; break;
        case '0': text[out++] = '\0'; break;
        case '"': text[out++] = '"'; break;
        case '\\': text[out++] = '\\'; break;
        default: diagnostics.error(at, "unknown escape in output string"); return false;
        }
    }
    text.resize(out);
    return true;
}

bool image_name_start(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$';
}

bool symbol_start(char c) {
    return image_name_start(c) || c == '.';
}

bool symbol_char(char c) {
    return symbol_start(c) || std::isdigit(static_cast<unsigned char>(c));
}

// Characters of file names, section names, and wildcard patterns.
bool name_char(char c) {
    if (std::isalnum(static_cast<unsigned char>(c))) return true;
    switch (c) {
    case '_': case '.': case '$': case '/': case '\\': case '~': case '*': case '?':
    case '[': case ']': case '!': case '^': case '-': case '+': case '@': case '#':
        return true;
    default:
        return false;
    }
}

struct PhdrType {
    std::string_view name;
    std::uint32_t value;
};

constexpr std::array phdr_types{
    PhdrType{"PT_NULL", 0},          PhdrType{"PT_LOAD", 1},
    PhdrType{"PT_DYNAMIC", 2},       PhdrType{"PT_INTERP", 3},
    PhdrType{"PT_NOTE", 4},          PhdrType{"PT_SHLIB", 5},
    PhdrType{"PT_GNU_PROPERTY", 0x6474e553}, PhdrType{"PT_PHDR", 6},          PhdrType{"PT_TLS", 7},
    PhdrType{"PT_GNU_EH_FRAME", 0x6474e550}, PhdrType{"PT_GNU_STACK", 0x6474e551},
    PhdrType{"PT_GNU_RELRO", 0x6474e552},
};

class Parser {
public:
    Parser(const SourceFile& file, Script& script, const std::vector<std::filesystem::path>& search,
           SourceManager& manager, Diagnostics& diagnostics, unsigned depth)
        : file_(file), text_(file.text), script_(script), search_(search), manager_(manager),
          diagnostics_(diagnostics), depth_(depth) {}

    bool run(bool in_sections) {
        // Detect a top-level image item without confusing strings, comments,
        // or GNU section and symbol names with the keyword.
        const auto saved = pos_;
        unsigned braces = 0;
        while (!at_end()) {
            if (peek() == '"') { quoted(); continue; }
            if (consume("{")) { ++braces; continue; }
            if (consume("}")) { if (braces) --braces; continue; }
            if (symbol_start(peek())) {
                const auto start = pos_;
                const auto name = symbol_name();
                if (braces == 0 && (name == "image" || name == "link" || name == "symbols" || name == "output" ||
                                    name == "format" || name == "fold" || name == "sections" || name == "exports" ||
                                    name == "fixups" || name == "relocations")) {
                    if (identifier_start(peek(), name == "format")) {
                        image_ = true;
                        if (!script_.images) script_.images = location(start);
                        break;
                    }
                }
                continue;
            }
            ++pos_;
        }
        pos_ = saved;
        if (image_) return image_commands() && !failed_;
        return commands(in_sections, false) && !failed_;
    }

    bool definition() {
        auto assignment = try_assignment();
        if (!assignment || !at_end()) {
            if (!failed_) error(0, "expected SYMBOL=EXPRESSION");
            return false;
        }
        if (script_.images) assignment->defines_symbol = true;
        script_.commands.emplace_back(std::move(*assignment));
        return !failed_;
    }

private:
    SourceLocation location(std::size_t offset) const {
        return location_at(file_, offset);
    }

    void error(std::size_t offset, std::string_view message) {
        if (failed_) return;
        failed_ = true;
        diagnostics_.error(location(offset), message);
    }

    void skip() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (std::isspace(static_cast<unsigned char>(c))) {
                ++pos_;
            } else if (c == '/' && pos_ + 1 < text_.size() && text_[pos_ + 1] == '*') {
                const auto end = text_.find("*/", pos_ + 2);
                if (end == std::string::npos) {
                    error(pos_, "unterminated comment");
                    pos_ = text_.size();
                    return;
                }
                pos_ = end + 2;
            } else if (image_ && c == '/' && pos_ + 1 < text_.size() && text_[pos_ + 1] == '/') {
                pos_ = text_.find('\n', pos_);
                if (pos_ == std::string::npos) pos_ = text_.size();
            } else {
                return;
            }
        }
    }

    bool at_end() {
        skip();
        return pos_ >= text_.size();
    }

    char peek() {
        skip();
        return pos_ < text_.size() ? text_[pos_] : '\0';
    }

    char peek_next() const { return pos_ + 1 < text_.size() ? text_[pos_ + 1] : '\0'; }

    bool consume(std::string_view token) {
        skip();
        if (text_.compare(pos_, token.size(), token) != 0) return false;
        pos_ += token.size();
        return true;
    }

    bool expect(std::string_view token) {
        if (consume(token)) return true;
        error(pos_, "expected '" + std::string(token) + "'");
        return false;
    }

    // A keyword, which must not continue as a name.
    bool keyword(std::string_view word) {
        skip();
        if (text_.compare(pos_, word.size(), word) != 0) return false;
        const auto end = pos_ + word.size();
        if (end < text_.size() && (image_ ? symbol_char(text_[end]) : name_char(text_[end]))) return false;
        pos_ = end;
        return true;
    }

    std::optional<std::string> quoted() {
        if (peek() != '"') return std::nullopt;
        const auto end = text_.find('"', pos_ + 1);
        if (end == std::string::npos) {
            error(pos_, "unterminated string");
            pos_ = text_.size();
            return std::string();
        }
        std::string result = text_.substr(pos_ + 1, end - pos_ - 1);
        pos_ = end + 1;
        return result;
    }

    // A file name, section name, or pattern; empty when none is next.
    std::string word(bool qualified = false) {
        if (auto text = quoted()) return *text;
        const auto start = pos_;
        while (pos_ < text_.size()) {
            if (qualified && text_.compare(pos_, 2, "::") == 0) pos_ += 2;
            else if (name_char(text_[pos_])) ++pos_;
            else break;
        }
        return text_.substr(start, pos_ - start);
    }

    std::string required_word(std::string_view what) {
        const auto start = pos_;
        auto result = word();
        if (result.empty()) error(start, "expected " + std::string(what));
        return result;
    }

    std::optional<SelectionName> selection_name(bool section, bool allow_optional = true) {
        skip();
        const auto at = pos_;
        SelectionName name;
        name.location = location(at);
        if (allow_optional && keyword("optional") && consume("(")) {
            auto inner = selection_name(section, false);
            if (!inner || !expect(")")) return std::nullopt;
            inner->optional = true;
            return inner;
        }
        pos_ = at;
        if (keyword("source") && consume("(")) {
            auto pattern = quoted();
            if (!pattern || pattern->empty()) {
                error(pos_, "expected a quoted source name pattern");
                return std::nullopt;
            }
            name.source = true;
            name.pattern = std::move(*pattern);
            if (!expect(")")) return std::nullopt;
        } else {
            pos_ = at;
            name.pattern = word(section);
            if (name.pattern.empty()) {
                error(at, section ? "expected a section name pattern" : "expected a symbol name");
                return std::nullopt;
            }
        }
        return name;
    }

    bool extern_names() {
        if (!expect("(")) return false;
        while (!failed_ && !consume(")")) {
            auto name = selection_name(false);
            if (!name) return false;
            if (!name->source) script_.externs.push_back(name->pattern);
            script_.extern_selectors.push_back(std::move(*name));
            consume(",");
        }
        return !failed_;
    }

    std::optional<std::string> symbol_name() {
        if (auto text = quoted()) return text;
        if (!symbol_start(peek())) return std::nullopt;
        const auto start = pos_;
        while (pos_ < text_.size() && (symbol_char(text_[pos_]) || (image_ && scope_operator()))) ++pos_;
        return text_.substr(start, pos_ - start);
    }

    // Whether `::` joins two names here; passes its first colon.
    bool scope_operator() {
        if (text_.compare(pos_, 2, "::") != 0 || pos_ + 2 >= text_.size() || !image_name_start(text_[pos_ + 2])) return false;
        ++pos_;
        return true;
    }

    std::optional<std::string> assignment_operator() {
        skip();
        static constexpr std::array operators{"<<=", ">>=", "+=", "-=", "*=", "/=", "&=", "|="};
        for (const std::string_view op : operators) {
            if (text_.compare(pos_, op.size(), op) == 0) {
                pos_ += op.size();
                return std::string(op);
            }
        }
        if (pos_ < text_.size() && text_[pos_] == '=' && peek_next() != '=') {
            ++pos_;
            return std::string("=");
        }
        return std::nullopt;
    }

    std::optional<Assignment> try_assignment() {
        const auto start = pos_;
        Assignment assignment;
        assignment.location = location(start);
        bool wrapped = false;
        if (keyword("PROVIDE_HIDDEN")) {
            assignment.provide = assignment.hidden = wrapped = true;
        } else if (keyword("PROVIDE")) {
            assignment.provide = wrapped = true;
        } else if (keyword("HIDDEN")) {
            assignment.hidden = wrapped = true;
        }
        if (wrapped && !expect("(")) return std::nullopt;
        skip();
        assignment.location = location(pos_);
        auto name = symbol_name();
        if (!name) {
            if (wrapped) error(pos_, "expected a symbol name");
            pos_ = start;
            return std::nullopt;
        }
        auto op = assignment_operator();
        if (!op) {
            if (wrapped) error(pos_, "expected '='");
            pos_ = start;
            return std::nullopt;
        }
        if (wrapped && (*op != "=" || *name == ".")) {
            error(assignment.location.offset, "PROVIDE and HIDDEN take a plain symbol assignment");
            return std::nullopt;
        }
        assignment.symbol = std::move(*name);
        assignment.op = std::move(*op);
        assignment.value = expression();
        if (!assignment.value) return std::nullopt;
        if (wrapped && !expect(")")) return std::nullopt;
        return assignment;
    }

    bool end_statement() {
        if (consume(";") || consume(",")) return true;
        error(pos_, "expected ';'");
        return false;
    }

    std::optional<Assert> assertion(std::size_t start) {
        Assert result;
        result.location = location(start);
        if (!expect("(")) return std::nullopt;
        result.condition = expression();
        if (!result.condition || !expect(",")) return std::nullopt;
        auto message = quoted();
        if (!message) {
            if (image_) {
                error(pos_, "expected a quoted assertion message");
                return std::nullopt;
            }
            result.message = required_word("an assertion message");
        } else {
            result.message = std::move(*message);
            while (auto more = quoted()) result.message += *more;
        }
        if (!expect(")")) return std::nullopt;
        if (image_) {
            if (!expect(";")) return std::nullopt;
        } else consume(";");
        return result;
    }

    // The script an INCLUDE names: the current directory, the -L and
    // SEARCH_DIR directories, then the including script's directory.
    const SourceFile* included_file(std::size_t start) {
        skip();
        const auto name = required_word("a file name");
        if (failed_) return nullptr;
        if (depth_ >= 16) {
            error(start, "INCLUDE nests too deeply");
            return nullptr;
        }
        std::vector<std::filesystem::path> candidates{name};
        for (const auto& directory : search_) candidates.push_back(directory / name);
        for (const auto& directory : script_.search_directories) candidates.push_back(directory / name);
        candidates.push_back(file_.path.parent_path() / name);
        for (const auto& candidate : candidates) {
            std::error_code code;
            if (script_.generated) {
                std::error_code other;
                const auto path = std::filesystem::weakly_canonical(candidate, code);
                if (!code && path == std::filesystem::weakly_canonical(*script_.generated, other) && !other) {
                    return manager_.add(candidate, "");
                }
            }
            if (!std::filesystem::is_regular_file(candidate, code)) continue;
            std::string message;
            const auto* source = manager_.load(candidate, message);
            if (!source) error(start, message);
            return source;
        }
        error(start, "cannot find included script '" + name + "'");
        return nullptr;
    }

    template<class Commands>
    bool include(Commands commands) {
        const auto start = pos_;
        const auto* source = included_file(start);
        if (!source) return false;
        Parser nested(*source, script_, search_, manager_, diagnostics_, depth_ + 1);
        nested.image_ = image_;
        if (!commands(nested) || nested.failed_) {
            failed_ = true;
            return false;
        }
        return true;
    }

    bool commands(bool in_sections, bool included) {
        while (!failed_) {
            if (at_end()) {
                if (in_sections && !included) {
                    error(pos_, "expected '}'");
                    return false;
                }
                return true;
            }
            if (in_sections && !included && consume("}")) return true;
            if (consume(";")) continue;
            const auto start = pos_;
            if (keyword("ENTRY")) {
                if (!expect("(")) return false;
                script_.entry = required_word("a symbol name");
                if (!expect(")")) return false;
                consume(";");
                continue;
            }
            if (keyword("ASSERT")) {
                auto result = assertion(start);
                if (!result) return false;
                script_.commands.emplace_back(std::move(*result));
                continue;
            }
            if (keyword("INCLUDE")) {
                if (!include([&](Parser& part) {
                    if (in_sections) return part.commands(true, true);
                    const bool ok = part.run(false);
                    image_ = part.image_;
                    return ok;
                })) return false;
                if (image_) return image_commands();
                continue;
            }
            if (!in_sections) {
                if (keyword("SECTIONS")) {
                    if (!expect("{")) return false;
                    script_.has_sections = true;
                    if (!commands(true, false)) return false;
                    continue;
                }
                if (keyword("OUTPUT")) {
                    if (!expect("(")) return false;
                    auto name = required_word("an output file name");
                    if (!expect(")")) return false;
                    if (!script_.output) script_.output = std::move(name);
                    continue;
                }
                const bool startup = keyword("STARTUP");
                if (startup || keyword("TARGET")) {
                    if (startup && script_.has_startup) {
                        error(start, "multiple STARTUP files");
                        return false;
                    }
                    if (!expect("(")) return false;
                    ScriptInput input;
                    input.kind = startup ? ScriptInput::Kind::Startup : ScriptInput::Kind::Format;
                    input.location = location(pos_);
                    input.directory = file_.path.parent_path();
                    input.name = required_word(startup ? "a file name" : "an input format");
                    if (!expect(")")) return false;
                    script_.inputs.push_back(std::move(input));
                    script_.has_startup |= startup;
                    continue;
                }
                if (keyword("OUTPUT_ARCH")) {
                    if (!expect("(")) return false;
                    required_word("an architecture");
                    if (!expect(")")) return false;
                    continue;
                }
                if (keyword("OUTPUT_FORMAT")) {
                    if (!expect("(")) return false;
                    do {
                        script_.output_formats.push_back(required_word("an output format"));
                    } while (!failed_ && consume(","));
                    if (!expect(")")) return false;
                    continue;
                }
                if (keyword("SEARCH_DIR")) {
                    if (!expect("(")) return false;
                    const bool rooted = consume("=");
                    auto directory = required_word("a directory");
                    if (rooted) directory.insert(directory.begin(), '=');
                    script_.search_directories.push_back(search_directory(script_.sysroot, directory));
                    if (!expect(")")) return false;
                    continue;
                }
                if (keyword("EXTERN")) {
                    if (!extern_names()) return false;
                    continue;
                }
                if (keyword("PHDRS")) {
                    if (!phdrs()) return false;
                    continue;
                }
                if (keyword("MEMORY")) {
                    if (!memory()) return false;
                    continue;
                }
                if (keyword("INPUT") || keyword("GROUP")) {
                    if (!input_list()) return false;
                    continue;
                }
                if (keyword("REGION_ALIAS")) {
                    if (!region_alias(start)) return false;
                    continue;
                }
                if (keyword("INSERT")) {
                    Insert insert;
                    insert.location = location(start);
                    if (keyword("AFTER")) {
                        insert.before = false;
                    } else if (keyword("BEFORE")) {
                        insert.before = true;
                    } else {
                        error(pos_, "expected AFTER or BEFORE");
                        return false;
                    }
                    skip();
                    insert.section = required_word("an output section name");
                    if (failed_) return false;
                    script_.commands.emplace_back(std::move(insert));
                    script_.has_insert = true;
                    continue;
                }
                const bool to = keyword("NOCROSSREFS_TO");
                if (to || keyword("NOCROSSREFS")) {
                    CrossReferences references;
                    references.to = to;
                    references.location = location(start);
                    if (!expect("(") || !names(references.sections)) return false;
                    if (references.sections.size() < (to ? 2U : 1U)) {
                        error(start, to ? "NOCROSSREFS_TO needs two or more sections"
                                        : "NOCROSSREFS needs a section");
                        return false;
                    }
                    script_.cross_references.push_back(std::move(references));
                    continue;
                }
            }
            if (auto assignment = try_assignment()) {
                if (!end_statement()) return false;
                script_.commands.emplace_back(std::move(*assignment));
                continue;
            }
            if (failed_) return false;
            if (in_sections) {
                if (!output_section()) return false;
                continue;
            }
            const auto name = word();
            error(start, name.empty() ? std::string("unexpected character in linker script")
                                      : "unsupported linker script command '" + name + "'");
            return false;
        }
        return false;
    }

    // Whether `(TYPE)` follows: a parenthesized section type, or `()`.
    bool type_follows() {
        if (peek() != '(') return false;
        const auto save = pos_;
        ++pos_;
        skip();
        bool result = peek() == ')';
        if (!result) {
            const auto type = word();
            skip();
            result = (type == "NOLOAD" || type == "COPY" || type == "INFO" || type == "OVERLAY" ||
                      type == "DSECT" || type == "READONLY" || type == "TYPE") &&
                     (peek() == ')' || (type == "READONLY" && peek() == '(') ||
                      (type == "TYPE" && peek() == '='));
        }
        pos_ = save;
        return result;
    }

    bool section_type(OutputSection& section) {
        consume("(");
        if (consume(")")) return true;
        skip();
        const auto start = pos_;
        const auto type = word();
        if (type == "NOLOAD") {
            section.kind = OutputSection::Kind::NoLoad;
        } else if (type == "DSECT" || type == "COPY" || type == "INFO" || type == "OVERLAY") {
            section.kind = OutputSection::Kind::NoAlloc;
        } else if (type == "READONLY") {
            section.readonly = true;
            if (consume("(")) {
                skip();
                if (!keyword("TYPE") || !type_value(section) || !expect(")")) {
                    if (!failed_) error(pos_, "expected TYPE = ...");
                    return false;
                }
            }
        } else if (type == "TYPE") {
            if (!type_value(section)) return false;
        } else {
            error(start, "unsupported output section type '" + type + "'");
            return false;
        }
        return expect(")");
    }

    // `= TYPE` after the TYPE keyword: an ELF section type name or number.
    bool type_value(OutputSection& section) {
        if (!expect("=")) return false;
        section.type = expression();
        return section.type != nullptr;
    }

    // The attributes between ':' and '{': AT, ALIGN, ALIGN_WITH_INPUT,
    // SUBALIGN, and ONLY_IF_RO or ONLY_IF_RW.
    bool section_attributes(OutputSection& section) {
        while (true) {
            skip();
            if (keyword("AT")) {
                if (!expect("(")) return false;
                section.load_address = expression();
                if (!section.load_address || !expect(")")) return false;
            } else if (keyword("ALIGN_WITH_INPUT")) {
                section.align_with_input = true;
            } else if (keyword("ALIGN")) {
                if (!expect("(")) return false;
                section.alignment = expression();
                if (!section.alignment || !expect(")")) return false;
            } else if (keyword("SUBALIGN")) {
                if (!expect("(")) return false;
                section.subalign = expression();
                if (!section.subalign || !expect(")")) return false;
            } else if (keyword("ONLY_IF_RO")) {
                section.constraint = OutputSection::Constraint::ReadOnly;
            } else if (keyword("ONLY_IF_RW")) {
                section.constraint = OutputSection::Constraint::ReadWrite;
            } else if (keyword("SPECIAL")) {
                // These ELF emulations have no target-specific filter.
            } else {
                return true;
            }
        }
    }

    // `:PHDR` names and `=FILL` after a section's closing brace.
    bool phdrs_and_fill(std::vector<std::string>& phdrs, std::optional<Fill>& fill) {
        while (true) {
            if (peek() == ':') {
                ++pos_;
                skip();
                phdrs.push_back(required_word("a program header name"));
            } else if (peek() == '=' && peek_next() != '=') {
                ++pos_;
                skip();
                Fill value;
                value.location = location(pos_);
                value.value = expression();
                if (!value.value) return false;
                fill = std::move(value);
            } else {
                return true;
            }
            if (failed_) return false;
        }
    }

    // `>REGION` and `AT>REGION`.
    bool regions(std::string& region, std::string& load_region) {
        while (true) {
            if (consume(">")) {
                region = required_word("a memory region");
            } else if (keyword("AT")) {
                if (!expect(">")) return false;
                load_region = required_word("a memory region");
            } else {
                return true;
            }
            if (failed_) return false;
        }
    }

    bool output_section() {
        OutputSection section;
        section.location = location(pos_);
        const auto start = pos_;
        if (keyword("OVERLAY")) return overlay(start);
        section.name = required_word("an output section name");
        if (failed_) return false;
        if (peek() == '{') {
            error(pos_, "expected ':'");
            return false;
        }
        if (peek() != ':') {
            if (type_follows()) {
                if (!section_type(section)) return false;
            } else {
                section.address = expression();
                if (!section.address) return false;
                if (type_follows() && !section_type(section)) return false;
            }
        }
        if (!expect(":") || !section_attributes(section)) return false;
        if (!expect("{") || !section_items(section.items)) return false;
        while (true) {
            const auto before = pos_;
            if (!regions(section.region, section.load_region)) return false;
            if (!phdrs_and_fill(section.phdrs, section.fill)) return false;
            if (pos_ == before) break;
        }
        if (section.load_address && !section.load_region.empty()) {
            error(start, "section has both a load address and a load region");
            return false;
        }
        consume(",");
        script_.commands.emplace_back(std::move(section));
        return true;
    }

    ExpressionPtr section_function(std::string function, const std::string& section,
                                   const SourceLocation& where) {
        auto result = std::make_unique<Expression>();
        result->kind = Expression::Kind::Function;
        result->name = std::move(function);
        result->location = where;
        auto argument = std::make_unique<Expression>();
        argument->kind = Expression::Kind::Symbol;
        argument->name = section;
        argument->location = where;
        result->operands.push_back(std::move(argument));
        return result;
    }

    // OVERLAY becomes ordinary output sections, as in GNU ld: the first
    // at the overlay's address and the others at the first one's, each
    // loaded after the previous one, with __load_start_NAME and
    // __load_stop_NAME, and the location counter past the largest.
    bool overlay(std::size_t start) {
        const auto where = location(start);
        ExpressionPtr address;
        if (peek() != ':') {
            address = expression();
            if (!address) return false;
        }
        if (!expect(":")) return false;
        const bool nocrossrefs = keyword("NOCROSSREFS");
        ExpressionPtr load_address;
        ExpressionPtr subalign;
        while (true) {
            if (keyword("AT")) {
                if (!expect("(")) return false;
                load_address = expression();
                if (!load_address || !expect(")")) return false;
            } else if (keyword("SUBALIGN")) {
                if (!expect("(")) return false;
                subalign = expression();
                if (!subalign || !expect(")")) return false;
            } else {
                break;
            }
        }
        if (!expect("{")) return false;
        std::vector<OutputSection> sections;
        while (!failed_ && !consume("}")) {
            if (at_end()) {
                error(pos_, "expected '}'");
                return false;
            }
            OutputSection section;
            section.location = location(pos_);
            section.name = required_word("an overlay section name");
            if (failed_ || !expect("{") || !section_items(section.items)) return false;
            if (!phdrs_and_fill(section.phdrs, section.fill)) return false;
            consume(",");
            sections.push_back(std::move(section));
        }
        if (failed_) return false;
        std::string region;
        std::string load_region;
        std::vector<std::string> phdrs;
        std::optional<Fill> fill;
        while (true) {
            const auto before = pos_;
            if (!regions(region, load_region) || !phdrs_and_fill(phdrs, fill)) return false;
            if (pos_ == before) break;
        }
        consume(",");
        if (load_address && !load_region.empty()) {
            error(start, "section has both a load address and a load region");
            return false;
        }
        if (sections.empty()) return true;
        // Without a run-time region, the load region is also the run-time one.
        if (region.empty()) region = load_region;
        const std::string first = sections.front().name;
        ExpressionPtr largest;
        CrossReferences references;
        references.location = where;
        for (std::size_t index = 0; index < sections.size(); ++index) {
            auto& section = sections[index];
            auto size = section_function("SIZEOF", section.name, section.location);
            if (!largest) {
                largest = std::move(size);
            } else {
                auto both = std::make_unique<Expression>();
                both->kind = Expression::Kind::Function;
                both->name = "MAX";
                both->location = section.location;
                both->operands.push_back(std::move(largest));
                both->operands.push_back(std::move(size));
                largest = std::move(both);
            }
            references.sections.push_back(section.name);
        }
        for (std::size_t index = 0; index < sections.size(); ++index) {
            auto& section = sections[index];
            const auto here = section.location;
            if (index == 0) {
                section.overlay = OutputSection::Overlay::First;
                section.address = std::move(address);
                section.load_address = std::move(load_address);
            } else {
                section.overlay = OutputSection::Overlay::Later;
                section.address = section_function("ADDR", first, here);
            }
            if (subalign) section.subalign = clone(*subalign);
            section.region = region;
            section.load_region = load_region;
            if (section.phdrs.empty()) section.phdrs = phdrs;
            if (!section.fill && fill) section.fill = Fill{clone(*fill->value), fill->location};
            if (index + 1 == sections.size()) {
                section.update_dot = binary("+", section_function("ADDR", first, here),
                                            std::move(largest));
            }
            std::string clean;
            for (const char c : section.name) {
                if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') clean += c;
            }
            const auto name = section.name;
            script_.commands.emplace_back(std::move(section));
            for (const bool stop : {false, true}) {
                Assignment symbol;
                symbol.symbol = (stop ? "__load_stop_" : "__load_start_") + clean;
                symbol.op = "=";
                symbol.provide = true;
                symbol.location = here;
                symbol.value = section_function("LOADADDR", name, here);
                if (stop) symbol.value = binary("+", std::move(symbol.value), section_function("SIZEOF", name, here));
                script_.commands.emplace_back(std::move(symbol));
            }
        }
        if (nocrossrefs) script_.cross_references.push_back(std::move(references));
        return true;
    }

    static ExpressionPtr clone(const Expression& expression) {
        auto result = std::make_unique<Expression>();
        result->kind = expression.kind;
        result->number = expression.number;
        result->digits = expression.digits;
        result->name = expression.name;
        result->op = expression.op;
        result->location = expression.location;
        for (const auto& operand : expression.operands) result->operands.push_back(clone(*operand));
        return result;
    }

    // Names up to a closing parenthesis.
    bool names(std::vector<std::string>& into) {
        while (!failed_) {
            if (consume(")")) return true;
            const auto start = pos_;
            auto name = word();
            if (name.empty()) {
                error(start, at_end() ? "expected ')'" : "expected a name pattern");
                return false;
            }
            into.push_back(std::move(name));
            consume(",");
        }
        return false;
    }

    bool input_keyword(std::string_view name) {
        if (!image_) return keyword(name);
        const auto start = pos_;
        if (keyword(name) && peek() == '(') return true;
        pos_ = start;
        return false;
    }

    std::optional<InputPattern> input_pattern() {
        InputPattern pattern;
        pattern.location = location(pos_);
        if (input_keyword("INPUT_SECTION_FLAGS")) {
            if (!expect("(")) return std::nullopt;
            do {
                const auto start = pos_;
                const bool negate = consume("!");
                const auto name = word();
                static constexpr std::pair<std::string_view, std::uint64_t> flags[] = {
                    {"SHF_WRITE", 0x1}, {"SHF_ALLOC", 0x2}, {"SHF_EXECINSTR", 0x4},
                    {"SHF_MERGE", 0x10}, {"SHF_STRINGS", 0x20}, {"SHF_INFO_LINK", 0x40},
                    {"SHF_LINK_ORDER", 0x80}, {"SHF_OS_NONCONFORMING", 0x100},
                    {"SHF_GROUP", 0x200}, {"SHF_TLS", 0x400}, {"SHF_COMPRESSED", 0x800},
                    {"SHF_GNU_RETAIN", 0x200000}, {"SHF_MASKOS", 0x0ff00000},
                    {"SHF_MASKPROC", 0xf0000000}, {"SHF_EXCLUDE", 0x80000000},
                };
                const auto found = std::find_if(std::begin(flags), std::end(flags),
                    [&](const auto& flag) { return flag.first == name; });
                std::uint64_t bits{};
                if (found != std::end(flags)) bits = found->second;
                else {
                    const auto* begin = name.data();
                    auto base = 10;
                    if (name.starts_with("0x") || name.starts_with("0X")) {
                        begin += 2;
                        base = 16;
                    } else if (name.starts_with('0')) base = 8;
                    const auto parsed = std::from_chars(begin, name.data() + name.size(), bits, base);
                    if (begin == name.data() + name.size() || parsed.ec != std::errc{} ||
                        parsed.ptr != name.data() + name.size()) {
                        error(start, "unrecognized INPUT_SECTION_FLAGS flag '" + name + "'");
                        return std::nullopt;
                    }
                }
                (negate ? pattern.excluded_flags : pattern.required_flags) |= bits;
            } while (consume("&"));
            if (!expect(")")) return std::nullopt;
        }
        const auto exclusions = [&](std::size_t begin) {
            std::string text = "EXCLUDE_FILE(";
            for (auto i = pattern.exclude_files.size(); i > begin; --i) {
                if (i != pattern.exclude_files.size()) text += ' ';
                text += pattern.exclude_files[i - 1];
            }
            return text + ") ";
        };
        bool file_wrapper = false;
        if (input_keyword("SORT") || input_keyword("SORT_BY_NAME")) {
            pattern.sort_files = file_wrapper = true;
        } else if (input_keyword("SORT_NONE")) file_wrapper = true;
        if (file_wrapper && !expect("(")) return std::nullopt;
        if (input_keyword("EXCLUDE_FILE")) {
            if (!expect("(") || !names(pattern.exclude_files)) return std::nullopt;
        }
        if (!pattern.exclude_files.empty()) pattern.map_pattern = exclusions(0);
        if (image_) {
            // An unsupported or misplaced section command is not a filename.
            static constexpr std::array commands{
                "KEEP", "INPUT_SECTION_FLAGS", "EXCLUDE_FILE", "SORT", "SORT_BY_NAME",
                "SORT_BY_ALIGNMENT", "SORT_BY_INIT_PRIORITY", "SORT_NONE", "ASSERT",
                "BYTE", "SHORT", "LONG", "QUAD", "SQUAD", "FILL", "ASCIZ",
                "INCLUDE", "CONSTRUCTORS", "CREATE_OBJECT_SYMBOLS", "LINKER_VERSION"};
            for (const auto* command : commands) {
                const auto at = pos_;
                if (!input_keyword(command)) continue;
                error(at, "unexpected '" + std::string(command) + "' in image input description");
                return std::nullopt;
            }
        }
        pattern.file = required_word("an input section description");
        if (image_ && consume(":")) {
            pattern.image_group = std::move(pattern.file);
            pattern.file = required_word("a file pattern");
            if (consume(":")) pattern.file += ":" + word();
        }
        if (failed_ || (file_wrapper && !expect(")"))) return std::nullopt;
        pattern.map_pattern += pattern.sort_files ? "SORT_BY_NAME(" + pattern.file + ")" : pattern.file;
        pattern.map_pattern += '(';
        if (!consume("(")) {
            if (image_) {
                error(pos_, "expected '('");
                return std::nullopt;
            }
            pattern.map_pattern += ')';
            return pattern;
        }
        std::string excluded;
        while (!failed_ && !consume(")")) {
            if (input_keyword("EXCLUDE_FILE")) {
                const auto begin = pattern.exclude_files.size();
                if (!expect("(") || !names(pattern.exclude_files)) return std::nullopt;
                excluded = exclusions(begin);
                continue;
            }
            auto sort = InputPattern::Sort::None;
            bool sorted = false;
            if (input_keyword("SORT") || input_keyword("SORT_BY_NAME")) {
                sort = InputPattern::Sort::Name;
                sorted = true;
            } else if (input_keyword("SORT_BY_ALIGNMENT")) {
                sort = InputPattern::Sort::Alignment;
                sorted = true;
            } else if (input_keyword("SORT_BY_INIT_PRIORITY")) {
                sort = InputPattern::Sort::InitPriority;
                sorted = true;
            } else if (input_keyword("SORT_NONE")) {
                sorted = true;
            }
            const auto first = pattern.sections.size();
            if (sorted) {
                pattern.sort = sort;
                if (!expect("(")) return std::nullopt;
                while (!failed_ && !consume(")")) {
                    auto name = selection_name(true);
                    if (!name) return std::nullopt;
                    pattern.sections.push_back(std::move(*name));
                    consume(",");
                }
            } else {
                auto name = selection_name(true);
                if (!name) return std::nullopt;
                pattern.sections.push_back(std::move(*name));
                consume(",");
            }
            for (auto i = first; i < pattern.sections.size(); ++i) {
                if (i != 0) pattern.map_pattern += ' ';
                if (sorted) {
                    switch (sort) {
                    case InputPattern::Sort::None: pattern.map_pattern += "SORT_NONE("; break;
                    case InputPattern::Sort::Name: pattern.map_pattern += "SORT_BY_NAME("; break;
                    case InputPattern::Sort::Alignment: pattern.map_pattern += "SORT_BY_ALIGNMENT("; break;
                    case InputPattern::Sort::InitPriority: pattern.map_pattern += "SORT_BY_INIT_PRIORITY("; break;
                    }
                }
                const auto& name = pattern.sections[i];
                auto spelling = name.source ? "source(\"" + name.pattern + "\")" : name.pattern;
                if (name.optional) spelling = "optional(" + spelling + ")";
                pattern.map_pattern += excluded + spelling;
                excluded.clear();
                if (sorted) pattern.map_pattern += ')';
            }
        }
        if (failed_) return std::nullopt;
        if (image_) pattern.map_pattern.clear();
        else pattern.map_pattern += ')';
        return pattern;
    }

    std::optional<InputPattern> kept_input_pattern() {
        if (!expect("(")) return std::nullopt;
        auto pattern = input_pattern();
        if (!pattern || !expect(")")) return std::nullopt;
        pattern->keep = true;
        return pattern;
    }

    std::optional<Data> section_data(std::size_t start, unsigned size) {
        Data item;
        item.size = size;
        item.location = location(start);
        if (!expect("(")) return std::nullopt;
        item.value = expression();
        if (!item.value || !expect(")")) return std::nullopt;
        if (image_) {
            if (!expect(";")) return std::nullopt;
        } else consume(";");
        return item;
    }

    bool image_include() {
        const auto start = pos_;
        if (keyword("INCLUDE") && (name_char(peek()) || peek() == '"')) return true;
        pos_ = start;
        return false;
    }

    bool image_section_items(OutputSection& section, bool keep, bool included = false) {
        constexpr std::array widths{"u8", "u16", "u32", "u64"};
        auto& items = section.items;
        while (!failed_ && !(included ? at_end() : consume("}"))) {
            if (image_include()) {
                if (!include([&](Parser& part) { return part.image_section_items(section, keep, true); })) return false;
                continue;
            }
            if (consume(";")) continue;
            skip();
            const auto start = pos_;
            if (section.kind == OutputSection::Kind::NoLoad && input_keyword("assert")) {
                auto check = assertion(start);
                if (!check) return false;
                items.emplace_back(std::move(*check));
                continue;
            }
            constexpr std::array statements{"assert", "note", "when", "records", "sections", "contents", "text", "decimal", "hex",
                                            "mark", "fill", "pad", "suffix", "u16le", "u16be",
                                            "u32le", "u32be", "u64le", "u64be"};
            if (std::ranges::any_of(statements, [&](auto name) { return input_keyword(name); })) {
                if (section.kind == OutputSection::Kind::NoLoad) {
                    error(start, "output statements require a loadable section");
                    return false;
                }
                pos_ = start;
                output_expression_ = true;
                Emit emit;
                if (!emit_statement(emit)) return false;
                output_expression_ = false;
                items.emplace_back(std::move(emit));
                continue;
            }
            const auto data = std::ranges::find_if(widths, [&](auto name) { return input_keyword(name); });
            if (data != widths.end()) {
                if (section.kind == OutputSection::Kind::NoLoad) {
                    error(start, "data statements require a loadable section");
                    return false;
                }
                output_expression_ = true;
                auto item = section_data(start, 1U << (data - widths.begin()));
                output_expression_ = false;
                if (!item) return false;
                items.emplace_back(std::move(*item));
                continue;
            }
            const bool hidden = declaration("hidden");
            const bool defines_symbol = hidden || keyword("global");
            auto name = symbol_name();
            auto op = name ? assignment_operator() : std::nullopt;
            if (op) {
                if (*name == ".v" || *name == ".p" || (*name == "." && defines_symbol)) {
                    error(start, "use '.' to move the location counter in a section body");
                    return false;
                }
                auto value = expression();
                if (!value || !expect(";")) return false;
                Assignment assignment;
                assignment.symbol = std::move(*name);
                assignment.op = std::move(*op);
                assignment.value = std::move(value);
                assignment.defines_symbol = defines_symbol;
                assignment.hidden = hidden;
                assignment.location = location(start);
                items.emplace_back(std::move(assignment));
                continue;
            }
            pos_ = start;
            auto pattern = input_keyword("KEEP") ? kept_input_pattern() : input_pattern();
            if (!pattern) return false;
            pattern->keep |= keep;
            items.emplace_back(std::move(*pattern));
        }
        return !failed_;
    }

    // Output section commands up to the closing brace (or, in an included
    // file, the end).
    bool section_items(std::vector<SectionItem>& items, bool included = false) {
        static constexpr std::array<std::pair<std::string_view, unsigned>, 5> data_commands{{
            {"BYTE", 1}, {"SHORT", 2}, {"LONG", 4}, {"QUAD", 8}, {"SQUAD", 8}}};
        while (!failed_) {
            if (included && at_end()) return true;
            if (consume("}")) return true;
            if (at_end()) {
                error(pos_, "expected '}'");
                return false;
            }
            if (consume(";")) continue;
            const auto start = pos_;
            if (keyword("ASSERT")) {
                auto result = assertion(start);
                if (!result) return false;
                items.emplace_back(std::move(*result));
                continue;
            }
            bool data = false;
            for (const auto& [name, size] : data_commands) {
                if (!keyword(name)) continue;
                auto item = section_data(start, size);
                if (!item) return false;
                items.emplace_back(std::move(*item));
                data = true;
                break;
            }
            if (data) continue;
            if (keyword("FILL")) {
                Fill fill;
                fill.location = location(start);
                if (!expect("(")) return false;
                fill.value = expression();
                if (!fill.value || !expect(")")) return false;
                consume(";");
                items.emplace_back(std::move(fill));
                continue;
            }
            // ELF has no constructor sets, so CONSTRUCTORS places nothing;
            // LINKER_VERSION places nothing without --enable-linker-version.
            if (keyword("CONSTRUCTORS") || keyword("LINKER_VERSION") || keyword("CREATE_OBJECT_SYMBOLS")) {
                consume(";");
                continue;
            }
            if (sorted_constructors()) continue;
            if (keyword("INCLUDE")) {
                if (!include([&](Parser& part) { return part.section_items(items, true); })) return false;
                continue;
            }
            if (keyword("ASCIZ")) {
                error(start, "unsupported output section command");
                return false;
            }
            if (keyword("KEEP")) {
                auto pattern = kept_input_pattern();
                if (!pattern) return false;
                items.emplace_back(std::move(*pattern));
                continue;
            }
            if (auto assignment = try_assignment()) {
                if (!end_statement()) return false;
                items.emplace_back(std::move(*assignment));
                continue;
            }
            if (failed_) return false;
            auto pattern = input_pattern();
            if (!pattern) return false;
            items.emplace_back(std::move(*pattern));
        }
        return false;
    }

    // SORT(CONSTRUCTORS) or SORT_BY_NAME(CONSTRUCTORS), which places nothing.
    bool sorted_constructors() {
        const auto save = pos_;
        if (!(keyword("SORT") || keyword("SORT_BY_NAME")) || !consume("(") || !keyword("CONSTRUCTORS") ||
            !consume(")")) {
            pos_ = save;
            return false;
        }
        return true;
    }

    // INPUT or GROUP: files to link, `-lNAME` libraries, and AS_NEEDED lists.
    bool input_list() {
        if (!expect("(")) return false;
        int depth = 1;
        while (!failed_) {
            if (consume(")")) {
                if (--depth == 0) return true;
                continue;
            }
            if (consume(",")) continue;
            skip();
            const auto start = pos_;
            if (keyword("AS_NEEDED")) {
                if (!expect("(")) return false;
                ++depth;
                continue;
            }
            auto name = word();
            if (name.empty()) {
                error(start, at_end() ? "expected ')'" : "expected a file name");
                return false;
            }
            ScriptInput input;
            input.location = location(start);
            input.directory = file_.path.parent_path();
            input.as_needed = depth > 1;
            if (name.starts_with("-l")) {
                input.kind = ScriptInput::Kind::Library;
                name = name.substr(2);
            }
            input.name = std::move(name);
            script_.inputs.push_back(std::move(input));
        }
        return false;
    }

    bool region_alias(std::size_t start) {
        if (!expect("(")) return false;
        skip();
        const auto alias = required_word("a region alias");
        if (failed_ || !expect(",")) return false;
        skip();
        const auto target = required_word("a memory region name");
        if (failed_ || !expect(")")) return false;
        Region* found = nullptr;
        for (auto& region : script_.regions) {
            if (region.name == target ||
                std::find(region.aliases.begin(), region.aliases.end(), target) != region.aliases.end()) {
                found = &region;
            }
            if (region.name == alias ||
                std::find(region.aliases.begin(), region.aliases.end(), alias) != region.aliases.end()) {
                error(start, "redefinition of memory region alias '" + alias + "'");
                return false;
            }
        }
        if (!found) {
            error(start, "memory region '" + target + "' for alias '" + alias + "' does not exist");
            return false;
        }
        found->aliases.push_back(alias);
        return true;
    }

    bool phdrs() {
        if (!expect("{")) return false;
        while (!failed_ && !consume("}")) {
            if (consume(";")) continue;
            if (at_end()) {
                error(pos_, "expected '}'");
                return false;
            }
            Phdr phdr;
            phdr.location = location(pos_);
            phdr.name = required_word("a program header name");
            skip();
            const auto type_start = pos_;
            bool named = false;
            for (const auto& type : phdr_types) {
                if (keyword(type.name)) {
                    phdr.type = type.value;
                    named = true;
                    break;
                }
            }
            if (!named) {
                const auto type = expression();
                if (!type) return false;
                if (type->kind != Expression::Kind::Number) {
                    error(type_start, "expected a program header type");
                    return false;
                }
                phdr.type = static_cast<std::uint32_t>(type->number);
            }
            while (!failed_ && !consume(";")) {
                const auto start = pos_;
                if (keyword("FILEHDR")) {
                    phdr.file_header = true;
                } else if (keyword("PHDRS")) {
                    phdr.program_headers = true;
                } else if (keyword("AT")) {
                    if (!expect("(")) return false;
                    phdr.address = expression();
                    if (!phdr.address || !expect(")")) return false;
                } else if (keyword("FLAGS")) {
                    if (!expect("(")) return false;
                    phdr.flags = expression();
                    if (!phdr.flags || !expect(")")) return false;
                } else {
                    error(start, at_end() ? "expected ';'" : "unsupported program header attribute");
                    return false;
                }
            }
            script_.phdrs.push_back(std::move(phdr));
        }
        return !failed_;
    }

    bool memory() {
        if (!expect("{")) return false;
        while (!failed_ && !consume("}")) {
            if (at_end()) {
                error(pos_, "expected '}'");
                return false;
            }
            Region region;
            region.location = location(pos_);
            region.name = required_word("a memory region name");
            for (const auto& other : script_.regions) {
                if (other.name == region.name) {
                    error(region.location.offset, "redeclaration of memory region '" + region.name + "'");
                    return false;
                }
            }
            if (consume("(") && !region_attributes(region)) return false;
            if (!expect(":")) return false;
            if (!(keyword("ORIGIN") || keyword("org") || keyword("o"))) {
                error(pos_, "expected ORIGIN");
                return false;
            }
            if (!expect("=")) return false;
            region.origin = expression();
            if (!region.origin) return false;
            consume(",");
            if (!(keyword("LENGTH") || keyword("len") || keyword("l"))) {
                error(pos_, "expected LENGTH");
                return false;
            }
            if (!expect("=")) return false;
            region.length = expression();
            if (!region.length) return false;
            script_.regions.push_back(std::move(region));
        }
        return !failed_;
    }

    // A region's attributes up to ')': R, W, X, A, and I or L, where '!'
    // switches between required and refused for the rest of the name.
    bool region_attributes(Region& region) {
        while (!failed_) {
            if (consume(")")) return true;
            bool invert = consume("!");
            skip();
            const auto start = pos_;
            while (pos_ < text_.size() &&
                   (std::isalpha(static_cast<unsigned char>(text_[pos_])) || text_[pos_] == '!')) {
                const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(text_[pos_])));
                std::uint8_t bit = 0;
                switch (c) {
                case '!': invert = !invert; break;
                case 'r': bit = region_readonly; break;
                case 'w': bit = region_writable; break;
                case 'x': bit = region_executable; break;
                case 'a': bit = region_allocated; break;
                case 'i': case 'l': bit = region_loaded; break;
                default:
                    error(pos_, std::string("invalid character '") + text_[pos_] +
                                    "' in memory region attributes");
                    return false;
                }
                (invert ? region.not_flags : region.flags) |= bit;
                ++pos_;
            }
            if (pos_ == start) {
                error(pos_, at_end() ? "expected ')'" : "expected memory region attributes");
                return false;
            }
        }
        return false;
    }

    // Expressions, with C precedence.

    static bool identifier_start(char c, bool format) {
        return image_name_start(c) || (format && std::isdigit(static_cast<unsigned char>(c)));
    }

    std::string image_identifier(bool format = false) {
        skip();
        const auto start = pos_;
        if (pos_ < text_.size() && identifier_start(text_[pos_], format)) {
            ++pos_;
            while (pos_ < text_.size() && symbol_char(text_[pos_]) && text_[pos_] != '.') ++pos_;
        }
        if (start == pos_) error(start, "expected a name");
        return text_.substr(start, pos_ - start);
    }

    // The name of a section or a value, or the quoted or qualified link name
    // of a symbol, which only an assignment can define.
    std::string image_definition(bool& symbol) {
        if (auto text = quoted()) {
            symbol = true;
            return *text;
        }
        auto name = image_identifier();
        while (!failed_ && scope_operator()) {
            ++pos_;
            symbol = true;
            name += "::" + image_identifier();
        }
        return name;
    }

    // A quoted argument may name a symbol in a numeric expression.
    // Decode escapes only once the format establishes a string type.
    ExpressionPtr format_value() {
        format_value_ = true;
        auto value = expression();
        format_value_ = false;
        return value;
    }

    bool output_format(Image::Format& format, Image* image = nullptr) {
        if (!expect("(")) return false;
        const auto name = image_identifier(true);
        using F = Image::Format;
        if (name == "binary") format = F::Binary;
        else if (name == "elf") format = F::Elf;
        else if (name == "text") format = F::Text;
        else if (image) {
            format = F::Defined;
            image->format_name = name;
            while (consume(",")) {
                auto arg = image_identifier();
                if (std::ranges::any_of(image->arguments, [&](const auto& a) { return a.first == arg; })) {
                    error(pos_, "duplicate format argument '" + arg + "'");
                    return false;
                }
                if (!expect("=")) return false;
                auto value = format_value();
                if (!value) return false;
                image->arguments.emplace_back(std::move(arg), std::move(value));
            }
        } else {
            error(pos_, "output format '" + name + "' is not supported by the image language yet");
            return false;
        }
        return expect(")");
    }

    std::string output_string(bool escapes = false) {
        const auto start = pos_;
        if (!expect("\"")) return {};
        std::string value;
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') {
                if (peek() != '"') {
                    if (escapes && !format_value_ && !decode_string(value, location(start), diagnostics_))
                        failed_ = true;
                    return value;
                }
                ++pos_;
                continue;
            }
            value += c;
            if (c == '\\' && escapes && pos_ < text_.size()) value += text_[pos_++];
        }
        error(pos_, "unterminated string");
        return {};
    }

    bool string_list(std::vector<std::string>& values) {
        if (!expect("(")) return false;
        do {
            values.push_back(output_string());
        } while (!failed_ && consume(","));
        return !failed_ && expect(")");
    }

    bool output_arguments(std::vector<ExpressionPtr>& args, std::size_t min, std::size_t max) {
        if (!expect("(")) return false;
        if (!consume(")")) {
            do {
                auto arg = expression();
                if (!arg) return false;
                args.push_back(std::move(arg));
            } while (consume(","));
            if (!expect(")")) return false;
        }
        if (args.size() >= min && args.size() <= max) return true;
        error(pos_, "wrong number of arguments");
        return false;
    }

    bool link_scope(std::size_t start) {
        LinkScope scope;
        scope.location = location(start);
        scope.name = image_identifier();
        while (consume("[[")) {
            do {
                if (keyword("gc_sections")) {
                    scope.gc = true;
                } else if (keyword("entry")) {
                    if (scope.entry) {
                        error(pos_, "duplicate link entry");
                        return false;
                    }
                    if (!expect("(")) return false;
                    scope.entry = symbol_name();
                    if (!scope.entry || scope.entry->empty()) {
                        error(pos_, "expected an entry symbol");
                        return false;
                    }
                    if (!expect(")")) return false;
                } else if (const bool imports = keyword("imports"); imports || keyword("roots")) {
                    auto& names = imports ? scope.imports : scope.roots;
                    if (!expect("(")) return false;
                    do { names.push_back(image_identifier()); } while (!failed_ && consume(","));
                    if (!expect(")")) return false;
                } else if (keyword("define")) {
                    if (!expect("(")) return false;
                    auto name = image_identifier();
                    if (!expect(",")) return false;
                    auto value = expression();
                    if (!value || !expect(")")) return false;
                    scope.definitions.emplace_back(std::move(name), std::move(value));
                } else {
                    error(pos_, "unknown link attribute");
                    return false;
                }
            } while (consume(","));
            if (!expect("]]")) return false;
        }
        if (!expect("(")) return false;
        scope.layout = output_string();
        if (failed_ || !expect(")") || !expect(";")) return false;
        script_.commands.push_back(std::move(scope));
        return true;
    }

    std::optional<SymbolTable::Kind> table_declaration() {
        if (declaration("exports")) return SymbolTable::Kind::Exports;
        if (declaration("symbols")) return SymbolTable::Kind::Symbols;
        if (declaration("sections")) return SymbolTable::Kind::Sections;
        if (declaration("relocations")) return SymbolTable::Kind::Relocations;
        if (declaration("fixups")) return SymbolTable::Kind::Fixups;
        return {};
    }

    bool symbol_table(std::size_t start, SymbolTable::Kind kind, FormatDefinition* format = nullptr) {
        SymbolTable table;
        table.kind = kind;
        table.location = location(start);
        table.name = image_identifier();
        while (consume("[[")) {
            do {
                if (keyword("from")) {
                    if (!expect("(")) return false;
                    do {
                        if (format && keyword("image")) table.from_image = true;
                        else table.from.push_back(output_string());
                    } while (!failed_ && consume(","));
                    if (!expect(")")) return false;
                } else if (keyword("section")) {
                    if (!string_list(table.sections)) return false;
                } else if (kind == SymbolTable::Kind::Sections && keyword("inputs")) {
                    table.inputs = true;
                } else if (kind != SymbolTable::Kind::Symbols) {
                    const bool order = (kind == SymbolTable::Kind::Relocations ||
                                        kind == SymbolTable::Kind::Exports) && keyword("sort");
                    if (!order && !keyword("where")) { error(pos_, "unknown table attribute"); return false; }
                    if (!expect("(")) return false;
                    output_expression_ = true;
                    auto& key = order ? table.order_key : table.where;
                    key = expression();
                    output_expression_ = false;
                    if (!key || !expect(")")) return false;
                } else if (keyword("inputs")) table.inputs = true;
                else if (keyword("files")) table.files = true;
                else if (keyword("undefined")) table.undefined = true;
                else if (keyword("defined")) table.undefined = false;
                else if (keyword("code")) table.code = true;
                else if (keyword("name")) { if (!string_list(table.include)) return false; }
                else if (keyword("exclude")) { if (!string_list(table.exclude)) return false; }
                else {
                    const auto attr = image_identifier();
                    using Order = SymbolTable::Order;
                    if (attr == "sort" || attr == "unique") {
                        if (!expect("(")) return false;
                        const auto by = image_identifier();
                        if (by != "address" && by != "name") {
                            error(pos_, "expected 'address' or 'name'");
                            return false;
                        }
                        (attr == "sort" ? table.sort : table.unique) = by == "address" ? Order::Address : Order::Name;
                        if (!expect(")")) return false;
                        continue;
                    }
                    if (attr != "where" && attr != "prefer" && attr != "gaps" && attr != "range") {
                        error(pos_, "unknown symbol table attribute '" + attr + "'");
                        return false;
                    }
                    std::vector<ExpressionPtr> args;
                    const auto count = attr == "range" ? 2U : 1U;
                    const bool saved = output_expression_;
                    output_expression_ = true;
                    const bool ok = output_arguments(args, count, count);
                    output_expression_ = saved;
                    if (!ok) return false;
                    if (attr == "where") table.where = std::move(args[0]);
                    else if (attr == "prefer") table.prefer = std::move(args[0]);
                    else if (attr == "gaps") table.gaps = std::move(args[0]);
                    else {
                        table.low = std::move(args[0]);
                        table.high = std::move(args[1]);
                    }
                }
            } while (consume(","));
            if (!expect("]]")) return false;
        }
        if (!expect(";")) return false;
        if (format) format->tables.push_back(std::move(table));
        else script_.commands.push_back(std::move(table));
        return true;
    }

    enum class Nest { Top, Row, Group };

    bool emit_statement(Emit& emit, Nest nest = Nest::Top) {
        using Kind = Emit::Kind;
        const auto start = pos_;
        const auto op = image_identifier();
        if (failed_) return false;
        emit.location = location(start);
        if (op == "when") {
            emit.kind = Kind::When;
            return output_arguments(emit.args, 1, 1) && expect("{") && emit_statements(emit.body, nest);
        }
        if (op == "records") {
            emit.kind = Kind::Records;
            if (!expect("(")) return false;
            emit.name = image_identifier();
            if (nest != Nest::Top && (nest != Nest::Group || emit.name != "group" || peek() != ')')) {
                error(start, "only records(group) can be nested in grouped records");
                return false;
            }
            if (consume(",")) {
                emit.grouped = input_keyword("group");
                if (emit.grouped && !expect("(")) return false;
                auto key = expression();
                if (!key || (emit.grouped && !expect(")"))) return false;
                emit.args.push_back(std::move(key));
            }
            return expect(")") && expect("{") &&
                   emit_statements(emit.body, emit.grouped ? Nest::Group : Nest::Row);
        }
        if (op == "sections" || op == "mark") {
            emit.kind = op == "sections" ? Kind::Sections : Kind::Mark;
            if (!expect("(")) return false;
            emit.name = image_identifier();
            if (emit.kind == Kind::Sections) {
                while (consume(",")) emit.patterns.push_back(output_string());
            } else if (consume(",")) {
                auto value = expression();
                if (!value) return false;
                emit.args.push_back(std::move(value));
            }
            if (failed_ || !expect(")")) return false;
        } else {
            unsigned min = 1, max = 1;
            if (op == "contents") { emit.kind = Kind::Contents; min = 0; }
            else if (op == "text") { emit.kind = Kind::Text; max = 2; }
            else if (op == "note") emit.kind = Kind::Note;
            else if (op == "decimal") emit.kind = Kind::Decimal;
            else if (op == "hex") { emit.kind = Kind::Hex; max = 2; }
            else if (op == "fill") { emit.kind = Kind::Fill; max = 2; }
            else if (op == "pad") { emit.kind = Kind::Pad; max = 2; }
            else if (op == "suffix") { emit.kind = Kind::Suffix; min = max = 2; }
            else if (op == "assert") { emit.kind = Kind::Assert; min = max = 2; }
            else {
                emit.kind = Kind::Integer;
                std::string field = op;
                if (op.starts_with("patch") || op.starts_with("fill")) {
                    emit.kind = op.starts_with("patch") ? Kind::Patch : Kind::Repeat;
                    field = "u" + op.substr(emit.kind == Kind::Patch ? 5 : 4);
                    min = max = 2;
                }
                emit.width = field_width(field);
                if (!emit.width) { error(start, "unknown output statement '" + op + "'"); return false; }
                emit.big_endian = op.ends_with("be");
            }
            if (!output_arguments(emit.args, min, max)) return false;
        }
        if (!expect(";")) return false;
        return true;
    }

    bool emit_statements(std::vector<Emit>& body, Nest nest = Nest::Top) {
        while (!failed_ && !at_end()) {
            if (consume("}")) return true;
            if (!emit_statement(body.emplace_back(), nest)) return false;
        }
        if (!failed_) error(pos_, "expected '}'");
        return false;
    }

    bool output_block(std::size_t start) {
        Output output;
        output.location = location(start);
        output.name = image_identifier();
        while (consume("[[")) {
            if (!keyword("format")) { error(pos_, "expected format attribute"); return false; }
            if (!output_format(output.format) || !expect("]]")) return false;
        }
        if (output.format != Image::Format::Binary && output.format != Image::Format::Text) {
            error(start, "sectioned formats require an image declaration");
            return false;
        }
        if (!expect("{")) return false;
        output_expression_ = true;
        const bool ok = emit_statements(output.body);
        output_expression_ = false;
        if (!ok) return false;
        script_.commands.push_back(std::move(output));
        return true;
    }

    bool declaration(std::string_view name) {
        const auto start = pos_;
        if (!keyword(name)) return false;
        if (identifier_start(peek(), name == "format")) return true;
        pos_ = start;
        return false;
    }

    bool image_section_attributes(OutputSection& section, bool& keep, std::size_t start) {
        while (consume("[[")) {
            do {
                if (keyword("name")) {
                    if (section.format_name) { error(start, "duplicate name attribute"); return false; }
                    if (!expect("(")) return false;
                    section.format_name = output_string(true);
                    if (!expect(")")) return false;
                } else if (keyword("by_name")) {
                    section.by_name = true;
                } else if (keyword("sort_entries")) {
                    if (section.sort_key) { error(start, "duplicate sort_entries attribute"); return false; }
                    if (!expect("(")) return false;
                    section.entry_size = expression();
                    if (!section.entry_size || !expect(",")) return false;
                    section.sort_key = expression();
                    if (!section.sort_key || !expect(")")) return false;
                } else if (keyword("readonly")) {
                    section.readonly = true;
                } else if (keyword("noload")) {
                    section.kind = OutputSection::Kind::NoLoad;
                } else if (keyword("keep")) {
                    keep = true;
                } else if (keyword("end_at")) {
                    if (section.end_at) { error(start, "duplicate end_at attribute"); return false; }
                    if (!expect("(")) return false;
                    section.end_at = expression();
                    if (!section.end_at || !expect(")")) return false;
                } else if (keyword("align")) {
                    if (!expect("(")) return false;
                    section.alignment = expression();
                    if (!section.alignment || !expect(")")) return false;
                } else {
                    error(pos_, "unknown output section attribute");
                    return false;
                }
            } while (consume(","));
            if (!expect("]]")) return false;
        }
        if (section.sort_key && section.kind == OutputSection::Kind::NoLoad) {
            error(start, "sort_entries requires a loadable section");
            return false;
        }
        return true;
    }

    static unsigned field_width(std::string_view name) {
        constexpr std::array names{"u8", "u16le", "u16be", "u32le", "u32be", "u64le", "u64be"};
        const auto it = std::ranges::find(names, name);
        return it == names.end() ? 0 : 1U << ((it - names.begin() + 1) / 2);
    }

    bool fold_definition(std::size_t start) {
        auto& fold = script_.folds.emplace_back();
        fold.location = location(start);
        fold.name = image_identifier();
        if (!expect("(")) return false;
        const auto field = image_identifier();
        fold.width = field_width(field);
        fold.big_endian = field.ends_with("be");
        if (!fold.width) { error(start, "expected an unsigned word type"); return false; }
        if (consume(",")) {
            const auto size = expression();
            if (!size || size->kind != Expression::Kind::Number || size->number % fold.width) {
                error(start, "expected a byte count divisible by the fold word size");
                return false;
            }
            fold.size = size->number;
        }
        if (!expect(")") || !expect("{")) return false;
        std::set<std::string> names;
        while (keyword("state")) {
            auto name = image_identifier();
            if (name == "word" || !names.insert(name).second) {
                error(pos_, "invalid or duplicate fold state '" + name + "'");
                return false;
            }
            if (!expect("=")) return false;
            auto value = expression();
            if (!value || !expect(";")) return false;
            fold.initial.emplace_back(std::move(name), std::move(value));
        }
        if (!expect("step") || !expect("{")) return false;
        while (!failed_ && !consume("}")) {
            auto name = image_identifier();
            if (!names.contains(name)) { error(pos_, "unknown fold state '" + name + "'"); return false; }
            if (!expect("=")) return false;
            auto value = expression();
            if (!value || !expect(";")) return false;
            fold.step.emplace_back(std::move(name), std::move(value));
        }
        if (!expect("return")) return false;
        fold.result = expression();
        return fold.result && expect(";") && expect("}");
    }

    bool format_definition(std::size_t start, bool replace = false) {
        auto& format = script_.formats.emplace_back();
        format.replaces = replace;
        format.location = location(start);
        format.name = image_identifier(true);
        const auto attributes = [&] {
            if (!consume("[[")) return true;
            do {
                if (!format.replaces && keyword("replaces")) format.replaces = true;
                else if (!format.pie && keyword("pie")) format.pie = true;
                else { error(pos_, "unknown or repeated format attribute"); return false; }
            } while (consume(","));
            return expect("]]");
        };
        if (!attributes() || !expect("(")) return false;
        if (!consume(")")) {
            do {
                auto name = image_identifier();
                if (std::ranges::any_of(format.parameters, [&](const auto& p) { return p.first == name; })) {
                    error(pos_, "duplicate format parameter '" + name + "'");
                    return false;
                }
                ExpressionPtr value;
                if (consume("=")) {
                    value = format_value();
                    if (!value) return false;
                    if (value->quoted) {
                        if (!decode_string(value->name, value->location, diagnostics_)) return false;
                        value->kind = Expression::Kind::String;
                    }
                }
                format.parameters.emplace_back(std::move(name), std::move(value));
            } while (consume(","));
            if (!expect(")")) return false;
        }
        if (!attributes() || !expect("{")) return false;
        while (!failed_ && !consume("}")) {
            const auto at = pos_;
            if (const auto kind = table_declaration()) {
                if (!symbol_table(at, *kind, &format)) return false;
                continue;
            }
            auto& sections = format.sections;
            OutputSection section;
            bool keep = false;
            section.location = location(at);
            if (!image_section_attributes(section, keep, at)) return false;
            auto name = image_identifier();
            if (peek() == '{') {
                ++pos_;
                section.name = std::move(name);
                if (!image_section_items(section, keep) || !expect(";")) return false;
                sections.push_back(std::move(section));
            } else {
                pos_ = at;
                output_expression_ = true;
                if (!emit_statement(format.body.emplace_back())) return false;
                output_expression_ = false;
            }
        }
        return !failed_;
    }

    bool image_commands(const std::string& image = {}, bool included = false) {
        while (!failed_ && !at_end()) {
            skip();
            const auto start = pos_;
            if (!included && !image.empty() && consume("}")) return true;
            if (image_include()) {
                if (!include([&](Parser& part) { return part.image_commands(image, true); })) return false;
                consume(";");
                continue;
            }
            if (image.empty()) {
                if (keyword("extern") && peek() == '(') {
                    if (!extern_names() || !expect(";")) return false;
                    continue;
                }
                pos_ = start;
            }
            if (image.empty() && declaration("link")) {
                if (!link_scope(start)) return false;
                continue;
            }
            if (image.empty() && consume("[[")) {
                if (!expect("replaces") || !expect("]]") || !expect("format") ||
                    !format_definition(start, true)) return false;
                continue;
            }
            if (image.empty() && declaration("fold")) {
                if (!fold_definition(start)) return false;
                continue;
            }
            if (image.empty() && declaration("format")) {
                if (!format_definition(start)) return false;
                continue;
            }
            if (image.empty()) {
                if (const auto kind = table_declaration()) {
                    if (!symbol_table(start, *kind)) return false;
                    continue;
                }
            }
            if (image.empty() && declaration("output")) {
                if (!output_block(start)) return false;
                continue;
            }
            if (image.empty() && keyword("image")) {
                Image begin;
                begin.location = location(start);
                begin.name = image_identifier();
                for (const auto& command : script_.commands) {
                    if (const auto* previous = std::get_if<Image>(&command);
                        previous && !previous->end && previous->name == begin.name) {
                        error(start, "duplicate image '" + begin.name + "'");
                        return false;
                    }
                }
                bool formatted = false;
                while (consume("[[")) {
                    do {
                        if (keyword("format")) {
                            if (formatted) { error(start, "duplicate format attribute"); return false; }
                            formatted = true;
                            if (!output_format(begin.format, &begin)) return false;
                        } else {
                            ExpressionPtr* field = nullptr;
                            if (keyword("entry")) field = &begin.entry;
                            else if (keyword("flags")) field = &begin.flags;
                            else { error(pos_, "unknown image attribute"); return false; }
                            if (!expect("(")) return false;
                            *field = expression();
                            if (!*field || !expect(")")) return false;
                        }
                    } while (consume(","));
                    if (!expect("]]")) return false;
                }
                using Format = Image::Format;
                if (begin.format == Format::Text ||
                    (begin.entry && begin.format == Format::Binary) ||
                    (begin.flags && begin.format != Format::Elf)) {
                    error(start, "image attributes do not apply to this format");
                    return false;
                }
                if (!expect("(")) return false;
                do {
                    const bool v = consume(".v");
                    if (!v && !expect(".p")) return false;
                    if (!expect("=")) return false;
                    auto& value = v ? begin.address : begin.load_address;
                    if (value) { error(pos_, "duplicate image counter"); return false; }
                    value = expression();
                    if (!value) return false;
                } while (consume(","));
                if (!begin.address) { error(start, "image requires .v"); return false; }
                if (!expect(")") || !expect("{")) return false;
                Image end;
                end.name = begin.name;
                end.end = true;
                end.location = begin.location;
                script_.commands.push_back(std::move(begin));
                if (!image_commands(end.name)) return false;
                script_.commands.push_back(std::move(end));
                continue;
            }
            if (keyword("assert")) {
                auto check = assertion(start);
                if (!check) return false;
                script_.commands.push_back(std::move(*check));
                continue;
            }
            const bool hidden = declaration("hidden");
            const bool defines_symbol = hidden || keyword("global");
            OutputSection section;
            section.image = image;
            section.location = location(start);
            bool keep = false;
            const bool attributes = !defines_symbol && peek() == '[';
            if (attributes && !image_section_attributes(section, keep, start)) return false;
            std::string name;
            bool link_name = false;
            if (consume(".v")) name = ".v";
            else if (consume(".p")) name = ".p";
            else name = image_definition(link_name);
            if (failed_) return false;
            if (!attributes && consume("=")) {
                if ((name == ".v" || name == ".p") && (image.empty() || defines_symbol)) {
                    error(start, "counter assignment requires an image body");
                    return false;
                }
                Assignment assignment;
                assignment.location = location(start);
                assignment.symbol = std::move(name);
                assignment.op = "=";
                assignment.defines_symbol = defines_symbol;
                assignment.hidden = hidden;
                assignment.value = expression();
                if (!assignment.value || !expect(";")) return false;
                script_.commands.push_back(std::move(assignment));
                continue;
            }
            if (defines_symbol || link_name || image.empty()) {
                error(start, image.empty() ? "expected an assignment or image" : "expected an assignment");
                return false;
            }
            section.name = image + "." + name;
            if (!expect("{") || !image_section_items(section, keep) || !expect(";")) return false;
            script_.commands.push_back(std::move(section));
        }
        if (!included && !image.empty() && !failed_) error(pos_, "expected '}' to close image '" + image + "'");
        return !failed_;
    }

    ExpressionPtr make(Expression::Kind kind, std::size_t offset) {
        auto result = std::make_unique<Expression>();
        result->kind = kind;
        result->location = location(offset);
        return result;
    }

    ExpressionPtr binary(std::string op, ExpressionPtr left, ExpressionPtr right) {
        auto result = std::make_unique<Expression>();
        result->kind = Expression::Kind::Binary;
        result->location = left->location;
        result->op = std::move(op);
        result->operands.push_back(std::move(left));
        result->operands.push_back(std::move(right));
        return result;
    }

    ExpressionPtr expression() {
        auto condition = binary_level(0);
        if (!condition || !consume("?")) return condition;
        auto yes = expression();
        if (!yes || !expect(":")) return nullptr;
        auto no = expression();
        if (!no) return nullptr;
        auto result = std::make_unique<Expression>();
        result->kind = Expression::Kind::Conditional;
        result->location = condition->location;
        result->operands.push_back(std::move(condition));
        result->operands.push_back(std::move(yes));
        result->operands.push_back(std::move(no));
        return result;
    }

    // The binary operator of `level` that comes next, consumed; empty when
    // there is none.
    std::string binary_operator(int level) {
        static const std::vector<std::vector<std::string_view>> levels{
            {"||"}, {"&&"}, {"|"}, {"^"}, {"&"}, {"==", "!="}, {"<=", ">=", "<", ">"},
            {"<<", ">>"}, {"+", "-"}, {"*", "/", "%"}};
        skip();
        for (const auto op : levels[static_cast<std::size_t>(level)]) {
            if (text_.compare(pos_, op.size(), op) != 0) continue;
            const char after = pos_ + op.size() < text_.size() ? text_[pos_ + op.size()] : '\0';
            // Do not split `||`, `&&`, `<<`, `>>`, or an assignment operator.
            if ((op == "|" && after == '|') || (op == "&" && after == '&') ||
                (op == "<" && after == '<') || (op == ">" && after == '>') ||
                (op.size() == 1 && after == '=' && op != "<" && op != ">") ||
                ((op == "<<" || op == ">>") && after == '=')) {
                continue;
            }
            pos_ += op.size();
            return std::string(op);
        }
        return {};
    }

    ExpressionPtr binary_level(int level) {
        if (level == 10) return unary();
        auto left = binary_level(level + 1);
        while (left) {
            auto op = binary_operator(level);
            if (op.empty()) break;
            auto right = binary_level(level + 1);
            if (!right) return nullptr;
            left = binary(std::move(op), std::move(left), std::move(right));
        }
        return left;
    }

    ExpressionPtr unary() {
        skip();
        const auto start = pos_;
        for (const std::string_view op : {"-", "~", "!", "+"}) {
            if (text_.compare(pos_, 1, op) != 0) continue;
            if (op == "!" && peek_next() == '=') break;
            ++pos_;
            auto operand = unary();
            if (!operand) return nullptr;
            auto result = make(Expression::Kind::Unary, start);
            result->op = std::string(op);
            result->operands.push_back(std::move(operand));
            return result;
        }
        return primary();
    }

    ExpressionPtr number() {
        const auto start = pos_;
        std::uint64_t value = 0;
        unsigned base = 10;
        if (text_[pos_] == '0' && pos_ + 1 < text_.size() &&
            (text_[pos_ + 1] == 'x' || text_[pos_ + 1] == 'X')) {
            base = 16;
            pos_ += 2;
        } else if (text_[pos_] == '0') {
            base = 8;
        }
        const auto digits = pos_;
        while (pos_ < text_.size()) {
            const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(text_[pos_])));
            unsigned digit = 0;
            if (c >= '0' && c <= '9') {
                digit = static_cast<unsigned>(c - '0');
            } else if (base == 16 && c >= 'a' && c <= 'f') {
                digit = static_cast<unsigned>(c - 'a' + 10);
            } else {
                break;
            }
            if (digit >= base) {
                error(pos_, "invalid digit in number");
                return nullptr;
            }
            value = value * base + digit;
            ++pos_;
        }
        if (pos_ == digits && base == 16) {
            error(start, "expected hexadecimal digits");
            return nullptr;
        }
        if (!image_ && pos_ < text_.size()) {
            const char suffix = text_[pos_];
            if (suffix == 'K' || suffix == 'k') {
                value *= 1024;
                ++pos_;
            } else if (suffix == 'M' || suffix == 'm') {
                value *= 1024 * 1024;
                ++pos_;
            }
        }
        if (pos_ < text_.size() && symbol_char(text_[pos_])) {
            error(start, "invalid number");
            return nullptr;
        }
        auto result = make(Expression::Kind::Number, start);
        result->number = value;
        if (base == 16 && std::isxdigit(static_cast<unsigned char>(text_[pos_ - 1]))) {
            result->digits = text_.substr(digits, pos_ - digits);
        }
        return result;
    }

    ExpressionPtr argument_name(std::string_view what) {
        skip();
        const auto start = pos_;
        auto name = required_word(what);
        if (failed_) return nullptr;
        auto result = make(Expression::Kind::Symbol, start);
        result->name = std::move(name);
        return result;
    }

    ExpressionPtr function(std::string name, std::size_t start) {
        auto result = make(Expression::Kind::Function, start);
        result->name = std::move(name);
        const auto& fn = result->name;
        if (image_ && (fn == "read16" || fn == "read32" || fn == "read64")) {
            if (!output_arguments(result->operands, 1, 1)) return nullptr;
            return result;
        }
        if (output_expression_) {
            unsigned count = 0;
            if (fn == "align" || fn == "prefix" || fn == "sum" || fn == "locate" || fn == "substr") count = 2;
            else if (fn == "matches" || fn == "length") count = 1;
            else if (fn == "checksum") { count = 3; script_.uses_checksum = true; }
            if (count != 0) {
                if (!output_arguments(result->operands, count, count)) return nullptr;
                return result;
            }
        }
        if (fn == "SIZEOF_HEADERS") return result;
        if (!expect("(")) return nullptr;
        if (image_ && fn != "DEFINED") {
            if (fn == "size") {
                do {
                    auto pattern = input_pattern();
                    if (!pattern) return nullptr;
                    result->descriptions.push_back(std::move(*pattern));
                } while (!consume(")"));
                return result;
            }
            if (fn != "align") {
                error(start, "unknown image function '" + fn + "'");
                return nullptr;
            }
            auto value = expression();
            if (!value || !expect(",")) return nullptr;
            result->operands.push_back(std::move(value));
            auto alignment = expression();
            if (!alignment || !expect(")")) return nullptr;
            result->operands.push_back(std::move(alignment));
            return result;
        }
        if (fn == "ADDR" || fn == "LOADADDR" || fn == "SIZEOF" || fn == "ALIGNOF") {
            auto argument = argument_name("a section name");
            if (!argument) return nullptr;
            result->operands.push_back(std::move(argument));
        } else if (fn == "ORIGIN" || fn == "LENGTH") {
            auto argument = argument_name("a memory region name");
            if (!argument) return nullptr;
            result->operands.push_back(std::move(argument));
        } else if (fn == "DEFINED") {
            skip();
            const auto at = pos_;
            auto symbol = symbol_name();
            if (!symbol) {
                error(at, "expected a symbol name");
                return nullptr;
            }
            auto argument = make(Expression::Kind::Symbol, at);
            argument->name = std::move(*symbol);
            result->operands.push_back(std::move(argument));
        } else if (fn == "CONSTANT") {
            auto argument = argument_name("MAXPAGESIZE or COMMONPAGESIZE");
            if (!argument) return nullptr;
            if (argument->name != "MAXPAGESIZE" && argument->name != "COMMONPAGESIZE") {
                error(argument->location.offset, "unknown constant '" + argument->name + "'");
                return nullptr;
            }
            result->operands.push_back(std::move(argument));
        } else if (fn == "SEGMENT_START") {
            auto argument = argument_name("a segment name");
            if (!argument || !expect(",")) return nullptr;
            result->operands.push_back(std::move(argument));
            auto fallback = expression();
            if (!fallback) return nullptr;
            result->operands.push_back(std::move(fallback));
        } else {
            static constexpr std::array<std::pair<std::string_view, std::pair<unsigned, unsigned>>, 10>
                arities{{{"ABSOLUTE", {1, 1}}, {"ALIGN", {1, 2}}, {"BLOCK", {1, 1}},
                         {"NEXT", {1, 1}}, {"MAX", {2, 2}}, {"MIN", {2, 2}},
                         {"LOG2CEIL", {1, 1}}, {"DATA_SEGMENT_ALIGN", {2, 2}},
                         {"DATA_SEGMENT_RELRO_END", {2, 2}}, {"DATA_SEGMENT_END", {1, 1}}}};
            const auto arity = std::find_if(arities.begin(), arities.end(),
                                            [&](const auto& entry) { return entry.first == fn; });
            if (arity == arities.end()) {
                error(start, "unsupported function '" + fn + "'");
                return nullptr;
            }
            do {
                auto argument = expression();
                if (!argument) return nullptr;
                result->operands.push_back(std::move(argument));
            } while (consume(","));
            const auto count = result->operands.size();
            if (count < arity->second.first || count > arity->second.second) {
                error(start, "wrong number of arguments to '" + fn + "'");
                return nullptr;
            }
        }
        if (!expect(")")) return nullptr;
        return result;
    }

    ExpressionPtr primary() {
        skip();
        const auto start = pos_;
        if (pos_ >= text_.size()) {
            error(pos_, "expected an expression");
            return nullptr;
        }
        const char c = text_[pos_];
        if (c == '(') {
            ++pos_;
            auto inner = expression();
            if (!inner || !expect(")")) return nullptr;
            return inner;
        }
        if (std::isdigit(static_cast<unsigned char>(c))) return number();
        if (c == '"') {
            auto result = make(output_expression_ ? Expression::Kind::String : Expression::Kind::Symbol, start);
            result->name = output_expression_ || format_value_ ? output_string(true) : *quoted();
            result->quoted = true;
            return result;
        }
        if (auto name = symbol_name()) {
            if (*name == ".") return make(Expression::Kind::Dot, start);
            const bool upper = std::all_of(name->begin(), name->end(), [](char ch) {
                return std::isupper(static_cast<unsigned char>(ch)) || ch == '_' ||
                       std::isdigit(static_cast<unsigned char>(ch));
            });
            if ((image_ && peek() == '(') || (!image_ && upper && (peek() == '(' || *name == "SIZEOF_HEADERS"))) {
                return function(std::move(*name), start);
            }
            auto result = make(Expression::Kind::Symbol, start);
            result->name = std::move(*name);
            if (output_expression_ && consume("[")) {
                result->kind = Expression::Kind::Index;
                auto index = expression();
                if (!index || !expect("]")) return nullptr;
                result->operands.push_back(std::move(index));
            }
            return result;
        }
        error(start, "expected an expression");
        return nullptr;
    }

    const SourceFile& file_;
    const std::string& text_;
    Script& script_;
    const std::vector<std::filesystem::path>& search_;
    SourceManager& manager_;
    Diagnostics& diagnostics_;
    unsigned depth_{};
    std::size_t pos_{};
    bool failed_{};
    bool image_{};
    bool output_expression_{};
    bool format_value_{};
};

// Matches `c` against the class at pattern[index], a '['; on a match,
// leaves `index` at the class's closing ']'. A '[' without one is literal.
bool class_match(std::string_view pattern, std::size_t& index, char c) {
    std::size_t at = index + 1;
    bool negate = false;
    if (at < pattern.size() && (pattern[at] == '!' || pattern[at] == '^')) {
        negate = true;
        ++at;
    }
    bool matched = false;
    bool first = true;
    while (at < pattern.size() && (first || pattern[at] != ']')) {
        first = false;
        const char low = pattern[at];
        char high = low;
        if (at + 2 < pattern.size() && pattern[at + 1] == '-' && pattern[at + 2] != ']') {
            high = pattern[at + 2];
            at += 2;
        }
        if (c >= low && c <= high) matched = true;
        ++at;
    }
    if (at >= pattern.size()) return c == '[';
    index = at;
    return matched != negate;
}

} // namespace

bool parse(const SourceFile& file, Script& script,
           const std::vector<std::filesystem::path>& search, SourceManager& manager,
           Diagnostics& diagnostics) {
    Parser parser(file, script, search, manager, diagnostics, 0);
    return parser.run(false);
}

bool resolve_formats(Script& script, std::string_view shipped, SourceManager& manager, Diagnostics& diagnostics) {
    const auto local = script.formats.size();
    if (!local && !script.uses_checksum && script.folds.empty() && !std::ranges::any_of(script.commands, [](const Command& command) {
            const auto* image = std::get_if<Image>(&command);
            return image && image->format == Image::Format::Defined;
        })) return true;
    if (!shipped.empty()) {
        Script library;
        const auto* source = manager.add("<shipped formats>", std::string(shipped));
        if (!parse(*source, library, {}, manager, diagnostics)) return false;
        for (auto& format : library.formats) script.formats.push_back(std::move(format));
        for (auto& fold : library.folds) script.folds.push_back(std::move(fold));
    }
    std::set<std::string_view> algorithms{"crc32", "crc16_modbus", "sum16le"};
    for (const auto& fold : script.folds) {
        if (!algorithms.insert(fold.name).second) {
            diagnostics.error(fold.location, "duplicate checksum algorithm '" + fold.name + "'");
            return false;
        }
    }
    std::map<std::string, const FormatDefinition*> formats;
    for (std::size_t i = local; i < script.formats.size(); ++i) {
        const auto& format = script.formats[i];
        if (!formats.emplace(format.name, &format).second)
            diagnostics.error(format.location, "duplicate shipped format '" + format.name + "'");
    }
    std::set<std::string_view> declared;
    for (std::size_t i = 0; i < local; ++i) {
        const auto& format = script.formats[i];
        const auto& name = format.name;
        if (name == "binary" || name == "elf" || name == "text") {
            diagnostics.error(format.location, "cannot redeclare built-in format '" + name + "'");
            return false;
        }
        auto& previous = formats[name];
        if (!declared.insert(name).second) {
            diagnostics.error(format.location, "duplicate format '" + name + "'");
            return false;
        }
        if (format.replaces != (previous != nullptr)) {
            diagnostics.error(format.location, previous ? "replacing shipped format '" + name + "' requires [[replaces]]"
                                                       : "no shipped format '" + name + "' to replace");
            return false;
        }
        previous = &format;
    }
    for (const auto& format : script.formats) {
        std::set<std::string_view> names;
        for (const auto& table : format.tables) {
            if (!names.insert(table.name).second) {
                diagnostics.error(table.location, "duplicate format table '" + table.name + "'");
                return false;
            }
        }
    }
    std::vector<Command> expanded;
    const FormatDefinition* applied = nullptr;
    for (auto& command : script.commands) {
        if (auto* image = std::get_if<Image>(&command)) {
            if (image->end && applied) {
                expanded.emplace_back(ApplyFormat{});
                for (const auto& section : applied->sections) {
                    auto& copy = std::get<OutputSection>(expanded.emplace_back(section));
                    copy.image = image->name;
                    copy.name = image->name + "." + section.name;
                }
                applied = nullptr;
            } else if (image->format == Image::Format::Defined) {
                applied = formats[image->format_name];
                if (!applied) {
                    diagnostics.error(image->location, "output format '" + image->format_name +
                                                       "' is not supported by the image language yet");
                    return false;
                }
                image->definition = applied;
                const auto named = [](const Arguments& list, std::string_view name) {
                    return std::ranges::any_of(list, [&](const auto& arg) { return arg.first == name; });
                };
                for (const auto& [name, value] : image->arguments) {
                    if (!named(applied->parameters, name)) {
                        diagnostics.error(value->location, "unknown format parameter '" + name + "'");
                        return false;
                    }
                }
                for (const auto& [name, value] : applied->parameters) {
                    const bool text = value && value->kind == Expression::Kind::String;
                    if (const auto it = std::ranges::find(image->arguments, name, &Arguments::value_type::first);
                        it != image->arguments.end()) {
                        if (text && !it->second->quoted) {
                            diagnostics.error(it->second->location, "format parameter '" + name + "' takes a string");
                            return false;
                        }
                        if (text) {
                            if (!decode_string(it->second->name, it->second->location, diagnostics)) return false;
                            it->second->kind = Expression::Kind::String;
                        }
                        continue;
                    }
                    if (!value) {
                        diagnostics.error(image->location, "missing format parameter '" + name + "'");
                        return false;
                    }
                    image->arguments.emplace_back(name, value);
                }
            }
        }
        expanded.push_back(std::move(command));
    }
    script.commands = std::move(expanded);
    return diagnostics.errors() == 0;
}

bool parse_definition(const SourceFile& file, Script& script, SourceManager& manager,
                      Diagnostics& diagnostics) {
    static const std::vector<std::filesystem::path> none;
    Parser parser(file, script, none, manager, diagnostics, 0);
    return parser.definition();
}

bool glob_match(std::string_view pattern, std::string_view text) {
    std::size_t p = 0;
    std::size_t t = 0;
    std::size_t star = std::string_view::npos;
    std::size_t resume = 0;
    while (t < text.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            resume = t;
            continue;
        }
        if (p < pattern.size()) {
            std::size_t next = p;
            bool matched = false;
            if (pattern[p] == '?') {
                matched = true;
            } else if (pattern[p] == '[') {
                matched = class_match(pattern, next, text[t]);
            } else {
                matched = pattern[p] == text[t];
            }
            if (matched) {
                p = next + 1;
                ++t;
                continue;
            }
        }
        if (star == std::string_view::npos) return false;
        p = star + 1;
        t = ++resume;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

} // namespace cross::linker::script
