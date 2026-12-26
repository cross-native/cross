// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/source.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace cross {

enum class DiagnosticLevel { Note, Warning, Error };

// The selectable warnings, in the order of warning_table().
enum class Warning : std::uint8_t {
    AddressOfPackedMember,
    AlignedTypedefSize,
    ArrayBounds,
    CastFunctionType,
    Conversion,
    Cpp,
    EnumConversion,
    FloatConversion,
    Format,
    ImplicitFallthrough,
    IntToPointerCast,
    InvalidNoreturn,
    MaybeUninitialized,
    MissingFieldInitializers,
    NakedTailClobbers,
    NamespaceShadow,
    PointerToIntCast,
    ProfileMismatch,
    ReturnType,
    SignCompare,
    SignConversion,
    Uninitialized,
    UnreachableCode,
    UnusedButSetVariable,
    UnusedFunction,
    UnusedParameter,
    UnusedVariable,
    Varargs,
};

struct WarningInfo {
    // The -W spelling without "-W".
    std::string_view name;
    bool enabled_by_default{};
    std::string_view description;
};
inline constexpr std::size_t warning_count = static_cast<std::size_t>(Warning::Varargs) + 1;
std::span<const WarningInfo, warning_count> warning_table();
inline std::string_view warning_name(Warning warning) {
    return warning_table()[static_cast<std::size_t>(warning)].name;
}
std::optional<Warning> find_warning(std::string_view name);

// The resolved -W, -Werror, and -w settings.
struct WarningPolicy {
    WarningPolicy();
    std::array<bool, warning_count> enabled{};
    // -Werror=NAME (true) and -Wno-error=NAME (false) override all_errors.
    std::array<std::optional<bool>, warning_count> error{};
    // -Werror: every warning is an error.
    bool all_errors{};
    bool fatal_errors{};
    [[nodiscard]] bool may_promote() const;
    // -w: no warnings at all.
    bool inhibit{};
};

// Unwind to the driver after printing the first error under -Wfatal-errors.
struct FatalDiagnostic {};

class Diagnostics;

class DiagnosticBuffer {
public:
    [[nodiscard]] bool empty() const { return reports_.empty(); }
    enum class Errors { All, OncePerLocation };
    void replay(Diagnostics& diagnostics, Errors errors = Errors::All) const;

private:
    friend class Diagnostics;
    struct Report {
        DiagnosticLevel level;
        SourceLocation location;
        std::string message;
        std::optional<Warning> warning;
        std::string file_position;
        bool command_note{};
    };
    std::vector<Report> reports_;
};

class Diagnostics {
public:
    // `tool` prefixes diagnostics that have no source position.
    explicit Diagnostics(std::ostream& stream, std::string_view tool = "cc");

    Diagnostics(const Diagnostics& parent, DiagnosticBuffer& buffer);
    // Try an operation whose diagnostics should be discarded. FAILURE takes
    // the first error, or else warning, of one that fails.
    bool probe(const std::function<bool()>& operation, std::string* failure = nullptr);

    void report(DiagnosticLevel level, SourceLocation location,
                std::string_view message);
    void error(SourceLocation location, std::string_view message);
    // An uncategorized warning: -w drops it and -Werror makes it an error.
    void warning(SourceLocation location, std::string_view message);
    // A selectable warning, reported only while it is enabled.
    void warning(Warning warning, SourceLocation location, std::string_view message);
    void note(SourceLocation location, std::string_view message);
    void command_error(std::string_view message);
    // A note that belongs to no source position.
    void command_note(std::string_view message);
    // An error at a "file:line" position of a file that is not Cross source,
    // such as a model file.
    void file_error(std::string_view position, std::string_view message);

    void set_warning_policy(const WarningPolicy& policy) { policy_ = policy; }
    [[nodiscard]] bool enabled(Warning warning) const {
        return !policy_.inhibit && policy_.enabled[static_cast<std::size_t>(warning)];
    }
    // Whether -Werror made a warning an error.
    [[nodiscard]] bool promoted_warnings() const { return promoted_; }

    // Analysis and lowering can continue after a warning promoted on valid
    // input. Output gates always consult the complete count with failed().
    void defer_warning_errors(bool defer) { defer_warning_errors_ = defer; }
    [[nodiscard]] bool failed() const { return errors_ != 0; }
    [[nodiscard]] unsigned errors() const {
        return defer_warning_errors_ ? errors_ - warning_errors_ : errors_;
    }
    [[nodiscard]] unsigned warnings() const { return warnings_; }

private:
    void emit(DiagnosticLevel level, SourceLocation location, std::string_view message);
    // False for a warning already reported at this position, such as one in
    // each instance of a generic function.
    bool first_report(SourceLocation location, std::string_view message);

    std::ostream& stream_;
    DiagnosticBuffer* buffer_{};
    std::string tool_;
    WarningPolicy policy_;
    std::set<std::tuple<const SourceFile*, std::size_t, unsigned, unsigned, std::string>> reported_;
    unsigned errors_{};
    unsigned warnings_{};
    unsigned warning_errors_{};
    bool defer_warning_errors_{};
    bool promoted_{};
    // Notes after a warning that was not reported are dropped with it.
    bool suppress_notes_{};
};

} // namespace cross
