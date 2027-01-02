// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/options.hpp"

#include "common/incremental_cache.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <sstream>
#include <string_view>
#include <unordered_map>

namespace cross {
namespace {

bool take_value(int argc, char** argv, int& index, std::string_view option,
                std::string& value, Diagnostics& diagnostics) {
    const std::string_view argument = argv[index];
    if (argument.size() > option.size() &&
        argument.substr(0, option.size()) == option) {
        value = std::string(argument.substr(option.size()));
        return true;
    }
    if (index + 1 >= argc) {
        diagnostics.command_error("missing argument to '" +
                                  std::string(option) + "'");
        return false;
    }
    value = argv[++index];
    return true;
}

std::string command_spelling(std::string_view name) {
    if (name.starts_with("f.")) return "-f" + std::string(name.substr(2));
    if (name.starts_with("m.")) return "-m" + std::string(name.substr(2));
    if (name.starts_with("w.")) return "-W" + std::string(name.substr(2));
    return std::string(name);
}

} // namespace

std::size_t edit_distance(std::string_view left, std::string_view right) {
    std::vector<std::size_t> row(right.size() + 1);
    for (std::size_t index = 0; index <= right.size(); ++index) {
        row[index] = index;
    }
    for (std::size_t left_index = 0; left_index < left.size(); ++left_index) {
        std::size_t diagonal = row[0];
        row[0] = left_index + 1;
        for (std::size_t right_index = 0;
             right_index < right.size(); ++right_index) {
            const auto previous = row[right_index + 1];
            row[right_index + 1] = std::min(
                {row[right_index + 1] + 1, row[right_index] + 1,
                 diagonal + (left[left_index] == right[right_index] ? 0U
                                                                    : 1U)});
            diagonal = previous;
        }
    }
    return row.back();
}

namespace {

void add_command_option(CompilerOptions& options, std::string name,
                        OptionValue value, std::string source) {
    options.command_options.push_back(
        {std::move(name), std::move(value), std::move(source)});
}

bool parse_registered_spelling(std::string_view argument,
                               CompilerOptions& options) {
    if (argument.size() <= 2 || argument.front() != '-' ||
        (argument[1] != 'f' && argument[1] != 'm')) {
        return false;
    }
    const char domain = argument[1];
    std::string_view body = argument.substr(2);
    bool value = true;
    if (body.starts_with("no-")) {
        value = false;
        body.remove_prefix(3);
    }
    if (body.empty()) return false;
    const auto equals = body.find('=');
    const auto option_name = body.substr(0, equals);
    if (option_name.empty()) return false;
    const std::string canonical = std::string(1, domain) + "." +
                                  std::string(option_name);
    if (equals == std::string_view::npos) {
        add_command_option(options, canonical, value, std::string(argument));
    } else {
        add_command_option(options, canonical,
                           std::string(body.substr(equals + 1)),
                           std::string(argument));
    }
    return true;
}

// -WNAME and -Wno-NAME set the registered warning option w.NAME, -Werror=NAME
// and -Wno-error=NAME its severity, and -w suppresses every warning. -Wl,
// -Wa, and -Wp, pass options to other programs and are not warnings.
bool parse_warning_spelling(std::string_view argument, CompilerOptions& options,
                            Diagnostics& diagnostics) {
    if (argument == "-w") {
        options.inhibit_warnings = true;
        return true;
    }
    if (argument.size() <= 2 || !argument.starts_with("-W") ||
        argument.find(',') != std::string_view::npos) {
        return false;
    }
    std::string_view body = argument.substr(2);
    bool value = true;
    if (body.starts_with("no-")) {
        value = false;
        body.remove_prefix(3);
    }
    constexpr std::string_view frame = "frame-larger-than=";
    if (body.starts_with(frame) && value) {
        add_command_option(options, "w.frame-larger-than", std::string(body.substr(frame.size())),
                           std::string(argument));
        return true;
    }
    if (body == "frame-larger-than" && !value) {
        add_command_option(options, "w.frame-larger-than", std::uint64_t{UINT32_MAX},
                           std::string(argument));
        return true;
    }
    if (body.starts_with("error=")) {
        const auto name = body.substr(6);
        if (name.empty()) {
            diagnostics.command_error("missing warning name after '" +
                                      std::string(argument) + "'");
            return true;
        }
        options.warning_severities.push_back(
            {std::string(name), value, std::string(argument)});
        // As in GCC, -Werror=NAME also enables the warning.
        if (value) {
            add_command_option(options, "w." + std::string(name), true,
                               std::string(argument));
        }
        return true;
    }
    if (body.empty()) return false;
    if (body.find('=') != std::string_view::npos) {
        diagnostics.command_error("warning option '" + std::string(argument) +
                                  "' takes no value; use -WNAME or -Wno-NAME");
        return true;
    }
    add_command_option(options, "w." + std::string(body), value,
                       std::string(argument));
    return true;
}

bool parse_optimization(std::string_view argument, CompilerOptions& options,
                        Diagnostics& diagnostics) {
    if (argument == "-Ofast") {
        diagnostics.command_error(
            "'-Ofast' is not a Cross preset; use '-O3 -ffast-math'");
        return true;
    }
    if (argument == "-O") {
        options.optimization = "O1";
    } else if (argument == "-O0" || argument == "-Og" ||
               argument == "-O1" || argument == "-O2" ||
               argument == "-O3" || argument == "-Os" ||
               argument == "-Oz") {
        options.optimization = std::string(argument.substr(1));
    } else if (argument.starts_with("-O=")) {
        if (argument.size() == 3) {
            diagnostics.command_error("missing optimization name after '-O='");
            return true;
        }
        options.optimization = std::string(argument.substr(3));
    } else {
        return false;
    }
    options.optimization_explicit = true;
    return true;
}

bool common_option(int argc, char** argv, int& index, CompilerOptions& options,
                   Diagnostics& diagnostics) {
    const std::string_view argument = argv[index];
    std::string value;
    if (argument == "--help") { options.show_help = true; return true; }
    if (argument == "--version") { options.show_version = true; return true; }
    if (argument == "-v") { options.verbose = true; return true; }
    if (argument == "-save-temps") { options.save_temps = true; return true; }
    if (parse_optimization(argument, options, diagnostics)) return true;
    if (argument == "-M" || argument == "-MM" ||
        argument == "-MD" || argument == "-MMD") {
        options.dependency_mode =
            argument == "-M" || argument == "-MM"
                ? DependencyMode::Only : DependencyMode::Alongside;
        return true;
    }
    if (argument == "-MP") {
        options.dependency_phony_targets = true;
        return true;
    }
    if (argument == "-MF" || argument.starts_with("-MF")) {
        if (!take_value(argc, argv, index, "-MF", value, diagnostics)) return true;
        options.dependency_file = value;
        return true;
    }
    if (argument == "-MT" || argument.starts_with("-MT") ||
        argument == "-MQ" || argument.starts_with("-MQ")) {
        const std::string_view prefix = argument.starts_with("-MQ") ? "-MQ" : "-MT";
        if (!take_value(argc, argv, index, prefix, value, diagnostics)) return true;
        options.dependency_targets.push_back({std::move(value),
                                              prefix == std::string_view("-MQ")});
        return true;
    }
    if (argument == "-o" || argument.starts_with("-o")) {
        if (!take_value(argc, argv, index, "-o", value, diagnostics)) return true;
        options.output = value;
        return true;
    }
    if (argument == "-target" || argument.starts_with("-target=")) {
        const auto prefix = argument.starts_with("-target=")
                                ? "-target=" : "-target";
        if (!take_value(argc, argv, index, prefix, value, diagnostics)) return true;
        options.target = value;
        options.target_explicit = true;
        return true;
    }
    if (argument == "-marm") {
        add_command_option(options, "m.thumb", false, std::string(argument));
        return true;
    }
    if (argument == "-march" || argument.starts_with("-march=")) {
        const auto prefix = argument.starts_with("-march=")
                                ? "-march=" : "-march";
        if (!take_value(argc, argv, index, prefix, value, diagnostics)) return true;
        add_command_option(options, "m.arch", value,
                           "-march=" + value);
        return true;
    }
    if (argument == "-mtune" || argument.starts_with("-mtune=")) {
        const auto prefix = argument.starts_with("-mtune=")
                                ? "-mtune=" : "-mtune";
        if (!take_value(argc, argv, index, prefix, value, diagnostics)) return true;
        add_command_option(options, "m.tune", value,
                           "-mtune=" + value);
        return true;
    }
    if (argument == "-mabi" || argument.starts_with("-mabi=")) {
        const auto prefix = argument.starts_with("-mabi=")
                                ? "-mabi=" : "-mabi";
        if (!take_value(argc, argv, index, prefix, value, diagnostics)) return true;
        options.abi = value;
        options.abi_explicit = true;
        return true;
    }
    if (argument == "-mmangling" || argument.starts_with("-mmangling=")) {
        const auto prefix = argument.starts_with("-mmangling=")
                                ? "-mmangling=" : "-mmangling";
        if (!take_value(argc, argv, index, prefix, value, diagnostics)) return true;
        options.mangling = value;
        options.mangling_explicit = true;
        return true;
    }
    if (argument == "-mprofile" || argument.starts_with("-mprofile=")) {
        const auto prefix = argument.starts_with("-mprofile=")
                                ? "-mprofile=" : "-mprofile";
        if (!take_value(argc, argv, index, prefix, value, diagnostics)) return true;
        options.profile = value;
        options.profile_explicit = true;
        return true;
    }
    if (argument == "--model-path" ||
        argument.starts_with("--model-path=")) {
        const auto prefix = argument.starts_with("--model-path=")
                                ? "--model-path=" : "--model-path";
        if (!take_value(argc, argv, index, prefix, value, diagnostics)) return true;
        options.model_paths.emplace_back(value);
        return true;
    }
    if (argument == "--model" || argument.starts_with("--model=")) {
        const auto prefix = argument.starts_with("--model=")
                                ? "--model=" : "--model";
        if (!take_value(argc, argv, index, prefix, value, diagnostics)) return true;
        options.model_files.emplace_back(value);
        return true;
    }
    if (argument.starts_with("-ffixed-")) {
        options.fixed_registers.emplace_back(argument.substr(8));
        return true;
    }
    if (parse_warning_spelling(argument, options, diagnostics)) return true;
    if (parse_registered_spelling(argument, options)) return true;
    if (argument == "-I" || argument.starts_with("-I")) {
        if (!take_value(argc, argv, index, "-I", value, diagnostics)) return true;
        options.include_paths.emplace_back(value);
        return true;
    }
    if (argument == "-isystem" || argument.starts_with("-isystem")) {
        if (!take_value(argc, argv, index, "-isystem", value, diagnostics)) return true;
        options.system_include_paths.emplace_back(value);
        return true;
    }
    if (argument == "-include" || argument == "-imacros") {
        if (!take_value(argc, argv, index, argument, value, diagnostics)) return true;
        (argument == "-include" ? options.forced_includes : options.macro_includes)
            .emplace_back(value);
        return true;
    }
    if (argument == "-D" || argument.starts_with("-D")) {
        if (!take_value(argc, argv, index, "-D", value, diagnostics)) return true;
        options.macro_options.push_back({value, false});
        return true;
    }
    if (argument == "-U" || argument.starts_with("-U")) {
        if (!take_value(argc, argv, index, "-U", value, diagnostics)) return true;
        options.macro_options.push_back({value, true});
        return true;
    }
    return false;
}

std::optional<OptionValue> coerce_value(const OptionDefinition& definition,
                                        const OptionValue& input,
                                        std::string& reason) {
    switch (definition.kind) {
    case OptionValueKind::Boolean:
        if (const auto* value = std::get_if<bool>(&input)) return *value;
        reason = definition.name.starts_with("w.")
            ? "expects a -W/-Wno spelling"
            : "expects a boolean -f/-fno or -m/-mno spelling";
        return std::nullopt;
    case OptionValueKind::Unsigned: {
        std::uint64_t value{};
        if (const auto* integer = std::get_if<std::uint64_t>(&input)) {
            value = *integer;
        } else if (const auto* flag = std::get_if<bool>(&input)) {
            const auto* policy =
                std::get_if<std::uint64_t>(&definition.default_value);
            // An option that is unset by default can be unset again.
            if (!*flag && !policy) return OptionValue{false};
            value = *flag ? (policy ? *policy : 1U) : 0U;
        } else if (const auto* text = std::get_if<std::string>(&input)) {
            const auto parsed = std::from_chars(
                text->data(), text->data() + text->size(), value);
            if (text->empty() || parsed.ec != std::errc{} ||
                parsed.ptr != text->data() + text->size()) {
                reason = "expects an unsigned integer value";
                return std::nullopt;
            }
        } else {
            reason = "expects an unsigned integer value";
            return std::nullopt;
        }
        if (value < definition.minimum || value > definition.maximum) {
            reason = "must be between " + std::to_string(definition.minimum) +
                     " and " + std::to_string(definition.maximum);
            return std::nullopt;
        }
        return value;
    }
    case OptionValueKind::Enumeration:
    case OptionValueKind::Text: {
        if (definition.name == "f.merge-functions")
            if (const auto* flag = std::get_if<bool>(&input))
                return std::string(*flag ? "proven" : "off");
        const auto* value = std::get_if<std::string>(&input);
        if (!value) {
            reason = "expects a value after '='";
            return std::nullopt;
        }
        if (definition.kind == OptionValueKind::Enumeration &&
            std::find(definition.allowed_values.begin(),
                      definition.allowed_values.end(), *value) ==
                definition.allowed_values.end()) {
            reason = "expects one of: ";
            for (std::size_t index = 0;
                 index < definition.allowed_values.size(); ++index) {
                if (index != 0) reason += ", ";
                reason += definition.allowed_values[index];
            }
            return std::nullopt;
        }
        return *value;
    }
    }
    reason = "has an invalid registered type";
    return std::nullopt;
}

// The NAME and VALUE of an argument NAME=VALUE whose NAME is an identifier,
// as in the cc input app=a.x and the output -o table=table.h.
std::optional<std::pair<std::string_view, std::string_view>> named_argument(
    std::string_view argument) {
    const auto equals = argument.find('=');
    if (equals == 0 || equals == std::string_view::npos) return std::nullopt;
    const auto name = argument.substr(0, equals);
    const auto identifier = [](char ch, bool first) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' ||
               (!first && ch >= '0' && ch <= '9');
    };
    for (std::size_t index = 0; index < name.size(); ++index)
        if (!identifier(name[index], index == 0)) return std::nullopt;
    return std::pair{name, argument.substr(equals + 1)};
}

// The arguments of a response file in GCC's syntax (libiberty's buildargv):
// whitespace separates them, quotes group, and a backslash escapes the next
// character outside quotes and `$`, `` ` ``, `"`, `\`, or a newline inside
// double quotes; a backslash-newline continues the argument.
std::vector<std::string> response_arguments(std::string_view text) {
    std::vector<std::string> result;
    const auto space = [](char ch) {
        return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f';
    };
    std::size_t at = 0;
    while (true) {
        while (at < text.size() && space(text[at])) ++at;
        if (at == text.size()) return result;
        std::string argument;
        char quote = 0;
        for (; at < text.size() && (quote || !space(text[at])); ++at) {
            const char ch = text[at];
            const bool escapes = ch == '\\' && at + 1 < text.size() &&
                (quote == 0 || (quote == '"' &&
                 std::string_view("$`\"\\\n").find(text[at + 1]) != std::string_view::npos));
            if (escapes) {
                if (text[++at] != '\n') argument += text[at];
            } else if (quote && ch == quote) {
                quote = 0;
            } else if (!quote && (ch == '\'' || ch == '"')) {
                quote = ch;
            } else {
                argument += ch;
            }
        }
        result.push_back(std::move(argument));
    }
}

// One command-line argument after response files are expanded. An entry of
// a NAME=@FILE response file is an input or an option of group NAME.
struct ExpandedArgument {
    std::string text;
    std::optional<std::string> group;
};

bool expand_response_files(const std::vector<std::string>& arguments,
                           const std::optional<std::string>& group,
                           std::vector<std::filesystem::path>& open,
                           std::vector<ExpandedArgument>& result,
                           CompilerOptions& options, Diagnostics& diagnostics) {
    for (const auto& argument : arguments) {
        std::string_view file;
        std::optional<std::string> file_group = group;
        if (argument.starts_with('@')) {
            file = std::string_view(argument).substr(1);
        } else if (const auto named = named_argument(argument);
                   !group && named && named->second.starts_with('@')) {
            file = named->second.substr(1);
            file_group = std::string(named->first);
        } else {
            result.push_back({argument, group});
            continue;
        }
        // Paths are relative to the working directory, as in GCC.
        const std::filesystem::path path(file);
        std::error_code error;
        const auto identity = std::filesystem::weakly_canonical(path, error);
        if (std::find(open.begin(), open.end(), identity) != open.end()) {
            diagnostics.command_error("response file '" + path.string() + "' includes itself");
            return false;
        }
        std::ifstream input(path, std::ios::binary);
        std::ostringstream text;
        text << input.rdbuf();
        if (!input || std::filesystem::is_directory(path, error)) {
            diagnostics.command_error("cannot read response file '" + path.string() + "'");
            return false;
        }
        options.response_files.push_back(path);
        open.push_back(identity);
        const bool expanded = expand_response_files(response_arguments(text.str()),
            file_group, open, result, options, diagnostics);
        open.pop_back();
        if (!expanded) return false;
    }
    return true;
}

} // namespace

