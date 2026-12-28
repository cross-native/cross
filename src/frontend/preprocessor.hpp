// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "common/source.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cross {

// The written position of text[index] and of the characters after it, up
// to the next run.
struct TextRun {
    std::size_t index{};
    SourceLocation location;
};

struct PreprocessingLine;

struct LineControl {
    unsigned number;
    std::optional<std::string> filename;
};

std::optional<LineControl> parse_line_control(std::string_view operand,
                                            unsigned maximum = 2147483647U);
std::string quote_source_filename(std::string_view name, bool in_comment = false);

class Preprocessor {
public:
    enum class Dialect { Cross, LinkerScript };
    Preprocessor(SourceManager& sources, Diagnostics& diagnostics,
                 const CompilerOptions& options, Dialect dialect = Dialect::Cross);
    std::string process(const std::filesystem::path& input, std::optional<std::string> text = {});
    const std::vector<std::filesystem::path>& dependencies() const { return dependencies_; }
    std::vector<SourceLocation>& output_line_locations() {
        return output_line_locations_;
    }
    std::vector<ColumnOrigin>& output_column_origins() { return output_column_origins_; }

private:
    struct Macro {
        std::string replacement;
        std::vector<std::string> parameters;
        bool function_like{};
        bool variadic{};
    };
    // A function-like macro invocation left open at the end of a line: its
    // name still awaits '(' or its arguments await ')'.
    struct OpenInvocation {
        std::string name;
        bool arguments{};
    };
    // The input character that an expanded one comes from: copied, or the
    // first character of the invocation that produced it.
    struct ExpandedOrigin {
        std::size_t input{};
        bool expansion{};
    };

    // Appends the file's lines, with their positions, and records it as
    // included.
    SourceFile* load_file(const std::filesystem::path& path, std::vector<PreprocessingLine>& lines,
                          std::optional<std::string> text = {});
    // Evaluates conditionals, inserts the files that active #include
    // directives name, and expands macros.
    std::string expand_macros(std::vector<PreprocessingLine> lines);
    static constexpr std::size_t max_include_depth = 200;
    void record_columns(const std::vector<ExpandedOrigin>& origins, SourceLocation location,
                        const std::vector<TextRun>& runs);
    std::filesystem::path find_include(const std::filesystem::path& including,
                                       std::string_view name, bool quoted) const;
    void install_predefined_macros();
    void define_command_line_macros();
    struct Token {
        std::string text;
        bool space{};
        bool identifier{};
        ExpandedOrigin origin;
        std::vector<std::string> hidden;
        bool paste{};
        unsigned presumed_line{};
        const SourceFile* presumed_file{};
    };
    struct MacroScope;
    using MacroTable = std::unordered_map<std::string, Macro>;
    MacroTable::const_iterator find_macro(const std::string& name, const MacroScope& scope) const;
    std::vector<Token> tokenize(std::string_view text) const;
    std::string macro_name_at(std::span<const Token> tokens, std::size_t& at) const;
    std::string directive_macro_name(std::string_view operand) const;
    bool joins_qualified_name(std::string_view line, std::string_view next) const;
    std::vector<Token> expand_tokens(std::vector<Token> tokens, MacroScope& scope, unsigned depth,
                            std::optional<SourceLocation> condition,
                            std::optional<SourceLocation> origin,
                            std::optional<OpenInvocation>* open = nullptr) const;
    std::vector<Token> substitute(const Macro& macro,
                           const std::vector<std::vector<Token>>& arguments,
                           MacroScope& scope, unsigned depth,
                           std::optional<SourceLocation> condition,
                           std::optional<SourceLocation> origin) const;
    std::string expand_text(std::string_view text,
                            MacroScope& scope,
                            std::optional<SourceLocation> condition = {},
                            std::optional<SourceLocation> origin = {},
                            std::optional<OpenInvocation>* open = nullptr,
                            std::vector<ExpandedOrigin>* origins = nullptr,
                            std::span<const TextRun> runs = {}, std::size_t text_offset = 0) const;
    std::string evaluate_query(const CompilerOptions& options, std::string_view name,
                               const std::vector<std::string>& arguments,
                               std::optional<SourceLocation> origin) const;

    SourceManager& sources_;
    Diagnostics& diagnostics_;
    const CompilerOptions& options_;
    Dialect dialect_;
    MacroTable macros_;
    std::unordered_set<std::string> pragma_once_files_;
    std::unordered_set<std::string> already_included_;
    bool include_limit_reached_ = false;
    std::vector<SourceLocation> unterminated_comments_;
    std::vector<SourceLocation> output_line_locations_;
    std::vector<ColumnOrigin> output_column_origins_;
    std::vector<std::filesystem::path> dependencies_;
    std::unordered_set<std::string> dependency_identities_;
};

} // namespace cross
