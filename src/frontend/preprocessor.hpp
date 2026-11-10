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

class Preprocessor {
public:
    Preprocessor(SourceManager& sources, Diagnostics& diagnostics,
                 const CompilerOptions& options);
    std::string process(const std::filesystem::path& input);
    const std::vector<std::filesystem::path>& dependencies() const { return dependencies_; }
    const std::vector<SourceLocation>& output_line_locations() const {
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
    bool load_file(const std::filesystem::path& path, std::vector<std::string>& lines,
                   std::vector<SourceLocation>& locations,
                   std::vector<std::vector<TextRun>>& runs);
    // Evaluates conditionals, inserts the files that active #include
    // directives name, and expands macros.
    std::string expand_macros(std::vector<std::string> lines, const SourceFile* file);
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
    };
    static std::vector<Token> tokenize(std::string_view text);
    std::vector<Token> expand_tokens(std::vector<Token> tokens, unsigned depth,
                            std::optional<SourceLocation> condition,
                            std::optional<SourceLocation> origin,
                            std::optional<OpenInvocation>* open = nullptr) const;
    std::vector<Token> substitute(const Macro& macro,
                           const std::vector<std::vector<Token>>& arguments,
                           unsigned depth,
                           std::optional<SourceLocation> condition,
                           std::optional<SourceLocation> origin) const;
    std::string expand_text(std::string_view text,
                            std::unordered_set<std::string>& disabled,
                            unsigned depth,
                            std::optional<SourceLocation> condition = {},
                            std::optional<SourceLocation> origin = {},
                            std::optional<OpenInvocation>* open = nullptr,
                            std::vector<ExpandedOrigin>* origins = nullptr) const;
    std::string evaluate_query(std::string_view name,
                               const std::vector<std::string>& arguments,
                               std::optional<SourceLocation> origin) const;

    SourceManager& sources_;
    Diagnostics& diagnostics_;
    const CompilerOptions& options_;
    std::unordered_map<std::string, Macro> macros_;
    std::unordered_set<std::string> pragma_once_files_;
    std::unordered_set<std::string> already_included_;
    std::vector<SourceLocation> line_locations_;
    std::vector<std::vector<TextRun>> line_runs_;
    std::vector<SourceLocation> output_line_locations_;
    std::vector<ColumnOrigin> output_column_origins_;
    std::vector<std::filesystem::path> dependencies_;
    std::unordered_set<std::string> dependency_identities_;
};

} // namespace cross