std::optional<OptionValue> checked_option_value(
    const OptionDefinition& definition, const OptionValue& value,
    std::string& reason) {
    auto result = coerce_value(definition, value, reason);
    if (result && (definition.name == "f.align-functions" ||
                   definition.name == "f.align-loops")) {
        const auto alignment = std::get<std::uint64_t>(*result);
        if (alignment != 0 && (alignment & (alignment - 1U)) != 0) {
            reason = "alignment must be zero or a power of two";
            return std::nullopt;
        }
    }
    if (result && definition.name == "f.file-prefix-map" &&
        std::get<std::string>(*result).find('=') == std::string::npos) {
        reason = "expects OLD=NEW";
        return std::nullopt;
    }
    return result;
}

// The warning options: the groups, then the warnings. Group membership
// uses GCC's C front end as a guide.
static std::vector<OptionDefinition> with_warning_options(std::vector<OptionDefinition> result) {
    const auto group = [&](std::string name, std::string description,
                           std::vector<std::vector<std::string>> enabled_by = {}) {
        result.push_back({"w." + std::move(name), {}, OptionValueKind::Boolean, false, {},
                          0, 0, OptionCategory::Warning, false,
                          OptionImplementation::Implemented, std::move(description),
                          std::move(enabled_by)});
    };
    group("all", "enable -Wunused, -Warray-bounds, -Wformat, -Wreturn-type, -Wuninitialized, and "
                 "-Wmaybe-uninitialized");
    group("extra", "enable -Wcast-function-type, -Wimplicit-fallthrough, -Wmissing-field-initializers, "
                   "-Wsign-compare, -Wuninitialized, and, with -Wunused, -Wunused-parameter");
    group("unused", "enable every -Wunused- warning", {{"w.all"}});
    group("error", "make every warning an error");
    group("fatal-errors", "stop at the first error, including a promoted warning");
    const std::unordered_map<std::string_view, std::vector<std::vector<std::string>>> enabled_by{
        {"array-bounds", {{"w.all"}}},
        {"cast-function-type", {{"w.extra"}}},
        {"float-conversion", {{"w.conversion"}}},
        {"format", {{"w.all"}}},
        {"implicit-fallthrough", {{"w.extra"}}},
        {"maybe-uninitialized", {{"w.uninitialized"}}},
        {"missing-field-initializers", {{"w.extra"}}},
        {"return-type", {{"w.all"}}},
        {"sign-compare", {{"w.extra"}}},
        {"sign-conversion", {{"w.conversion"}}},
        {"uninitialized", {{"w.all"}, {"w.extra"}}},
        {"unused-but-set-variable", {{"w.unused"}}},
        {"unused-function", {{"w.unused"}}},
        {"unused-parameter", {{"w.unused", "w.extra"}}},
        {"unused-variable", {{"w.unused"}}},
    };
    for (const auto& warning : warning_table()) {
        const auto found = enabled_by.find(warning.name);
        result.push_back({"w." + std::string(warning.name), {}, OptionValueKind::Boolean,
                          warning.enabled_by_default, {}, 0, 0, OptionCategory::Warning,
                          false, OptionImplementation::Implemented,
                          std::string(warning.description),
                          found == enabled_by.end() ? std::vector<std::vector<std::string>>{}
                                                    : found->second});
    }
    return result;
}

