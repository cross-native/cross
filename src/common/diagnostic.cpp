// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/diagnostic.hpp"

#include <algorithm>
#include <iostream>
#include <string>

namespace cross {

std::span<const WarningInfo, warning_count> warning_table() {
    static constexpr WarningInfo table[] = {
        {"address-of-packed-member", true,
         "taking the address of a packed member that may be under-aligned"},
        {"aligned-typedef-size", true,
         "typedef alignment adds padding beyond its record's size"},
        {"array-bounds", false, "subscripts outside an array or a single object"},
        {"cast-function-type", false, "explicit casts between incompatible function pointers"},
        {"conversion", false,
         "implicit integer conversions that may change a value"},
        {"cpp", true, "#warning directives"},
        {"enum-conversion", false,
         "implicit conversions to an enumeration, and comparisons of one, with a number or another enumeration"},
        {"float-conversion", false,
         "implicit conversions that lose floating precision"},
        {"format", false, "arguments that do not match a call's format string"},
        {"implicit-fallthrough", false,
         "a switch case that falls through into the next label"},
        {"int-to-pointer-cast", false, "explicit pointer casts from integers other than uptr or iptr"},
        {"invalid-noreturn", true, "control reaching the end of a noreturn function"},
        {"maybe-uninitialized", false,
         "reads of automatic objects that some path leaves unassigned"},
        {"missing-field-initializers", false, "trailing members omitted from a positional record initializer"},
        {"naked-tail-clobbers", true, "naked tail jumps to a callee that may change a preserved register"},
        {"namespace-shadow", false, "namespace members that hide a top-level name at its use"},
        {"pointer-to-int-cast", false, "explicit pointer casts to integers other than uptr or iptr"},
        {"profile-mismatch", true, "notes about stale sample profile records"},
        {"return-type", false, "control reaching the end of a non-void function"},
        {"sign-compare", false,
         "comparisons of integers of different signedness"},
        {"sign-conversion", false,
         "implicit conversions that may change the sign of an integer"},
        {"uninitialized", false,
         "reads of automatic objects that no path assigns"},
        {"unreachable-code", true, "statements that follow a transfer of control in their block"},
        {"unused-but-set-variable", false, "local variables that are set but never read"},
        {"unused-function", false, "static functions that nothing uses"},
        {"unused-parameter", false, "parameters that the function body does not use"},
        {"unused-variable", false, "local variables that nothing uses"},
        {"varargs", true, "variadic bindings passed again after a call may have advanced them"},
    };
    static_assert(std::size(table) == warning_count);
    return std::span<const WarningInfo, warning_count>(table);
}

std::optional<Warning> find_warning(std::string_view name) {
    const auto table = warning_table();
    for (std::size_t index = 0; index < table.size(); ++index)
        if (table[index].name == name) return static_cast<Warning>(index);
    return std::nullopt;
}

WarningPolicy::WarningPolicy() {
    const auto table = warning_table();
    for (std::size_t index = 0; index < table.size(); ++index)
        enabled[index] = table[index].enabled_by_default;
}

bool WarningPolicy::may_promote() const {
    if (inhibit) return false;
    if (all_errors) return true;
    for (std::size_t index = 0; index < enabled.size(); ++index)
        if (enabled[index] && error[index].value_or(false)) return true;
    return false;
}

Diagnostics::Diagnostics(std::ostream& stream, std::string_view tool)
    : stream_(stream), tool_(tool) {}

Diagnostics::Diagnostics(const Diagnostics& parent, DiagnosticBuffer& buffer)
    : stream_(parent.stream_), buffer_(&buffer), tool_(parent.tool_), policy_(parent.policy_),
      defer_warning_errors_(parent.defer_warning_errors_) {}

bool Diagnostics::probe(const std::function<bool()>& operation, std::string* failure) {
    DiagnosticBuffer buffer;
    Diagnostics trial(*this, buffer);
    const auto swap_state = [&] {
        using std::swap;
        swap(buffer_, trial.buffer_);
        swap(reported_, trial.reported_);
        swap(errors_, trial.errors_);
        swap(warning_errors_, trial.warning_errors_);
        swap(warnings_, trial.warnings_);
        swap(promoted_, trial.promoted_);
        swap(suppress_notes_, trial.suppress_notes_);
    };
    swap_state();
    try {
        const bool result = operation();
        swap_state();
        if (!result && failure) {
            for (const auto level : {DiagnosticLevel::Warning, DiagnosticLevel::Error}) {
                const auto first = std::ranges::find(buffer.reports_, level, &DiagnosticBuffer::Report::level);
                if (first != buffer.reports_.end()) *failure = first->message;
            }
        }
        return result;
    } catch (...) {
        swap_state();
        throw;
    }
}

void DiagnosticBuffer::replay(Diagnostics& diagnostics, Errors errors) const {
    std::set<std::tuple<const SourceFile*, std::size_t, unsigned, unsigned, std::string_view>> seen;
    bool suppress_notes = false;
    for (const auto& report : reports_) {
        if (report.level != DiagnosticLevel::Note) {
            suppress_notes = false;
            if (errors == Errors::OncePerLocation &&
                report.level == DiagnosticLevel::Error && report.location.valid()) {
                // A macro can supply many tokens at the same invocation.
                const auto site = report.location.file->logical_location(report.location);
                suppress_notes = !seen.emplace(site.file, site.offset, site.line, site.column,
                                                report.message).second;
            }
        }
        if (suppress_notes) continue;
        if (report.warning) diagnostics.warning(*report.warning, report.location, report.message);
        else if (report.command_note) diagnostics.command_note(report.message);
        else if (!report.file_position.empty()) diagnostics.file_error(report.file_position, report.message);
        else diagnostics.report(report.level, report.location, report.message);
    }
}

bool Diagnostics::first_report(SourceLocation location, std::string_view message) {
    if (!location.valid()) return true;
    // Explicit file positions have no byte offset.
    return reported_.emplace(location.file, location.offset, location.line, location.column, message).second;
}

void Diagnostics::report(DiagnosticLevel level, SourceLocation location,
                         std::string_view message) {
    if (buffer_)
        buffer_->reports_.push_back({level, location, std::string(message), {}, {}, false});
    if (level != DiagnosticLevel::Warning) {
        emit(level, location, message);
        return;
    }
    if (policy_.inhibit || !first_report(location, message)) {
        suppress_notes_ = true;
        return;
    }
    if (policy_.all_errors) {
        promoted_ = true;
        ++warning_errors_;
        emit(DiagnosticLevel::Error, location, std::string(message) + " [-Werror]");
        return;
    }
    emit(level, location, message);
}

void Diagnostics::warning(Warning warning, SourceLocation location,
                          std::string_view message) {
    if (buffer_)
        buffer_->reports_.push_back({DiagnosticLevel::Warning, location, std::string(message), warning, {}, false});
    const auto index = static_cast<std::size_t>(warning);
    if (!enabled(warning) || !first_report(location, message)) {
        suppress_notes_ = true;
        return;
    }
    const auto name = warning_name(warning);
    const bool error = policy_.error[index].value_or(policy_.all_errors);
    if (error) {
        ++warning_errors_;
        if (!policy_.error[index]) promoted_ = true;
    }
    emit(error ? DiagnosticLevel::Error : DiagnosticLevel::Warning, location,
         std::string(message) + (error ? " [-Werror=" : " [-W") + std::string(name) + "]");
}

void Diagnostics::emit(DiagnosticLevel level, SourceLocation location,
                       std::string_view message) {
    const char* label = "note";
    if (level == DiagnosticLevel::Note) {
        // The notes of a warning that was not reported go with it.
        if (suppress_notes_) return;
    } else {
        suppress_notes_ = false;
    }
    if (level == DiagnosticLevel::Warning) {
        label = "warning";
        ++warnings_;
    } else if (level == DiagnosticLevel::Error) {
        label = "error";
        ++errors_;
    }

    if (buffer_) return;

    const auto emit_line = [&](SourceLocation item, std::string_view item_label,
                               std::string_view item_message) {
        if (!item.valid()) {
            stream_ << tool_ << ": " << item_label << ": " << item_message
                    << '\n';
            return;
        }
        item = item.file->logical_location(item);
        const auto presumed = presumed_location(item);
        stream_ << (presumed.file->presumed_filename ? *presumed.file->presumed_filename : presumed.file->path.string())
                << ':';
        // Line 0 is the whole file (`file: error: ...`, as GNU tools print).
        if (presumed.line) {
            stream_ << presumed.line << ':';
            if (item.column) stream_ << item.column << ':';
        }
        stream_ << ' ' << item_label << ": " << item_message << '\n';
        const auto source_line = item.file->line(item.line);
        if (!source_line.empty()) {
            stream_ << source_line << '\n';
            const auto column = std::max(1U, item.column);
            stream_ << std::string(column - 1, ' ') << "^\n";
        }
    };

    emit_line(location, label, message);
    if (location.file && location.file->expansion_at(location.offset)) {
        if (const auto* token = location.file->token_origin_at(location.offset);
            token && token->span.valid() && token->identity.expansion.value == 0 &&
            (token->span.file != location.file || token->span.offset != location.offset)) {
            emit_line(token->span, "note", "token supplied from here");
        }
    }
    auto origin = location;
    for (unsigned depth = 0; origin.valid() && depth < 64; ++depth) {
        const auto* expansion = origin.file->expansion_at(origin.offset);
        if (!expansion) break;
        if (expansion->kind == SourceExpansion::Kind::SyntaxExtension) {
            emit_line(expansion->invocation, "note",
                      "in expansion of syntax '" + expansion->macro_name + "'");
            emit_line(expansion->definition, "note",
                      "syntax '" + expansion->macro_name + "' defined here");
            if (expansion->expander.valid())
                emit_line(expansion->expander, "note", "syntax expander defined here");
        } else {
            emit_line(expansion->invocation, "note",
                      "in expansion of procedural macro '" +
                          expansion->macro_name + "'");
            emit_line(expansion->definition, "note",
                      "procedural macro '" + expansion->macro_name +
                          "' defined here");
        }
        origin = expansion->invocation;
    }
    if (level == DiagnosticLevel::Error && policy_.fatal_errors) throw FatalDiagnostic{};
}

void Diagnostics::error(SourceLocation location, std::string_view message) {
    report(DiagnosticLevel::Error, location, message);
}

void Diagnostics::warning(SourceLocation location, std::string_view message) {
    report(DiagnosticLevel::Warning, location, message);
}

void Diagnostics::note(SourceLocation location, std::string_view message) {
    report(DiagnosticLevel::Note, location, message);
}

void Diagnostics::command_error(std::string_view message) {
    error({}, message);
}

void Diagnostics::command_note(std::string_view message) {
    suppress_notes_ = false;
    if (buffer_)
        buffer_->reports_.push_back({DiagnosticLevel::Note, {}, std::string(message), {}, {}, true});
    else note({}, message);
}

void Diagnostics::file_error(std::string_view position,
                             std::string_view message) {
    ++errors_;
    suppress_notes_ = false;
    if (buffer_) {
        buffer_->reports_.push_back({DiagnosticLevel::Error, {}, std::string(message), {}, std::string(position), false});
        return;
    }
    stream_ << position << ": error: " << message << '\n';
    if (policy_.fatal_errors) throw FatalDiagnostic{};
}

} // namespace cross