std::span<const OptionDefinition> common_option_definitions() {
    static const std::vector<OptionDefinition> definitions = with_warning_options({
        {"f.optimize-for", {}, OptionValueKind::Enumeration,
         std::string("debug"), {"debug", "speed", "size", "minimum-size"},
         0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "profitability objective"},
        {"f.ccp-rounds", {}, OptionValueKind::Unsigned,
         std::uint64_t{1}, {}, 1, 16, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "constant-propagation fixed-point rounds"},
        {"f.if-conversion-limit", {}, OptionValueKind::Unsigned,
         std::uint64_t{6}, {}, 0, 1024, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "maximum ordinary MIR cost speculated by if-conversion"},
        {"f.if-conversion-memory-limit", {}, OptionValueKind::Unsigned,
         std::uint64_t{12}, {}, 0, 1024, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "maximum MIR cost speculated for an unpredictable memory condition"},
        {"f.unroll-factor", {}, OptionValueKind::Unsigned,
         std::uint64_t{2}, {}, 1, 16, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "maximum target-independent loop unroll factor"},
        {"f.peel-limit", {}, OptionValueKind::Unsigned,
         std::uint64_t{0}, {}, 0, 4096, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "maximum MIR operations the copies of a completely peeled loop keep"},
        {"f.peel-times", {}, OptionValueKind::Unsigned,
         std::uint64_t{16}, {}, 0, 4096, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "maximum passes of a completely peeled loop"},
        {"f.size-loop-growth", {}, OptionValueKind::Unsigned,
         std::uint64_t{0}, {}, 0, 64, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "under a size goal, the most instructions a pointer recurrence may "
         "add for each instruction it saves in every pass of its loop"},
        {"f.vector-loop-growth", {}, OptionValueKind::Unsigned,
         std::uint64_t{96}, {}, 0, 4096, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "maximum estimated extra instructions for one vectorized map"},
        {"f.vector-max-alias-checks", {}, OptionValueKind::Unsigned,
         std::uint64_t{4}, {}, 0, 64, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "maximum runtime dependence checks for one vectorized map"},
        {"f.vect-cost-model", {}, OptionValueKind::Enumeration,
         std::string{"dynamic"}, {"dynamic", "very-cheap"}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "allow profitable runtime checks and tails or require exact maps"},
        {"f.vector-interleave", {}, OptionValueKind::Unsigned,
         std::uint64_t{2}, {}, 1, 16, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "maximum vectors per iteration of a packed reduction or store loop"},
        {"f.tree-ccp", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "constant folding, constant-object reads, and conditional "
         "constant replacement"},
        {"f.fold-constant-additions", {}, OptionValueKind::Boolean, true, {},
         0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "combine constant additions and subtractions in integer and pointer values"},
        {"f.tree-bit-ccp", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "propagate integer known bits and narrow compatible memory reads"},
        {"f.tree-copy-prop", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "SSA copy and trivial phi propagation"},
        {"f.tree-dce", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "dead SSA value elimination"},
        {"f.tree-dse", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "dead local-slot store elimination"},
        {"f.tree-fre", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "redundant expression and load elimination over the dominator tree"},
        {"f.tree-pre", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "keep loop-invariant loads that only some paths of a loop may write "
         "in registers, loading them again after those paths"},
        {"f.tree-sra", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "copy records in register-wide units instead of through temporaries"},
        {"f.tree-tail-merge", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "factor profitable common SSA tails before machine selection"},
        {"f.tree-sink", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "move pure values and loads toward their uses, to blocks that run "
         "on fewer paths"},
        {"f.thread-jumps", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "move branches on the truth of phis into the blocks that pass "
         "their values, fold branches that dominating conditions decide, "
         "and bypass branches that value ranges decide on a path"},
        {"f.thread-jumps-limit", {}, OptionValueKind::Unsigned,
         std::uint64_t{0}, {}, 0, 1024, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "maximum MIR operations copied to bypass the branches a path decides"},
        {"f.tree-cfg-cleanup", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "remove forwarding blocks and repair value/effect SSA"},
        {"f.ivopts", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "coalesce equivalent loop induction variables"},
        {"f.move-loop-invariants", {}, OptionValueKind::Boolean, false, {},
         0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "hoist proven nontrapping loop-invariant values and loads of memory "
         "the loop does not write, and sink stores to fixed locations to loop exits"},
        {"f.unroll-loops", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "unroll target-independent loops when legality and profitability are proven"},
        {"f.unroll-register-pressure", {}, OptionValueKind::Boolean, false,
         {}, 0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "limit loop unrolling to the target register banks"},
        {"f.loop-bounds-from-extents", {}, OptionValueKind::Boolean, false,
         {}, 0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "bound a loop's trip count by an access in it to an object of known "
         "extent, since an access past the extent is undefined"},
        {"f.peel-loops", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "replace loops whose trip count is a known constant, or bounded by "
         "an object they access, with copies of their bodies"},
        {"f.optimize-crc", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "replace proven cyclic redundancy checks with costed register or table updates"},
        {"f.tree-reassoc", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "rebalance legal associative SSA expressions and combine range tests "
         "under target cost policy"},
        {"f.tree-slsr", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "replace profitable unsigned constant multiplies with shifts and adds"},
        {"f.div-by-constant", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "replace profitable integer division and remainder by a constant "
         "with multiplication, shifts, and adds, and floating division by a "
         "power of two with multiplication"},
        {"f.tree-loop-distribute-patterns", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "replace short consecutive stores in counted loops with inline fills"},
        {"f.tree-loop-rotate", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "rotate legal guarded loops to a bottom continuation test"},
        {"f.tree-loop-vectorize", {}, OptionValueKind::Boolean, false, {},
         0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Partial,
         "vectorize legal counted loops using target-registered vectors"},
        {"f.tree-early-exit-vectorize", {}, OptionValueKind::Boolean, false,
         {}, 0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Partial,
         "vectorize legal loops with an observable early exit"},
        {"f.tree-slp-vectorize", {}, OptionValueKind::Boolean, false, {}, 0,
         0, OptionCategory::Optimization, true,
         OptionImplementation::Partial,
         "vectorize legal isomorphic straight-line operations"},
        {"f.if-conversion", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "replace profitable control diamonds with data selection"},
        {"f.share-operations", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "share long software operations in private functions"},
        {"f.wide-digit-division", {}, OptionValueKind::Boolean, false, {}, 0,
         0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "use hardware divide or leading zero counts for wide division"},
        {"f.expensive-optimizations", {}, OptionValueKind::Boolean, false,
         {}, 0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "permit compile-time-intensive profitable machine transforms"},
        {"f.machine-combine", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "combine selected scalar and immediate machine operations"},
        {"f.vector-combine", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "combine and hoist selected vector operations"},
        {"f.machine-cse", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "eliminate redundant pure Machine IR expressions"},
        {"f.machine-load-cse", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "eliminate redundant nonvolatile Machine IR loads"},
        {"f.machine-dce", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "eliminate dead side-effect-free Machine IR definitions"},
        {"f.compare-branch-fusion", {}, OptionValueKind::Boolean, false, {},
         0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Partial,
         "fuse selected comparisons with conditional branches"},
        {"f.compare-select-fusion", {}, OptionValueKind::Boolean, false, {},
         0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Partial,
         "fuse selected comparisons with data selections"},
        {"f.store-merging", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "join accesses of consecutive pieces of memory into wider ones"},
        {"f.tree-switch-conversion", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "replace constant-result dispatches with value tables or arithmetic"},
        {"f.bit-tests", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "test membership in word-sized sets of cases"},
        {"f.jump-tables", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "permit profitable dense machine jump tables"},
        {"f.combine-addresses", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "fold compatible address calculations into memory operations"},
        {"f.fold-frame-offsets", {}, OptionValueKind::Boolean, true, {},
         0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "combine constant offsets with stack addresses after frame layout"},
        {"f.fold-memory-operands", {}, OptionValueKind::Boolean, false, {},
         0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Partial,
         "fold SSA producers and consumers into target memory operands"},
        {"f.asm-clocks", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::CodeGeneration, false, OptionImplementation::Partial,
         "annotate assembly with estimated issue clocks on scheduled CPUs"},
        {"f.schedule-insns", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "schedule instructions within machine basic blocks"},
        {"f.schedule-insns2", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "schedule safe instructions across machine block boundaries"},
        {"f.modulo-sched", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "overlap the passes of innermost loops (RSP)"},
        {"f.delayed-branch", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "fill eligible branch, call, and return delay slots (MIPS)"},
        {"f.rename-registers", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "rename registers after allocation for the second schedule (MIPS)"},
        {"f.reorder-blocks", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "lay out machine blocks along profitable control-flow traces"},
        {"f.reorder-blocks-and-partition", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "move blocks a sample profile shows never ran to a cold part of their function"},
        {"f.crossjumping", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "merge identical allocated machine tails and blocks"},
        {"f.register-allocation", {}, OptionValueKind::Boolean, false, {},
         0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Partial,
         "assign eligible virtual values to target registers"},
        {"f.rematerialize", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "rematerialize cheap values instead of retaining spill homes"},
        {"f.spill-to-registers", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "home values that get no register of their bank in free registers of another bank (MIPS)"},
        {"f.optimize-sibling-calls", {}, OptionValueKind::Boolean, false, {},
         0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Partial,
         "replace compatible terminal calls with sibling jumps"},
        {"f.cprop-registers", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "propagate compatible physical-register copies after allocation"},
        {"f.peephole2", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "apply verified target machine peepholes"},
        {"f.inline", {}, OptionValueKind::Boolean, true,
         {}, 0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented, "permit discretionary inlining"},
        {"f.inline-functions-called-once", {}, OptionValueKind::Boolean, false,
         {}, 0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented, "inline removable single-call functions"},
        {"f.inline-functions", {}, OptionValueKind::Boolean, false,
         {}, 0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented, "managed-function inlining"},
        {"f.partial-inlining", {}, OptionValueKind::Boolean, false,
         {}, 0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented, "inline guarded returns of managed functions"},
        {"f.inline-limit", {}, OptionValueKind::Unsigned, std::uint64_t{36},
         {}, 0, 1048576, OptionCategory::Optimization, true,
         OptionImplementation::Implemented, "estimated instructions of an inlined callee"},
        {"f.inline-growth-outside-loops", {}, OptionValueKind::Unsigned,
         std::uint64_t{1048576}, {}, 0, 1048576, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "estimated instructions inlining may add at a call outside every loop"},
        {"f.inline-callee-growth", {}, OptionValueKind::Unsigned,
         std::uint64_t{0}, {}, 0, 1048576, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "estimated instructions inlining a callee at all its calls outside loops may add"},
        {"f.inline-large-function", {}, OptionValueKind::Unsigned,
         std::uint64_t{1048576}, {}, 1, 1048576, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "estimated instructions above which a caller pays more for inlining"},
        {"f.inline-once-insns", {}, OptionValueKind::Unsigned,
         std::uint64_t{2700}, {}, 0, 1048576, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "estimated result size above which called-once inlining limits growth"},
        {"f.inline-once-growth", {}, OptionValueKind::Unsigned,
         std::uint64_t{100}, {}, 0, 1048576, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "maximum percentage growth of a large caller in called-once inlining"},
        {"f.inline-hot-limit", {}, OptionValueKind::Unsigned,
         std::uint64_t{0}, {}, 0, 1048576, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "estimated instructions of a callee inlined at a call that a sample profile shows hot"},
        {"f.large-unit-insns", {}, OptionValueKind::Unsigned,
         std::uint64_t{4096}, {}, 0, 1048576, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "minimum group instruction estimate for percentage growth budgets"},
        {"f.inline-unit-growth", {}, OptionValueKind::Unsigned,
         false, {}, 0, 10000, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "estimated group growth percentage for ordinary and hot inlining"},
        {"f.inline-group-growth", {}, OptionValueKind::Unsigned,
         false, {}, 0, ~std::uint64_t{}, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "function-code growth budget in bytes for ordinary and hot inlining in one compilation group"},
        {"f.inline-group-seed", {}, OptionValueKind::Unsigned,
         false, {}, 0, ~std::uint64_t{}, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "initial estimated allowance to check against the group growth budget"},
        {"f.inline-group-allowance", {}, OptionValueKind::Unsigned,
         false, {}, 0, ~std::uint64_t{}, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "estimated growth allowance used instead of fitting the group growth budget"},
        {"f.inline-cold-ws-permille", {}, OptionValueKind::Unsigned,
         std::uint64_t{0}, {}, 0, 1000, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "sample working set in permille outside which inlining may not grow the caller"},
        {"f.omit-frame-pointer", {}, OptionValueKind::Boolean, false, {}, 0,
         0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "permit target frame-pointer elimination"},
        {"f.align-functions", {}, OptionValueKind::Unsigned,
         std::uint64_t{0}, {}, 0, 65536, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "function alignment in bytes; zero selects target policy"},
        {"f.align-loops", {}, OptionValueKind::Unsigned,
         std::uint64_t{16}, {}, 0, 65536, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "hot loop-header alignment in bytes; zero disables padding"},
        {"f.ipa-ra", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "direct-call clobber narrowing for bodies no other definition replaces"},
        {"f.ipa-vrp", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "integer argument and result ranges of private direct calls"},
        {"f.ipa-pure-const", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Partial,
         "managed-function purity and removability inference"},
        {"f.code-hoisting", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "move pure expressions that every successor of a branch computes "
         "into the branch"},
        {"f.ipa-modref", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "what calls of group functions may write and which pointer arguments "
         "they keep, for memory forwarding and loop-invariant loads"},
        {"f.strict-aliasing", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "assume that a load does not read what a store of a type that the "
         "effective-type rules keep apart wrote"},
        {"f.ipa-reference-addressable", {}, OptionValueKind::Boolean, false,
         {}, 0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "remove internal objects that no emitted code reads, with their "
         "stores"},
        {"f.private-abi", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "private parameter and result placement"},
        {"f.ipa-cp-clone", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "constant-argument call specialization"},
        {"f.ipa-cp-unit-growth", {}, OptionValueKind::Unsigned,
         std::uint64_t{10}, {}, 0, 10000, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "estimated group growth percentage for constant specialization"},
        {"f.ipa-cp-function-growth", {}, OptionValueKind::Unsigned,
         std::uint64_t{100}, {}, 0, 10000, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "estimated growth percentage per function for constant specialization"},
        {"f.eval-calls", {}, OptionValueKind::Boolean, true, {}, 0, 0,
         OptionCategory::Semantic, false, OptionImplementation::Implemented,
         "opportunistic translation-time call evaluation"},
        {"f.eval-byte-limit", {}, OptionValueKind::Unsigned,
         std::uint64_t{16 * 1024 * 1024}, {}, 0, 1024 * 1024 * 1024,
         OptionCategory::Semantic, false, OptionImplementation::Implemented,
         "maximum bytes in one translation-time sequence or buffer"},
        {"f.eval-memory-limit", {}, OptionValueKind::Unsigned,
         std::uint64_t{64 * 1024 * 1024}, {}, 0, 1024 * 1024 * 1024,
         OptionCategory::Semantic, false, OptionImplementation::Implemented,
         "cumulative translation-time meta memory per evaluation"},
        {"f.eval-step-limit", {}, OptionValueKind::Unsigned,
         std::uint64_t{1000000}, {}, 1, std::numeric_limits<std::uint64_t>::max(),
         OptionCategory::Semantic, false, OptionImplementation::Implemented,
         "maximum evaluator instructions per evaluation"},
        {"f.eval-opportunistic-step-limit", {}, OptionValueKind::Unsigned,
         std::uint64_t{100000}, {}, 1, std::numeric_limits<std::uint64_t>::max(),
         OptionCategory::Semantic, false, OptionImplementation::Implemented,
         "maximum evaluator instructions per opportunistic evaluation"},
        {"f.eval-depth-limit", {}, OptionValueKind::Unsigned,
         std::uint64_t{256}, {}, 1, 512,
         OptionCategory::Semantic, false, OptionImplementation::Implemented,
         "maximum evaluator call depth"},
        {"f.check-machine-writes", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::CodeGeneration, false, OptionImplementation::Implemented,
         "audit AArch64 emitted register writes against Machine IR"},
        {"f.whole-program", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::CodeGeneration, false, OptionImplementation::Implemented,
         "internalize global definitions that have no external references"},
        {"f.incremental-cache", {}, OptionValueKind::Text, std::string(), {}, 0, 0,
         OptionCategory::CodeGeneration, false, OptionImplementation::Implemented,
         "directory for reusable whole-program native function results"},
        {"f.incremental-cache-size", {}, OptionValueKind::Unsigned,
         incremental::default_size, {}, 0, UINT64_MAX,
         OptionCategory::CodeGeneration, false, OptionImplementation::Implemented,
         "byte limit for reusable whole-program compilation results"},
        {"f.whole-program-exports", {}, OptionValueKind::Text, std::string(), {}, 0, 0,
         OptionCategory::CodeGeneration, false, OptionImplementation::Implemented,
         "read link names to preserve under -fwhole-program"},
        {"f.mark-cross-object", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::CodeGeneration, false, OptionImplementation::Implemented,
         "mark ELF output as Cross-compiled for linker export discovery"},
        {"f.emit-source-names", {}, OptionValueKind::Boolean, true, {}, 0, 0,
         OptionCategory::CodeGeneration, false, OptionImplementation::Implemented,
         "record differing source names in ELF assembly and objects"},
        {"f.operation-section", {}, OptionValueKind::Text, std::string(), {}, 0, 0,
         OptionCategory::CodeGeneration, false, OptionImplementation::Implemented,
         "place shared software operations in this section"},
        {"f.function-sections", {}, OptionValueKind::Boolean, false, {}, 0,
         0, OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented, "one section per function"},
        {"f.merge-frames", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "align small restore areas for function tail sharing"},
        {"f.merge-function-tails", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "share final instruction sequences across functions"},
        {"f.merge-functions", {}, OptionValueKind::Enumeration, std::string("off"),
         {"off", "proven", "all"}, 0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented, "share equal function bodies under the selected address policy"},
        {"f.merge-constants", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "share identical strings and emit mergeable ELF literal pools"},
        {"f.data-sections", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented, "one section per data object"},
        {"f.pic", {"f.PIC"}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented,
         "position-independent code and data references"},
        {"f.pie", {"f.PIE"}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented,
         "position-independent executable code generation"},
        {"f.plt", {}, OptionValueKind::Boolean, true, {}, 0, 0,
         OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented,
         "permit ELF procedure-linkage-table calls"},
        {"f.visibility", {}, OptionValueKind::Enumeration,
         std::string("default"), {"default", "hidden", "internal", "protected"},
         0, 0, OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented,
         "default visibility of public definitions"},
        {"f.semantic-interposition", {}, OptionValueKind::Boolean, true, {},
         0, 0, OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented,
         "preserve ELF interposition of default-visible public definitions"},
        {"f.direct-access-external-data", {}, OptionValueKind::Boolean,
         false, {}, 0, 0, OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented,
         "permit direct references to externally visible data"},
        {"f.elide-noreturn-saves", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "omit incoming register saves for changes confined to non-returning paths"},
        {"f.profile-sample-use", {}, OptionValueKind::Text, std::string(), {}, 0, 0,
         OptionCategory::Optimization, false, OptionImplementation::Implemented,
         "read counts from a line or Cross probe sample profile"},
        {"f.profile-sample-capture", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::CodeGeneration, false, OptionImplementation::Implemented,
         "emit the non-allocated ELF sample probe map"},
        {"f.profile-sample-module", {}, OptionValueKind::Text, std::string(), {}, 0, 0,
         OptionCategory::CodeGeneration, false, OptionImplementation::Implemented,
         "name the module for local sample probe identities"},
        {"f.shrink-wrap", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "set up the frame and callee saves only on paths that need them"},
        {"f.shrink-wrap-separate", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Optimization, true, OptionImplementation::Implemented,
         "save each preserved register only around the code that needs it"},
        {"f.stack-reuse", {}, OptionValueKind::Enumeration, std::string("all"),
         {"all", "named_vars", "none"}, 0, 0, OptionCategory::Optimization, true,
         OptionImplementation::Implemented,
         "share frame storage between automatic objects whose lifetimes are disjoint"},
        {"f.unwind-format", {}, OptionValueKind::Text, std::string(), {}, 0, 0,
         OptionCategory::CodeGeneration, false, OptionImplementation::Implemented,
         "select the model entry for unwind tables"},
        {"f.unwind-model", {}, OptionValueKind::Enumeration, std::string("none"),
         {"none", "platform"}, 0, 0, OptionCategory::Semantic, false,
         OptionImplementation::Implemented, "select whether frame unwinding is observable"},
        {"f.unwind-tables", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented,
         "emit target unwind records"},
        {"f.asynchronous-unwind-tables", {}, OptionValueKind::Boolean, false,
         {}, 0, 0, OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented,
         "emit unwind records valid at asynchronous instruction boundaries"},
        {"f.fast-math", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Semantic, false, OptionImplementation::Partial,
         "compound relaxed floating-point policy without hidden calls"},
        {"f.fp-contract", {}, OptionValueKind::Enumeration,
         std::string("off"), {"off", "on", "fast"}, 0, 0,
         OptionCategory::Semantic, false, OptionImplementation::Partial,
         "floating multiply-add contraction policy"},
        {"f.fp-exception-behavior", {}, OptionValueKind::Enumeration,
         std::string("ignore"), {"ignore", "maytrap", "strict"}, 0, 0,
         OptionCategory::Semantic, false, OptionImplementation::Implemented,
         "what optimization assumes of floating operations that may trap"},
        {"f.finite-math-only", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Semantic, false, OptionImplementation::Partial,
         "assume floating values are finite"},
        {"f.signed-zeros", {}, OptionValueKind::Boolean, true, {}, 0, 0,
         OptionCategory::Semantic, false, OptionImplementation::Partial,
         "preserve the distinction between positive and negative zero"},

        // Source spelling, generic budgets, and zero-valued data placement.
        {"f.file-prefix-map", {}, OptionValueKind::Text, std::string(), {},
         0, 0, OptionCategory::Semantic, false,
         OptionImplementation::Implemented,
         "spell source paths starting with OLD as NEW; repeatable"},
        {"f.generic-instance-limit", {}, OptionValueKind::Unsigned,
         std::uint64_t{4096}, {}, 1, 1048576, OptionCategory::Semantic, false,
         OptionImplementation::Implemented,
         "maximum generic instances per compilation"},
        {"f.generic-depth-limit", {}, OptionValueKind::Unsigned,
         std::uint64_t{128}, {}, 1, 1024, OptionCategory::Semantic, false,
         OptionImplementation::Implemented,
         "maximum nesting of generic instantiation"},
        {"f.zero-init-in-data", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented,
         "place zero-valued static objects with the initialized data"},
        {"w.frame-larger-than", {}, OptionValueKind::Unsigned,
         std::uint64_t{UINT32_MAX}, {}, 0, UINT32_MAX, OptionCategory::Warning, false,
         OptionImplementation::Implemented, "warn when a function frame exceeds this byte count"},
        {"f.stack-usage", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented,
         "write each function's stack usage to a .su file beside the output"},

        // Signed wrapping and bounds instrumentation.
        {"f.wrapv", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Semantic, false, OptionImplementation::Implemented,
         "wrap signed +, -, *, and << modulo 2^N"},
        {"f.bounds-trap", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Semantic, false, OptionImplementation::Partial,
         "trap on array subscripts outside a known bound"},
        {"f.object-bounds-trap", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Semantic, false, OptionImplementation::Implemented,
         "trap on accesses outside the object that optimization shows a pointer to lead to"},

        // Debugging information: the debug model entry -g selects, or none.
        {"g", {}, OptionValueKind::Text, std::string(), {}, 0, 0,
         OptionCategory::CodeGeneration, false,
         OptionImplementation::Partial,
         "debug model entry whose information is emitted; empty for none"},
        {"m.ms-bitfields", {}, OptionValueKind::Boolean, false, {}, 0, 0,
         OptionCategory::Semantic, false,
         OptionImplementation::Implemented,
         "place bit-fields as Microsoft compilers do; the default on Windows targets"},
        // Every target accepts it; a target without base-relative data
        // rejects a selection.
        {"m.data-bases", {}, OptionValueKind::Text, std::string("none"), {},
         0, 0, OptionCategory::CodeGeneration, false,
         OptionImplementation::Implemented,
         "data_base model entries in use, comma-separated, or none"},
    });
    return definitions;
}

bool resolve_registered_options(
    CompilerOptions& options,
    std::span<const OptionDefinition> target_definitions,
    std::span<const OptionAssignment> preset_options,
    std::span<const OptionAssignment> profile_options,
    Diagnostics& diagnostics) {
    const auto common = common_option_definitions();
    options.resolved_options.clear();

    std::unordered_map<std::string, const OptionDefinition*> canonical;
    std::unordered_map<std::string, const OptionDefinition*> aliases;
    const auto register_definitions = [&](auto definitions) {
        for (const auto& definition : definitions) {
            if (!canonical.emplace(definition.name, &definition).second) {
                diagnostics.command_error(
                    "duplicate compiler option registration '" +
                    definition.name + "'");
                continue;
            }
            for (const auto& alias : definition.aliases) {
                if (!aliases.emplace(alias, &definition).second ||
                    canonical.contains(alias)) {
                    diagnostics.command_error(
                        "duplicate compiler option alias '" + alias + "'");
                }
            }
            options.resolved_options.emplace(
                definition.name,
                ResolvedOption{definition.default_value,
                               OptionOrigin::Default, "default"});
        }
    };
    register_definitions(common);
    register_definitions(target_definitions);
    if (diagnostics.errors() != 0) return false;

    const auto apply = [&](const OptionAssignment& assignment,
                           OptionOrigin origin, bool allow_alias,
                           bool require_presettable) {
        const OptionDefinition* definition{};
        if (const auto found = canonical.find(assignment.name);
            found != canonical.end()) {
            definition = found->second;
        } else if (allow_alias) {
            if (const auto alias_found = aliases.find(assignment.name);
                alias_found != aliases.end()) {
                definition = alias_found->second;
            }
        }
        if (!definition) {
            // As in GCC, an unknown -Wno- option is accepted: it asks for
            // silence that no warning breaks. It is reported once the
            // compilation reports a diagnostic it may have been meant for.
            if (assignment.name.starts_with("w.") && origin == OptionOrigin::CommandLine &&
                assignment.source.starts_with("-Wno-")) {
                options.ignored_warning_options.push_back(assignment.source);
                return;
            }
            if (assignment.name == "m.hard-float" && canonical.contains("m.thumb")) {
                diagnostics.command_error(
                    "ARM does not accept '-mhard-float'. Thumb-1 requires software floating point, "
                    "use '-mabi=aapcs_vfp' for the VFP calling convention in A32 or Thumb-2");
            } else if (assignment.name == "f.ipa-sra") {
                diagnostics.command_error(
                    "option '-fipa-sra' is reserved for scalar replacement; "
                    "use '-fprivate-abi' for private call placement");
            } else if (assignment.name == "f.builtin" &&
                       assignment.source == "-fno-builtin") {
                diagnostics.command_error(
                    "option '-fno-builtin' has no Cross meaning because Cross "
                    "has no implicit library builtins");
            } else if (assignment.name == "f.freestanding") {
                diagnostics.command_error(
                    "option '" + assignment.source +
                    "' has no Cross meaning because Cross code is always "
                    "freestanding");
            } else {
                const OptionDefinition* suggestion{};
                std::size_t best = std::numeric_limits<std::size_t>::max();
                for (const auto& [name, candidate] : canonical) {
                    if (name.substr(0, 2) != assignment.name.substr(0, 2)) {
                        continue;
                    }
                    const auto distance = edit_distance(assignment.name, name);
                    if (distance < best) {
                        best = distance;
                        suggestion = candidate;
                    }
                }
                std::string message =
                    std::string(assignment.name.starts_with("w.") ? "unknown warning option '"
                                                                 : "unknown compiler option '") +
                    command_spelling(assignment.name) + "' from " +
                    assignment.source;
                if (suggestion && best <= 3) {
                    message += "; did you mean '" +
                               command_spelling(suggestion->name) + "'?";
                }
                diagnostics.command_error(std::move(message));
            }
            return;
        }
        if (require_presettable && !definition->presettable) {
            diagnostics.command_error(
                "optimization preset cannot set non-presettable option '" +
                definition->name + "' from " + assignment.source);
            return;
        }
        std::string reason;
        auto value =
            checked_option_value(*definition, assignment.value, reason);
        if (!value) {
            diagnostics.command_error(
                "invalid value for option '" +
                command_spelling(definition->name) + "' from " +
                assignment.source + ": " + reason);
            return;
        }
        options.resolved_options[definition->name] =
            ResolvedOption{std::move(*value), origin, assignment.source};
    };

    const auto apply_compound = [&](const OptionAssignment& assignment,
                                    OptionOrigin origin,
                                    bool allow_alias) {
        apply(assignment, origin, allow_alias, false);
        if (assignment.name == "f.inline") {
            const auto found = options.resolved_options.find("f.inline");
            if (found != options.resolved_options.end() &&
                std::get_if<bool>(&found->second.value) &&
                std::get<bool>(found->second.value))
                apply({"f.inline-functions", true, assignment.source},
                      origin, false, false);
        }
        if (assignment.name != "f.fast-math") return;
        const auto found = options.resolved_options.find("f.fast-math");
        if (found == options.resolved_options.end()) return;
        const auto* enabled = std::get_if<bool>(&found->second.value);
        if (!enabled) return;
        apply({"f.finite-math-only", *enabled, assignment.source},
              origin, false, false);
        apply({"f.signed-zeros", !*enabled, assignment.source},
              origin, false, false);
        apply({"f.fp-contract",
               std::string(*enabled ? "fast" : "off"),
               assignment.source},
              origin, false, false);
    };

    for (const auto& setting : preset_options) {
        apply(setting, OptionOrigin::Preset, false, true);
    }
    // A profile is a declarative layer: its explicit granular settings win
    // over a compound setting independently of property order.
    for (const auto& setting : profile_options) {
        if (setting.name == "f.fast-math") {
            apply_compound(setting, OptionOrigin::Profile, false);
        }
    }
    for (const auto& setting : profile_options) {
        if (setting.name != "f.fast-math") {
            apply(setting, OptionOrigin::Profile, false, false);
        }
    }
    // Command-line compounds expand at their written position, so later
    // granular settings override them and a later compound overrides earlier
    // granular settings.
    for (const auto& setting : options.command_options) {
        apply_compound(setting, OptionOrigin::CommandLine, true);
    }
    for (const auto& severity : options.warning_severities) {
        const bool known = canonical.contains("w." + severity.name);
        // -Werror=NAME also set w.NAME, whose application reported an
        // unknown NAME already.
        if ((!known && !severity.error) || severity.name == "error") {
            diagnostics.command_error("unknown warning option '-W" + severity.name +
                                      "' in '" + severity.source + "'");
        }
    }
    if (diagnostics.errors() != 0) return false;
    // A warning option that no layer set takes its value from the options
    // that enable it, groups or warnings such as -Wuninitialized, until no
    // more are enabled.
    for (bool enabled = true; enabled;) {
        enabled = false;
        for (const auto& definition : common) {
            if (definition.enabled_by.empty()) continue;
            auto& resolved = options.resolved_options[definition.name];
            if (resolved.origin != OptionOrigin::Default ||
                resolved_bool(options, definition.name)) continue;
            for (const auto& condition : definition.enabled_by) {
                if (!std::all_of(condition.begin(), condition.end(), [&](const std::string& name) {
                        return resolved_bool(options, name);
                    })) {
                    continue;
                }
                const auto& source = options.resolved_options[condition.front()];
                resolved = ResolvedOption{true, source.origin, source.source};
                enabled = true;
                break;
            }
        }
    }

    const auto optimize_for =
        resolved_text(options, "f.optimize-for", "debug");
    options.optimize_for = optimize_for == "speed"
        ? OptimizationGoal::Speed
        : optimize_for == "size"
              ? OptimizationGoal::Size
              : optimize_for == "minimum-size"
                    ? OptimizationGoal::MinimumSize
                    : OptimizationGoal::Debug;
    options.ccp_rounds = static_cast<unsigned>(
        resolved_unsigned(options, "f.ccp-rounds", 1));
    options.if_conversion_limit = static_cast<unsigned>(
        resolved_unsigned(options, "f.if-conversion-limit", 6));
    if (const auto* limit =
            find_resolved_option(options, "f.if-conversion-limit")) {
        options.if_conversion_limit_explicit =
            limit->origin == OptionOrigin::Profile ||
            limit->origin == OptionOrigin::CommandLine;
    }
    options.if_conversion_memory_limit = static_cast<unsigned>(
        resolved_unsigned(options, "f.if-conversion-memory-limit", 12));
    if (const auto* limit =
            find_resolved_option(options, "f.if-conversion-memory-limit")) {
        options.if_conversion_memory_limit_explicit =
            limit->origin == OptionOrigin::Profile ||
            limit->origin == OptionOrigin::CommandLine;
    }
    options.unroll_factor = static_cast<unsigned>(
        resolved_unsigned(options, "f.unroll-factor", 2));
    options.peel_limit = static_cast<unsigned>(
        resolved_unsigned(options, "f.peel-limit"));
    options.peel_times = static_cast<unsigned>(
        resolved_unsigned(options, "f.peel-times", 16));
    options.thread_jumps_limit = static_cast<unsigned>(
        resolved_unsigned(options, "f.thread-jumps-limit"));
    options.size_loop_growth = static_cast<unsigned>(
        resolved_unsigned(options, "f.size-loop-growth"));
    options.vector_interleave = static_cast<unsigned>(
        resolved_unsigned(options, "f.vector-interleave", 2));
    options.risc_cisc_balance = static_cast<unsigned>(
        resolved_unsigned(options, "m.risc-cisc-balance", 50));
    options.function_alignment = static_cast<unsigned>(
        resolved_unsigned(options, "f.align-functions"));
    options.loop_alignment = static_cast<unsigned>(
        resolved_unsigned(options, "f.align-loops"));
    options.tree_ccp = resolved_bool(options, "f.tree-ccp");
    options.fold_constant_additions =
        resolved_bool(options, "f.fold-constant-additions");
    options.tree_bit_ccp = resolved_bool(options, "f.tree-bit-ccp");
    options.tree_copy_prop =
        resolved_bool(options, "f.tree-copy-prop");
    options.tree_dce = resolved_bool(options, "f.tree-dce");
    options.tree_dse = resolved_bool(options, "f.tree-dse");
    options.tree_fre = resolved_bool(options, "f.tree-fre");
    options.tree_pre = resolved_bool(options, "f.tree-pre");
    options.tree_sra = resolved_bool(options, "f.tree-sra");
    options.tree_tail_merge =
        resolved_bool(options, "f.tree-tail-merge");
    options.tree_sink = resolved_bool(options, "f.tree-sink");
    options.thread_jumps = resolved_bool(options, "f.thread-jumps");
    options.tree_cfg_cleanup =
        resolved_bool(options, "f.tree-cfg-cleanup");
    options.ivopts = resolved_bool(options, "f.ivopts");
    options.move_loop_invariants =
        resolved_bool(options, "f.move-loop-invariants");
    options.unroll_loops = resolved_bool(options, "f.unroll-loops");
    options.unroll_register_pressure =
        resolved_bool(options, "f.unroll-register-pressure");
    options.peel_loops = resolved_bool(options, "f.peel-loops");
    options.loop_bounds_from_extents =
        resolved_bool(options, "f.loop-bounds-from-extents");
    options.optimize_crc = resolved_bool(options, "f.optimize-crc");
    options.tree_reassoc = resolved_bool(options, "f.tree-reassoc");
    options.tree_slsr = resolved_bool(options, "f.tree-slsr");
    options.div_by_constant = resolved_bool(options, "f.div-by-constant");
    options.wide_digit_division = resolved_bool(options, "f.wide-digit-division");
    options.tree_loop_distribute_patterns =
        resolved_bool(options, "f.tree-loop-distribute-patterns");
    options.tree_loop_rotate =
        resolved_bool(options, "f.tree-loop-rotate");
    options.tree_loop_vectorize =
        resolved_bool(options, "f.tree-loop-vectorize");
    options.tree_early_exit_vectorize =
        resolved_bool(options, "f.tree-early-exit-vectorize");
    options.tree_slp_vectorize =
        resolved_bool(options, "f.tree-slp-vectorize");
    options.if_conversion = resolved_bool(options, "f.if-conversion");
    options.expensive_optimizations =
        resolved_bool(options, "f.expensive-optimizations");
    options.machine_combine = resolved_bool(options, "f.machine-combine");
    options.vector_combine = resolved_bool(options, "f.vector-combine");
    options.machine_cse = resolved_bool(options, "f.machine-cse");
    options.machine_load_cse =
        resolved_bool(options, "f.machine-load-cse");
    options.machine_dce = resolved_bool(options, "f.machine-dce");
    options.compare_branch_fusion =
        resolved_bool(options, "f.compare-branch-fusion");
    options.compare_select_fusion =
        resolved_bool(options, "f.compare-select-fusion");
    options.store_merging = resolved_bool(options, "f.store-merging");
    options.tree_switch_conversion = resolved_bool(options, "f.tree-switch-conversion");
    options.bit_tests = resolved_bool(options, "f.bit-tests");
    options.jump_tables = resolved_bool(options, "f.jump-tables");
    options.combine_addresses =
        resolved_bool(options, "f.combine-addresses");
    options.fold_frame_offsets =
        resolved_bool(options, "f.fold-frame-offsets");
    options.fold_memory_operands =
        resolved_bool(options, "f.fold-memory-operands");
    options.schedule_insns = resolved_bool(options, "f.schedule-insns");
    options.schedule_insns2 = resolved_bool(options, "f.schedule-insns2");
    options.modulo_sched = resolved_bool(options, "f.modulo-sched");
    options.delayed_branch = resolved_bool(options, "f.delayed-branch");
    options.rename_registers = resolved_bool(options, "f.rename-registers");
    options.reorder_blocks = resolved_bool(options, "f.reorder-blocks");
    options.reorder_blocks_and_partition =
        resolved_bool(options, "f.reorder-blocks-and-partition");
    options.crossjumping = resolved_bool(options, "f.crossjumping");
    options.register_allocation =
        resolved_bool(options, "f.register-allocation");
    options.rematerialize = resolved_bool(options, "f.rematerialize");
    options.spill_to_registers = resolved_bool(options, "f.spill-to-registers");
    options.optimize_sibling_calls =
        resolved_bool(options, "f.optimize-sibling-calls");
    options.cprop_registers =
        resolved_bool(options, "f.cprop-registers");
    options.peephole2 = resolved_bool(options, "f.peephole2");
    options.inline_functions =
        resolved_bool(options, "f.inline") &&
        resolved_bool(options, "f.inline-functions");
    options.inline_functions_called_once =
        resolved_bool(options, "f.inline") &&
        resolved_bool(options, "f.inline-functions-called-once");
    options.inline_unit_limit = static_cast<unsigned>(
        resolved_unsigned(options, "f.inline-limit", 36));
    options.inline_growth_outside_loops = static_cast<unsigned>(
        resolved_unsigned(options, "f.inline-growth-outside-loops", 1048576));
    options.inline_callee_growth = static_cast<unsigned>(
        resolved_unsigned(options, "f.inline-callee-growth", 0));
    options.inline_large_function = static_cast<unsigned>(
        resolved_unsigned(options, "f.inline-large-function", 1048576));
    options.inline_once_insns = static_cast<unsigned>(
        resolved_unsigned(options, "f.inline-once-insns", 2700));
    options.inline_once_growth = static_cast<unsigned>(
        resolved_unsigned(options, "f.inline-once-growth", 100));
    options.inline_hot_limit = static_cast<unsigned>(
        resolved_unsigned(options, "f.inline-hot-limit", 0));
    options.large_unit_insns = static_cast<unsigned>(
        resolved_unsigned(options, "f.large-unit-insns", 4096));
    options.inline_unit_growth.reset();
    if (const auto* growth = find_resolved_option(options, "f.inline-unit-growth"))
        if (const auto* percent = std::get_if<std::uint64_t>(&growth->value))
            options.inline_unit_growth = static_cast<unsigned>(*percent);
    options.inline_group_growth.reset();
    if (const auto* growth = find_resolved_option(options, "f.inline-group-growth"))
        if (const auto* bytes = std::get_if<std::uint64_t>(&growth->value))
            options.inline_group_growth = *bytes;
    options.inline_group_seed.reset();
    if (const auto* seed = find_resolved_option(options, "f.inline-group-seed"))
        if (const auto* bytes = std::get_if<std::uint64_t>(&seed->value))
            options.inline_group_seed = *bytes;
    options.inline_group_allowance.reset();
    if (const auto* allowance = find_resolved_option(options, "f.inline-group-allowance"))
        if (const auto* bytes = std::get_if<std::uint64_t>(&allowance->value))
            options.inline_group_allowance = *bytes;
    options.inline_cold_ws_permille = static_cast<unsigned>(
        resolved_unsigned(options, "f.inline-cold-ws-permille", 0));
    options.omit_frame_pointer =
        resolved_bool(options, "f.omit-frame-pointer");
    options.ipa_ra = resolved_bool(options, "f.ipa-ra");
    options.ipa_vrp = resolved_bool(options, "f.ipa-vrp");
    options.ipa_pure_const =
        resolved_bool(options, "f.ipa-pure-const");
    options.ipa_modref = resolved_bool(options, "f.ipa-modref");
    options.strict_aliasing = resolved_bool(options, "f.strict-aliasing");
    options.code_hoisting = resolved_bool(options, "f.code-hoisting");
    options.ipa_reference_addressable =
        resolved_bool(options, "f.ipa-reference-addressable");
    options.private_abi = resolved_bool(options, "f.private-abi");
    options.ipa_cp_clone = resolved_bool(options, "f.ipa-cp-clone");
    options.ipa_cp_unit_growth = static_cast<unsigned>(
        resolved_unsigned(options, "f.ipa-cp-unit-growth", 10));
    options.ipa_cp_function_growth = static_cast<unsigned>(
        resolved_unsigned(options, "f.ipa-cp-function-growth", 100));
    options.evaluate_calls = resolved_bool(options, "f.eval-calls", true);
    options.eval_byte_limit = resolved_unsigned(options, "f.eval-byte-limit", 16 * 1024 * 1024);
    options.eval_memory_limit = resolved_unsigned(options, "f.eval-memory-limit", 64 * 1024 * 1024);
    options.eval_step_limit = resolved_unsigned(options, "f.eval-step-limit", 1000000);
    options.eval_opportunistic_step_limit =
        resolved_unsigned(options, "f.eval-opportunistic-step-limit", 100000);
    options.eval_depth_limit = static_cast<unsigned>(resolved_unsigned(options, "f.eval-depth-limit", 256));
    options.generic_instance_limit =
        resolved_unsigned(options, "f.generic-instance-limit", 4096);
    options.generic_depth_limit = static_cast<unsigned>(
        resolved_unsigned(options, "f.generic-depth-limit", 128));
    options.zero_init_in_data = resolved_bool(options, "f.zero-init-in-data");
    options.stack_usage = resolved_bool(options, "f.stack-usage");
    // -ffile-prefix-map is repeatable: every profile and command-line setting
    // adds a mapping. The registry value lists them for inspection.
    options.file_prefix_maps.clear();
    std::string prefix_maps;
    for (const auto settings : {profile_options,
                                std::span<const OptionAssignment>(
                                    options.command_options)}) {
        for (const auto& setting : settings) {
            if (setting.name != "f.file-prefix-map") continue;
            const auto& text = std::get<std::string>(setting.value);
            const auto equals = text.find('=');
            options.file_prefix_maps.emplace_back(
                std::filesystem::path(text.substr(0, equals)).generic_string(),
                std::filesystem::path(text.substr(equals + 1)).generic_string());
            if (!prefix_maps.empty()) prefix_maps += ' ';
            prefix_maps += text;
        }
    }
    if (!options.file_prefix_maps.empty()) {
        options.resolved_options["f.file-prefix-map"].value = prefix_maps;
    }
    options.whole_program = resolved_bool(options, "f.whole-program");
    // -fwhole-program-exports is repeatable: each file adds names.
    options.whole_program_exports.clear();
    std::string export_files;
    for (const auto settings : {profile_options,
                                std::span<const OptionAssignment>(
                                    options.command_options)}) {
        for (const auto& setting : settings) {
            if (setting.name != "f.whole-program-exports") continue;
            const auto& path = std::get<std::string>(setting.value);
            if (path.empty()) continue;
            options.whole_program_exports.push_back(path);
            if (!export_files.empty()) export_files += ' ';
            export_files += path;
        }
    }
    if (!options.whole_program_exports.empty()) {
        options.resolved_options["f.whole-program-exports"].value = export_files;
    }
    options.mark_cross_object = resolved_bool(options, "f.mark-cross-object");
    options.function_sections =
        resolved_bool(options, "f.function-sections");
    options.merge_constants = resolved_bool(options, "f.merge-constants");
    const auto merging = resolved_text(options, "f.merge-functions", "off");
    options.merge_functions = merging == "all" ? MergeFunctions::All :
        merging == "proven" ? MergeFunctions::Proven : MergeFunctions::Off;
    options.data_sections = resolved_bool(options, "f.data-sections");
    options.pie = resolved_bool(options, "f.pie");
    options.position_independent = resolved_bool(options, "f.pic") ||
                                   options.pie;
    options.use_plt = resolved_bool(options, "f.plt", true);
    options.semantic_interposition =
        resolved_bool(options, "f.semantic-interposition", true);
    options.direct_external_data =
        resolved_bool(options, "f.direct-access-external-data");
    options.unwind_tables =
        resolved_bool(options, "f.unwind-tables");
    options.asynchronous_unwind_tables =
        resolved_bool(options, "f.asynchronous-unwind-tables");
    options.elide_noreturn_saves = resolved_bool(options, "f.elide-noreturn-saves");
    options.shrink_wrap = resolved_bool(options, "f.shrink-wrap");
    options.shrink_wrap_separate =
        options.shrink_wrap && resolved_bool(options, "f.shrink-wrap-separate");
    const auto stack_reuse = resolved_text(options, "f.stack-reuse", "all");
    options.stack_reuse = stack_reuse == "none" ? StackReuse::None
        : stack_reuse == "named_vars" ? StackReuse::NamedVariables
                                      : StackReuse::All;
    options.profile_sample_use = std::string(resolved_text(options, "f.profile-sample-use"));
    options.profile_sample_capture = resolved_bool(options, "f.profile-sample-capture");
    options.profile_sample_module = resolved_text(options, "f.profile-sample-module");
    options.unwind_model = resolved_text(options, "f.unwind-model") == "platform"
        ? UnwindModel::Platform : UnwindModel::None;
    const auto code_model = resolved_text(options, "m.cmodel", "small");
    options.code_model = code_model == "kernel"
        ? CodeModel::Kernel
        : code_model == "medium" || code_model == "medany"
              ? CodeModel::Medium
              : code_model == "large" ? CodeModel::Large
              : code_model == "tiny" ? CodeModel::Tiny : CodeModel::Small;
    options.fast_math = resolved_bool(options, "f.fast-math");
    const auto fp_contract =
        resolved_text(options, "f.fp-contract", "off");
    options.fp_contract = fp_contract == "fast"
        ? FpContractMode::Fast
        : fp_contract == "on" ? FpContractMode::On
                               : FpContractMode::Off;
    options.floating_environment.behavior =
        floating::exception_behavior(
            resolved_text(options, "f.fp-exception-behavior", "ignore"))
            .value_or(floating::ExceptionBehavior::Ignore);
    options.finite_math_only =
        resolved_bool(options, "f.finite-math-only");
    options.signed_zeros = resolved_bool(options, "f.signed-zeros", true);

    options.wrapv = resolved_bool(options, "f.wrapv");
    options.bounds_trap = resolved_bool(options, "f.bounds-trap");
    options.object_bounds_trap = resolved_bool(options, "f.object-bounds-trap");
    return true;
}

const ResolvedOption* find_resolved_option(const CompilerOptions& options,
                                           std::string_view name) {
    const auto found = options.resolved_options.find(std::string(name));
    return found == options.resolved_options.end() ? nullptr : &found->second;
}

bool resolved_bool(const CompilerOptions& options, std::string_view name,
                   bool fallback) {
    const auto* option = find_resolved_option(options, name);
    if (!option) return fallback;
    const auto* value = std::get_if<bool>(&option->value);
    return value ? *value : fallback;
}

std::uint64_t resolved_unsigned(const CompilerOptions& options,
                                std::string_view name,
                                std::uint64_t fallback) {
    const auto* option = find_resolved_option(options, name);
    if (!option) return fallback;
    const auto* value = std::get_if<std::uint64_t>(&option->value);
    return value ? *value : fallback;
}

std::string_view resolved_text(const CompilerOptions& options,
                               std::string_view name,
                               std::string_view fallback) {
    const auto* option = find_resolved_option(options, name);
    if (!option) return fallback;
    const auto* value = std::get_if<std::string>(&option->value);
    return value ? std::string_view(*value) : fallback;
}

WarningPolicy warning_policy(const CompilerOptions& options) {
    WarningPolicy policy;
    const auto table = warning_table();
    for (std::size_t index = 0; index < table.size(); ++index) {
        policy.enabled[index] = resolved_bool(options, "w." + std::string(table[index].name),
                                              table[index].enabled_by_default);
    }
    policy.all_errors = resolved_bool(options, "w.error");
    policy.fatal_errors = resolved_bool(options, "w.fatal-errors");
    policy.inhibit = options.inhibit_warnings;
    // A group in -Werror=NAME or -Wno-error=NAME names the warnings it
    // enables, directly or through other groups.
    const auto definitions = common_option_definitions();
    const std::function<bool(std::string_view, std::string_view)> enables =
        [&](std::string_view group, std::string_view option) {
            if (group == option) return true;
            const auto found = std::find_if(definitions.begin(), definitions.end(),
                [&](const OptionDefinition& definition) { return definition.name == option; });
            if (found == definitions.end()) return false;
            for (const auto& condition : found->enabled_by)
                for (const auto& name : condition)
                    if (enables(group, name)) return true;
            return false;
        };
    for (const auto& severity : options.warning_severities) {
        for (std::size_t index = 0; index < table.size(); ++index) {
            if (enables("w." + severity.name, "w." + std::string(table[index].name)))
                policy.error[index] = severity.error;
        }
    }
    return policy;
}

void report_warning_summary(const CompilerOptions& options, Diagnostics& diagnostics) {
    if (diagnostics.promoted_warnings())
        diagnostics.command_note("all warnings being treated as errors");
    if (!diagnostics.failed() && diagnostics.warnings() == 0) return;
    for (const auto& option : options.ignored_warning_options) {
        diagnostics.command_note("unrecognized command-line option '" + option +
                                 "' may have been intended to silence earlier diagnostics");
    }
}

bool floating_reassociation(const CompilerOptions& options) {
    return options.fast_math &&
           floating::permits_new_intermediates(options.floating_environment);
}

bool floating_contraction(const CompilerOptions& options) {
    return options.fp_contract == FpContractMode::Fast &&
           floating::permits_contraction(options.floating_environment);
}

static std::string map_file_prefix(const CompilerOptions& options, std::string spelling) {
    for (auto map = options.file_prefix_maps.rbegin();
         map != options.file_prefix_maps.rend(); ++map) {
        if (spelling.starts_with(map->first)) {
            return map->second + spelling.substr(map->first.size());
        }
    }
    return spelling;
}

std::string mapped_source_path(const CompilerOptions& options,
                               const std::filesystem::path& path) {
    return map_file_prefix(options, path.generic_string());
}

std::string mapped_source_path(const CompilerOptions& options, const SourceFile& file) {
    return map_file_prefix(options, file.filename());
}

std::string_view option_origin_name(OptionOrigin origin) {
    switch (origin) {
    case OptionOrigin::Default: return "default";
    case OptionOrigin::Preset: return "preset";
    case OptionOrigin::Profile: return "profile";
    case OptionOrigin::CommandLine: return "command-line";
    }
    return "unknown";
}

std::string option_value_text(const OptionValue& value) {
    if (const auto* boolean = std::get_if<bool>(&value)) {
        return *boolean ? "on" : "off";
    }
    if (const auto* integer = std::get_if<std::uint64_t>(&value)) {
        return std::to_string(*integer);
    }
    return std::get<std::string>(value);
}

std::string option_type_text(const OptionDefinition& definition) {
    switch (definition.kind) {
    case OptionValueKind::Boolean: return "boolean";
    case OptionValueKind::Unsigned:
        return "unsigned[" + std::to_string(definition.minimum) + ".." +
               std::to_string(definition.maximum) + "]";
    case OptionValueKind::Enumeration: {
        std::string result{"enum{"};
        for (std::size_t index = 0;
             index < definition.allowed_values.size(); ++index) {
            if (index != 0) result += '|';
            result += definition.allowed_values[index];
        }
        return result + '}';
    }
    case OptionValueKind::Text: return "text";
    }
    return "unknown";
}

bool parse_group_options(const std::string& group, const std::vector<std::string>& arguments,
                         CompilerOptions& options, Diagnostics& diagnostics) {
    for (auto argument : arguments) {
        CompilerOptions own;
        std::string command{"cc"};
        char* text[]{command.data(), argument.data(), nullptr};
        if (!parse_cc_options(2, text, own, diagnostics)) return false;
        // Presets set only what shapes the code that a pass produces.
        const auto shapes_group = [&] {
            if (argument.starts_with("-D") || argument.starts_with("-U") || own.optimization_explicit) return true;
            if (own.command_options.size() != 1) return false;
            const auto& name = own.command_options.front().name;
            const auto definitions = common_option_definitions();
            const auto found = std::ranges::find_if(definitions, [&](const OptionDefinition& definition) {
                return definition.name == name || std::ranges::find(definition.aliases, name) != definition.aliases.end();
            });
            return name == "m.data-bases" || (found == definitions.end() ? name.starts_with("f.") : found->presettable);
        };
        if (!shapes_group()) {
            diagnostics.command_error("option '" + argument + "' applies to the whole command, not to group '" +
                                      group + "'");
            return false;
        }
        if (own.optimization_explicit) {
            options.optimization = own.optimization;
            options.optimization_explicit = true;
        }
        std::ranges::move(own.macro_options, std::back_inserter(options.macro_options));
        std::ranges::move(own.command_options, std::back_inserter(options.command_options));
    }
    return true;
}

bool parse_cc_options(int argc, char** argv, CompilerOptions& options,
                      Diagnostics& diagnostics) {
    std::vector<ExpandedArgument> expanded;
    {
        std::vector<std::filesystem::path> open;
        if (!expand_response_files({argv + std::min(argc, 1), argv + argc}, std::nullopt,
                                   open, expanded, options, diagnostics)) return false;
    }
    std::vector<char*> pointers{argc > 0 ? argv[0] : nullptr};
    for (auto& argument : expanded) pointers.push_back(argument.text.data());
    pointers.push_back(nullptr);
    argc = static_cast<int>(expanded.size() + 1);
    argv = pointers.data();
    const auto add_input = [&](std::string_view path, std::string_view group) {
        if (path.empty() && !group.empty()) {
            diagnostics.command_error("missing input after '" + std::string(group) + "='");
            return;
        }
        options.inputs.emplace_back(path);
        options.input_groups.emplace_back(group);
    };
    // GROUP=ARGUMENT and the entries of GROUP=@FILE: an input or an option.
    const auto add_group_argument = [&](std::string_view argument, std::string_view group) {
        if (!argument.starts_with('-') || argument == "-") {
            add_input(argument, group);
            return;
        }
        auto found = std::ranges::find(options.group_arguments, group,
                                       [](const auto& entry) -> std::string_view { return entry.first; });
        if (found == options.group_arguments.end())
            found = options.group_arguments.insert(found, {std::string(group), {}});
        found->second.emplace_back(argument);
    };
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument = argv[index];
        if (const auto& group = expanded[static_cast<std::size_t>(index - 1)].group) {
            // -D and -U can take their value from the next entry.
            if ((argument == "-D" || argument == "-U") && index + 1 < argc &&
                expanded[static_cast<std::size_t>(index)].group == group) {
                add_group_argument(std::string(argument) + argv[++index], *group);
            } else {
                add_group_argument(argument, *group);
            }
            continue;
        }
        if (argument.starts_with("-j")) {
            auto value = argument.substr(2);
            if (argument == "-j" && index + 1 < argc &&
                !expanded[static_cast<std::size_t>(index)].group) {
                const std::string_view next = argv[index + 1];
                const auto digits = next.starts_with('-') || next.starts_with('+')
                    ? next.substr(1) : next;
                if (!digits.empty() && digits.find_first_not_of("0123456789") == std::string_view::npos)
                    value = argv[++index];
            }
            options.jobs = 0;
            if (!value.empty()) {
                const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(),
                                                         options.jobs);
                if (error != std::errc{} || end != value.data() + value.size())
                    diagnostics.command_error("invalid job count '" + std::string(value) + "' for -j");
            }
            continue;
        }
        if (argument == "-o" || argument.starts_with("-o")) {
            std::string value;
            if (!take_value(argc, argv, index, "-o", value, diagnostics)) continue;
            if (const auto named = named_argument(value)) {
                const auto [name, file] = *named;
                if (file.empty()) {
                    diagnostics.command_error("missing file after '-o " + std::string(name) + "='");
                } else if (std::any_of(options.named_outputs.begin(), options.named_outputs.end(),
                               [&](const auto& output) { return output.first == name; })) {
                    diagnostics.command_error("output '" + std::string(name) + "' is declared twice");
                } else {
                    options.named_outputs.emplace_back(name, file);
                }
            } else {
                options.output = value;
            }
            continue;
        }
        if (argument == "-S") { options.emit = EmitKind::Assembly; continue; }
        if (argument == "-c") { options.emit = EmitKind::Object; continue; }
        if (argument == "-E") { options.emit = EmitKind::Preprocess; continue; }
        if (argument == "-emit-llvm") {
            options.emit = EmitKind::LlvmTextDebug;
            continue;
        }
        if (argument == "-emit-gimple") {
            options.emit = EmitKind::GimpleTextDebug;
            continue;
        }
        if (argument == "-emit-gimple=rtl") {
            options.emit = EmitKind::GimpleRtlTextDebug;
            continue;
        }
        if (argument == "--print-targets") { options.print_targets = true; continue; }
        if (argument == "--print-abis" || argument == "-mabi=help") { options.print_abis = true; continue; }
        if (argument.starts_with("--print-model-entry=")) {
            options.print_model_entries.emplace_back(argument.substr(std::string_view("--print-model-entry=").size()));
            continue;
        }
        if (argument == "--print-models") { options.print_models = true; continue; }
        if (argument == "--print-profiles") { options.print_profiles = true; continue; }
        if (argument == "--print-manglings") { options.print_manglings = true; continue; }
        if (argument == "--print-optimizations") { options.print_optimizations = true; continue; }
        if (argument == "--print-cpus") { options.print_cpus = true; continue; }
        if (argument == "--print-costs") { options.print_costs = true; continue; }
        if (argument == "--print-data-bases") { options.print_data_bases = true; continue; }
        if (argument == "--print-init-tables") { options.print_init_tables = true; continue; }
        if (argument == "--print-options" ||
            argument.starts_with("--print-options=")) {
            options.print_options = true;
            if (argument.starts_with("--print-options=")) {
                options.print_options_category =
                    std::string(argument.substr(16));
                if (options.print_options_category.empty()) {
                    diagnostics.command_error(
                        "missing category after '--print-options='");
                } else if (options.print_options_category != "all" &&
                           options.print_options_category != "optimization" &&
                           options.print_options_category != "common" &&
                           options.print_options_category != "target" &&
                           options.print_options_category != "warning") {
                    diagnostics.command_error(
                        "unknown --print-options category '" +
                        options.print_options_category +
                        "'; expected all, optimization, common, target, or warning");
                }
            }
            continue;
        }
        if (argument == "--print-attributes") { options.print_attributes = true; continue; }
        if (argument == "--print-registers") { options.print_registers = true; continue; }
        if (argument == "--print-keywords") { options.print_keywords = true; continue; }
        if (argument == "--print-builtins") { options.print_builtins = true; continue; }
        if (argument == "--print-instructions") { options.print_instructions = true; continue; }
        if (argument == "--print-features") { options.print_features = true; continue; }
        if (argument == "--print-inlining") { options.print_inlining = true; continue; }
        if (argument == "--print-call-interfaces") { options.print_call_interfaces = true; continue; }
        if (argument == "--print-machine-after" ||
            argument.starts_with("--print-machine-after=")) {
            // An unknown name is reported once the target's passes are known.
            const auto equals = std::min(argument.find('='), argument.size());
            const auto names = argument.substr(std::min(equals + 1, argument.size()));
            for (std::size_t begin = 0; begin <= names.size();) {
                const auto end = std::min(names.find(',', begin), names.size());
                if (end == begin) {
                    diagnostics.command_error("missing pass name in '" +
                                              std::string(argument) + "'");
                    break;
                }
                options.print_machine_after.emplace_back(names.substr(begin, end - begin));
                begin = end + 1;
            }
            continue;
        }
        // -g selects the profile's debug entry once the models are loaded.
        if (argument == "-g" || argument == "-g0" || argument.starts_with("-g=")) {
            if (argument == "-g=") {
                diagnostics.command_error("missing debug entry name after '-g='");
                continue;
            }
            add_command_option(options, "g",
                               argument == "-g"    ? OptionValue{true}
                               : argument == "-g0" ? OptionValue{false}
                                                   : OptionValue{std::string(argument.substr(3))},
                               std::string(argument));
            continue;
        }
        if (common_option(argc, argv, index, options, diagnostics)) continue;
        if (argument == "-e" || argument.starts_with("-L") ||
            argument.starts_with("-l") || argument == "-nostdlib" ||
            argument == "-nodefaultlibs" || argument == "-nostartfiles") {
            diagnostics.command_error("'" + std::string(argument) +
                                      "' is a linker option; cc does not link");
            if (argument == "-e") ++index;
            continue;
        }
        if (!argument.empty() && argument.front() == '-') {
            diagnostics.command_error("unknown argument '" +
                                      std::string(argument) + "'");
            continue;
        }
        if (const auto named = named_argument(argument)) add_group_argument(named->second, named->first);
        else add_input(argument, {});
    }
    // An output file without -S, -c, or -E is an object; with none of them,
    // cc evaluates its inputs as a script.
    if (options.emit == EmitKind::Link && options.output) options.emit = EmitKind::Object;
    if (options.print_inlining && options.emit != EmitKind::Assembly && options.emit != EmitKind::Object)
        diagnostics.command_error("--print-inlining requires -S or -c");
    if (options.print_call_interfaces && options.emit != EmitKind::Assembly && options.emit != EmitKind::Object)
        diagnostics.command_error("--print-call-interfaces requires -S or -c");
    if (!options.print_machine_after.empty() && options.emit != EmitKind::Assembly &&
        options.emit != EmitKind::Object)
        diagnostics.command_error("--print-machine-after requires -S or -c");
    if (options.dependency_mode == DependencyMode::None &&
        (options.dependency_file || !options.dependency_targets.empty() ||
         options.dependency_phony_targets))
        diagnostics.command_error(
            "-MF, -MP, -MT, and -MQ require -M, -MM, -MD, or -MMD");
    if (options.emit == EmitKind::Object && options.output && *options.output == "-" &&
        options.dependency_mode != DependencyMode::Only)
        diagnostics.command_error(
            "an object file cannot be written to standard output ('-o -'); use -S for assembly");
    return diagnostics.errors() == 0;
}

bool parse_cpp_options(int argc, char** argv, CompilerOptions& options,
                       Diagnostics& diagnostics) {
    options.emit = EmitKind::Preprocess;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument = argv[index];
        if (argument == "-E") continue;
        if (common_option(argc, argv, index, options, diagnostics)) continue;
        if (!argument.empty() && argument.front() == '-') {
            diagnostics.command_error("unknown argument '" +
                                      std::string(argument) + "'");
            continue;
        }
        options.inputs.emplace_back(argument);
    }
    if (options.dependency_mode == DependencyMode::None &&
        (options.dependency_file || !options.dependency_targets.empty() ||
         options.dependency_phony_targets))
        diagnostics.command_error(
            "-MF, -MP, -MT, and -MQ require -M, -MM, -MD, or -MMD");
    return diagnostics.errors() == 0;
}

bool parse_as_options(int argc, char** argv, CompilerOptions& options,
                      AssemblerCommand& command, Diagnostics& diagnostics) {
    options.emit = EmitKind::Object;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument = argv[index];
        if (argument == "-EB" || argument == "-EL") {
            command.big_endian = argument == "-EB";
            continue;
        }
        if (argument == "-n32") {
            command.address_bits.reset();
            options.abi = "n32";
            options.abi_explicit = true;
            continue;
        }
        if (argument == "-32" || argument == "-64") {
            command.address_bits = argument == "-32" ? 32U : 64U;
            continue;
        }
        if (argument.starts_with("-G")) {
            auto value = argument.substr(2);
            if (value.empty() && index + 1 < argc) value = argv[++index];
            unsigned limit{};
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), limit);
            if (value.empty() || error != std::errc{} || end != value.data() + value.size()) {
                diagnostics.command_error("-G expects a nonnegative decimal size");
            } else {
                command.small_data_limit = limit;
            }
            continue;
        }
        if (argument == "--fatal-warnings") {
            command.fatal_warnings = true;
            continue;
        }
        if (argument == "-W" || argument == "--no-warn") {
            command.no_warnings = true;
            continue;
        }
        if (argument == "-g" || argument == "--gen-debug" || argument == "--gdwarf-2") {
            command.debug_lines = true;
            continue;
        }
        if (argument == "--traditional-format") {
            command.traditional_format = true;
            continue;
        }
        if (argument == "--trap" || argument == "--no-break" || argument == "--break" ||
            argument == "--no-trap" || argument == "-trap" || argument == "-break") {
            command.mips_trap = argument == "--trap" || argument == "--no-break" || argument == "-trap";
            continue;
        }
        if (argument == "-mips16" || argument == "-no-mips16") {
            add_command_option(options, "m.mips16", argument == "-mips16", std::string(argument));
            continue;
        }
        // GNU as spells ISA levels -mips1 ... -mips64r6.
        if (argument.starts_with("-mips") && argument.size() > 5 &&
            argument[5] >= '0' && argument[5] <= '9') {
            add_command_option(options, "m.arch", std::string(argument.substr(1)),
                               std::string(argument));
            continue;
        }
        // GNU as -O: -O0 keeps every hazard nop, -O and -O1 drop the
        // unneeded ones, and higher levels also fill delay slots.
        if (argument == "-O" ||
            (argument.size() > 2 && argument.starts_with("-O") &&
             std::all_of(argument.begin() + 2, argument.end(),
                         [](char c) { return c >= '0' && c <= '9'; }))) {
            unsigned level = 1;
            if (argument.size() > 2) {
                std::from_chars(argument.data() + 2,
                                argument.data() + argument.size(), level);
            }
            command.optimize = std::min(level, 2U);
            continue;
        }
        // GNU as's MIPS PIC modes, of which the last applies: SVR4 PIC (as
        // -mabicalls and `.abicalls` give), abicalls code without PIC
        // (`.option pic0` after it), or neither.
        if (argument == "-KPIC" || argument == "-call_shared" ||
            argument == "-call_nonpic" || argument == "-non_shared") {
            std::erase(command.directives, ".option pic0");
            add_command_option(options, "m.abicalls", argument != "-non_shared",
                               std::string(argument));
            if (argument == "-call_nonpic") command.directives.emplace_back(".option pic0");
            continue;
        }
        if (argument == "-mrelax" || argument == "-mno-relax") {
            command.directives.emplace_back(argument == "-mrelax" ? ".option relax" : ".option norelax");
            continue;
        }
        if (argument == "-msym32" || argument == "-mno-sym32") {
            command.directives.emplace_back(argument == "-msym32" ? ".module sym32" : ".module nosym32");
            continue;
        }
        // The MIPS GPR width, which `.module gp=` also sets.
        if (argument == "-mgp32" || argument == "-mgp64") {
            command.directives.push_back(".module gp=" + std::string(argument.substr(4)));
            continue;
        }
        if (argument == "-mnan=2008" || argument == "-mnan=legacy") {
            add_command_option(options, "m.nan2008", argument == "-mnan=2008",
                               std::string(argument));
            continue;
        }
        if (argument == "-" ) {
            options.inputs.emplace_back(argument);
            continue;
        }
        const bool shared =
            argument == "--help" || argument == "--version" || argument == "-v" ||
            argument.starts_with("-o") || argument.starts_with("-I") ||
            argument.starts_with("-target") || argument.starts_with("-march") ||
            argument.starts_with("-mtune") || argument.starts_with("-mabi") ||
            argument.starts_with("-mprofile") || argument.starts_with("--model") ||
            (argument.starts_with("-m") && !argument.starts_with("-mmangling"));
        if (shared && common_option(argc, argv, index, options, diagnostics)) {
            continue;
        }
        if (!argument.empty() && argument.front() == '-') {
            diagnostics.command_error("unknown argument '" + std::string(argument) + "'");
            continue;
        }
        options.inputs.emplace_back(argument);
    }
    return diagnostics.errors() == 0;
}

std::string_view default_target() { return CROSS_DEFAULT_TARGET; }

std::string_view toolchain_version() {
    return "Cross toolchain 0.1.0 (language 0.9)";
}

void print_version() {
    std::cout << toolchain_version() << "\n"
                 "Default target: " << default_target() << "\n"
                 "Copyright (C) 2026 Cross contributors\n"
                 "License GPLv3+: GNU GPL version 3 or later (GPL-3.0-or-later)\n"
                 "Redistribution and warranty terms: LICENSE.\n";
}

void print_cc_help() {
    std::cout << R"(Usage: cc [options] [GROUP=]input.x ... [GROUP=]@FILE ...
  (without -E, -S, -c, or -o FILE, cc runs the inputs' $::eval items only)
  GROUP=PATH            compile PATH in compilation group GROUP
  GROUP=-OPTION         apply a -D, -U, -O, -f or -mdata-bases option to GROUP
  @FILE                 read arguments from FILE (GROUP=@FILE: inputs and options
                        of GROUP)
  -E                    preprocess only
  -S                    emit target assembly
  -c                    emit object code
  -emit-llvm            serialize optional debug/compatibility LLVM IR
  -emit-gimple          serialize GCC GIMPLE SSA for GIMPLE + RTL passes
  -emit-gimple=rtl      serialize optimized GIMPLE SSA for GCC RTL passes
  -o FILE               write output to FILE (- for standard output)
  -o NAME=FILE          declare output NAME of $::io::write as FILE
  -I DIR/-isystem DIR   add ordered source search directories
  -include FILE         process FILE before each input
  -imacros FILE         keep only the macros FILE defines
  -M/-MM                emit Make dependencies instead of source
  -MD/-MMD              emit source and a Make dependency file
  -MF FILE              set dependency output path (- for standard output)
  -MT TARGET/-MQ TARGET set dependency target (raw/Make-escaped)
  -MP                   add a phony target for each included or embedded file
  -O0/-Og/-O1/-O2/-O3/-Os/-Oz
                        select a model-defined optimization preset
  -O=NAME               select any loaded optimization preset
  -j [N]                use N code generation jobs per group (default 1)
                        omit N or use 0 for hardware concurrency
  -g, -g=NAME           emit debugging information per the profile's or the
                        named debug model entry
  -g0                   emit no debugging information
  -fwhole-program      internalize globals outside the program's external interface
  -fwhole-program-exports=FILE
                         preserve the listed link names under -fwhole-program;
                         repeatable, the files' names accumulate
  -fincremental-cache=DIR reuse eligible whole-program compilation results in DIR
  -fincremental-cache-size=BYTES
                         bound compiler-managed cache files (default 4 GiB)
  -fmark-cross-object    mark ELF output for ld --print-export-list
  -fno-emit-source-names omit the ELF source-name table
  -fOPTION/-fno-OPTION  set a registered common boolean option
  -fOPTION=VALUE        set a registered common valued option
  -ffixed-REG           reserve every view of REG from automatic allocation
  -WNAME/-Wno-NAME      enable or disable a warning or warning group, such as
                        -Wall, -Wextra, or -Wunused-variable
  -Werror, -Werror=NAME make every warning, or one, an error
  -Wfatal-errors        stop at the first error
  -Wno-error=NAME       keep a warning a warning under -Werror
  -w                    report no warnings
  -target TRIPLE        select a compiled-in target
  -march=CPU            select target instruction compatibility
  -mtune=CPU            select target scheduling and cost preferences
  -mFEATURE/-mno-FEATURE
                        enable or disable a registered target feature
  -mOPTION=VALUE        set a registered target option
  -mthumb, -marm        generate Thumb code or ARM code (default)
  -mabi=NAME            select a registered target ABI
  -mmangling=NAME       select a registered name-mangling model
  -mprofile=NAME        select a model profile
  -mdata-bases=NAME[,NAME...]
                        select data_base model entries; none selects none
  --model=FILE          load a named compiler-definition file
  --model-path=DIR      add a compiler-definition search directory
  --print-targets       list compiled-in target architectures
  --print-abis          list target ABI entries
  --print-models        list loaded model sources
  --print-model-entry=KIND:NAME
                        write a resolved replacement in model source
  --print-profiles      list model profiles
  --print-manglings     list name-mangling models
  --print-optimizations list loaded optimization presets
  --print-cpus          list the target's CPU entries
  --print-costs         list instruction costs for -march and -mtune
  --print-data-bases    list data_base model entries
  --print-init-tables   list init_table model entries
  --print-options[=CATEGORY]
                        list typed effective options and origins; CATEGORY
                        is all, optimization, common, target, or warning
  --print-attributes    list contextual [[attribute]] names
  --print-registers     list target register names, storage, and widths
  --print-keywords      list every reserved Cross keyword
  --print-builtins      list implemented $:: names and categories
  --print-instructions  list instruction built-ins
  --print-features      list feature queries
  --print-inlining      with -S or -c, list inline decisions and function sizes on standard error
  --print-call-interfaces
                        with -S or -c, list direct call interfaces on standard error
  --print-machine-after=NAME[,NAME...]
                        with -S or -c, print Machine IR to standard error
                        after each named target pass or point (selection,
                        allocation, final); all names every one
)";
}

void print_as_help() {
    std::cout << R"(Usage: as [options] input.s ...
  -o FILE               write the object to FILE (default a.out)
  -I DIR                search DIR for .include and .incbin files
  -target TRIPLE        select a compiled-in target
  -mprofile=NAME        select a model profile
  -march=CPU, -mipsN    select the CPU or ISA level
  -m[no-]relax          mark RISC-V sequences that the linker may shorten
                        (the default)
  -mabi=NAME            select a registered target ABI (32, 64, eabi, ...)
  -g, --gdwarf-2        generate DWARF line information for assembly source
  --traditional-format  use the native embedded MIPS ELF32 layout
  --trap, --break       select traps or breakpoints for MIPS divide checks
  -G N                  maximum MIPS small common object size (default 8)
  -32, -n32, -64        select the o32, n32 or n64 ABI and its ELF class
  -EB, -EL              select big- or little-endian output
  -mFEATURE/-mno-FEATURE
                        enable or disable a registered target feature
  -mnan=2008|legacy     select the NaN encoding
  -mgp32, -mgp64        assume 32- or 64-bit general registers
  -KPIC, -call_shared   assemble SVR4 PIC code, as after .abicalls
  -call_nonpic          assemble abicalls code without PIC
  -non_shared           assemble code without PIC
  -O0, -O1, -O2         keep every hazard nop, drop unneeded ones, or also
                        fill delay slots in .set reorder code (default -O2)
  --model=FILE          load a named compiler-definition file
  --model-path=DIR      add a compiler-definition search directory
  --fatal-warnings      treat warnings as errors
  -W, --no-warn         suppress warnings
)";
}

void print_cpp_help() {
    std::cout << R"(Usage: cpp [options] input.x ...
  -Dname[=value]        define a macro
  -Uname                undefine a macro
  -Ipath                add an include directory
  -isystem DIR          add a later-searched include directory
  -include FILE         process FILE before each input
  -imacros FILE         keep only the macros FILE defines
  -M/-MM                emit Make dependencies instead of source
  -MD/-MMD              emit source and a Make dependency file
  -MF FILE              set dependency output path (- for standard output)
  -MT TARGET/-MQ TARGET set dependency target (raw/Make-escaped)
  -MP                   add a phony target for each included or embedded file
  -ffile-prefix-map=OLD=NEW
                        spell source paths starting with OLD as NEW
  -WNAME/-Wno-NAME      enable or disable a warning, such as -Wno-cpp
  -Werror, -Werror=NAME make every warning, or one, an error
  -Wfatal-errors        stop at the first error
  -w                    report no warnings
  -target TRIPLE        select target macros
  -march=CPU            select target instruction compatibility
  -mtune=CPU            select target tuning
  -mOPTION/-mno-OPTION  set a registered target option
  -mabi=NAME            select target ABI macros
  -mmangling=NAME       select a name-mangling model
  -mprofile=NAME        select a model profile
  --model=FILE          load a named compiler-definition file
  --model-path=DIR      add a compiler-definition search directory
  -o FILE               write canonical Cross to FILE (- for standard output)
)";
}

} // namespace cross
