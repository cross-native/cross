// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/source.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <utility>

namespace cross {

ValueBinding::~ValueBinding() {
    if (!placement && !declaration_source && !enumeration) return;
    detail::OwnerRelease::run([&](detail::OwnerRelease& release) {
        release.take(placement);
        release.take(declaration_source);
        enumeration.reset();
    });
}

ValuePlacementIdentity::~ValuePlacementIdentity() {
    if (!source_binding) return;
    detail::OwnerRelease::run([&](detail::OwnerRelease&) { source_binding.reset(); });
}

namespace {
std::string hex_unit(std::string_view unit) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(unit.size() * 2);
    for (const char character : unit) {
        const auto byte = static_cast<unsigned char>(character);
        result.push_back(digits[byte >> 4]);
        result.push_back(digits[byte & 15]);
    }
    return result;
}
} // namespace

std::string fresh_identifier_name(const FreshIdentifier& identifier) {
    // The '$' marker is not legal in a written Cross identifier. This
    // internal spelling is derived from the opaque identity, never the token's
    // visible prefix, and cannot be selected by ordinary source text.
    return "$fresh$" + hex_unit(identifier.source_unit) + '_' +
           std::to_string(identifier.expansion.value) + '_' +
           std::to_string(identifier.ordinal);
}

std::string fresh_identifier_link_stem(const FreshIdentifier& identifier) {
    // Object-file names are a separate serialization boundary. Keep the
    // complete source-unit bytes so separate compilation groups do not share
    // a stem merely because their local expansion counters restart.
    return "__cross_gensym_" + hex_unit(identifier.source_unit) + '_' +
           std::to_string(identifier.expansion.value) + '_' +
           std::to_string(identifier.ordinal);
}

struct SourceFile::Contents {
    explicit Contents(std::string source_text) : text(std::move(source_text)) {
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '\n') line_starts.push_back(i + 1);
        }
    }

    std::string text;
    std::vector<std::size_t> line_starts{0};
};

SourceFile::SourceFile(std::filesystem::path source_path, std::string source_text,
                       std::vector<SourceExpansion> source_expansions,
                       std::vector<SourceTokenOrigin> source_token_origins,
                       std::vector<SourceLocation> source_line_origins,
                       std::vector<SourceUnitRange> source_line_units,
                       std::vector<ColumnOrigin> source_column_origins)
    : contents_(std::make_shared<const Contents>(std::move(source_text))),
      path(std::move(source_path)), text(contents_->text), line_starts(contents_->line_starts),
      expansions(std::move(source_expansions)),
      line_origins(std::move(source_line_origins)),
      column_origins(std::move(source_column_origins)),
      line_units(std::move(source_line_units)),
      token_origins(std::move(source_token_origins)) {}

SourceFile::SourceFile(std::filesystem::path source_path, const SourceFile& snapshot)
    : contents_(snapshot.contents_), path(std::move(source_path)),
      text(contents_->text), line_starts(contents_->line_starts) {}

std::string SourceFile::source_unit_at(unsigned number) const {
    if (number != 0) {
        const auto range = std::lower_bound(line_units.begin(), line_units.end(), number,
            [](const SourceUnitRange& unit, unsigned line) { return unit.last_line < line; });
        if (range != line_units.end() && !range->name.empty()) return range->name;
    }
    return path.generic_string();
}

SourceLocation SourceFile::logical_location(SourceLocation location) const {
    if (location.line == 0 || location.line > line_origins.size() ||
        !line_origins[location.line - 1].valid()) return location;
    const auto column = std::max(1U, location.column);
    const auto found = std::upper_bound(column_origins.begin(), column_origins.end(),
        std::pair{location.line, column}, [](const auto& position, const ColumnOrigin& entry) {
            return position < std::pair{entry.line, entry.column};
        });
    auto result = line_origins[location.line - 1];
    unsigned shift = column - 1;
    if (found != column_origins.begin() && std::prev(found)->line == location.line) {
        const auto& entry = *std::prev(found);
        result = entry.origin;
        shift = entry.expansion ? 0 : column - entry.column;
    }
    result.column += shift;
    result.offset += shift;
    return result;
}

const SourceTokenOrigin* SourceFile::source_token_origin_at(std::size_t offset) const {
    const auto found = std::lower_bound(token_origins.begin(), token_origins.end(), offset,
        [](const SourceTokenOrigin& origin, std::size_t position) {
            return origin.end <= position;
        });
    return found != token_origins.end() && found->begin <= offset
        ? &*found : nullptr;
}

const TokenOrigin* SourceFile::token_origin_at(std::size_t offset) const {
    if (const auto* found = source_token_origin_at(offset)) return &found->origin;
    return nullptr;
}

TokenOrigin token_origin(SourceLocation location) {
    if (location.file) {
        if (const auto* origin = location.file->token_origin_at(location.offset)) return *origin;
    }
    return {location, {location.file, location.offset, {}, 0}, {}, {}, 0, {}};
}

const SourceExpansion* SourceFile::expansion_at(std::size_t offset) const {
    const SourceExpansion* best{};
    for (const auto& expansion : expansions) {
        // A parser error at the synthetic end token still belongs to the
        // expansion that supplied the final nonempty source fragment.
        const bool at_final_end = offset == text.size() &&
            expansion.end == text.size() && expansion.begin < expansion.end;
        if (offset < expansion.begin || (offset >= expansion.end && !at_final_end)) continue;
        if (!best ||
            expansion.end - expansion.begin < best->end - best->begin) {
            best = &expansion;
        }
    }
    return best;
}

std::string_view SourceFile::line(unsigned number) const {
    if (number == 0 || number > line_starts.size()) {
        return {};
    }
    const auto begin = line_starts[number - 1];
    auto end = text.find('\n', begin);
    if (end == std::string::npos) {
        end = text.size();
    }
    if (end > begin && text[end - 1] == '\r') {
        --end;
    }
    return std::string_view(text).substr(begin, end - begin);
}

std::string path_identity(const std::filesystem::path& path) {
    std::error_code error;
    const auto canonical = std::filesystem::weakly_canonical(path, error);
    return (error ? path.lexically_normal() : canonical).generic_string();
}

const std::string& SourceManager::identity(const std::filesystem::path& path) {
    const auto [entry, inserted] = identities_.try_emplace(path.generic_string());
    if (inserted) {
        if (snapshots_) {
            const std::lock_guard lock(snapshots_->snapshot_mutex_);
            entry->second = snapshots_->identity(path);
        } else entry->second = path_identity(path);
    }
    return entry->second;
}

bool SourceManager::regular_file(const std::filesystem::path& path) {
    const auto [entry, inserted] = regular_files_.try_emplace(path.generic_string());
    if (inserted) {
        if (snapshots_) {
            const std::lock_guard lock(snapshots_->snapshot_mutex_);
            entry->second = snapshots_->regular_file(path);
        } else {
            std::error_code error;
            entry->second = std::filesystem::is_regular_file(path, error);
        }
    }
    return entry->second;
}

std::string make_escape(std::string_view spelling) {
    std::string result;
    for (const char ch : spelling) {
        if (ch == ' ' || ch == '#' || ch == ':') result += '\\';
        if (ch == '$') result += '$';
        result += ch;
    }
    return result;
}

SourceFile* SourceManager::load(const std::filesystem::path& path,
                                std::string& error) {
    const auto& key = identity(path);
    if (const auto found = loaded_.find(key); found != loaded_.end())
        return store(std::make_unique<SourceFile>(path, *found->second));
    if (snapshots_) {
        const SourceFile* snapshot;
        {
            const std::lock_guard lock(snapshots_->snapshot_mutex_);
            const auto found = snapshots_->loaded_.find(key);
            snapshot = found != snapshots_->loaded_.end()
                ? found->second : snapshots_->load(path, error);
        }
        if (!snapshot) return nullptr;
        auto* file = store(std::make_unique<SourceFile>(path, *snapshot));
        loaded_.emplace(key, file);
        return file;
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "cannot open input file '" + path.string() + "'";
        return nullptr;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (!input.good() && !input.eof()) {
        error = "cannot read input file '" + path.string() + "'";
        return nullptr;
    }
    auto* file = store(std::make_unique<SourceFile>(path, buffer.str()));
    loaded_.emplace(key, file);
    loaded_paths_.push_back(path);
    return file;
}

const SourceFile* SourceManager::line_filename(const std::string& name) {
    if (snapshots_) {
        const std::lock_guard lock(snapshots_->snapshot_mutex_);
        return snapshots_->line_filename(name);
    }
    const auto [entry, inserted] = line_filenames_.try_emplace(name);
    if (inserted) {
        auto* file = store(std::make_unique<SourceFile>(name, ""));
        file->presumed_filename = &entry->first;
        entry->second = file;
    }
    return entry->second;
}

SourceFile* SourceManager::store(std::unique_ptr<SourceFile> file) {
    files_.push_back(std::move(file));
    return files_.back().get();
}

void SourceManager::retain_files(SourceManager& worker) {
    files_.insert(files_.end(), std::make_move_iterator(worker.files_.begin()),
                  std::make_move_iterator(worker.files_.end()));
    worker.files_.clear();
    worker.loaded_.clear();
}

SourceFile* SourceManager::add(
    std::filesystem::path path, std::string text,
    std::vector<SourceExpansion> expansions,
    std::vector<SourceTokenOrigin> token_origins,
    std::vector<SourceLocation> line_origins,
    std::vector<SourceUnitRange> line_units,
    std::vector<ColumnOrigin> column_origins) {
    return store(std::make_unique<SourceFile>(
        std::move(path), std::move(text), std::move(expansions),
        std::move(token_origins), std::move(line_origins),
        std::move(line_units), std::move(column_origins)));
}

bool write_file(const std::filesystem::path& path, std::string_view text,
                std::string& error) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        error = "cannot open output file '" + path.string() + "'";
        return false;
    }
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!output) {
        error = "cannot write output file '" + path.string() + "'";
        return false;
    }
    return true;
}

std::string quote_command_arg(std::string_view value) {
    const auto safe = [](char ch) {
        return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
               (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '+' ||
               ch == '=' || ch == ',' || ch == '.' || ch == '/' || ch == '\\' ||
               ch == ':' || ch == '<' || ch == '>';
    };
    if (!value.empty() && std::all_of(value.begin(), value.end(), safe)) {
        return std::string(value);
    }
    std::string result = "\"";
    unsigned slashes = 0;
    for (char ch : value) {
        if (ch == '\\') {
            ++slashes;
            continue;
        }
        if (ch == '"') {
            result.append(slashes * 2 + 1, '\\');
            result.push_back('"');
            slashes = 0;
            continue;
        }
        result.append(slashes, '\\');
        slashes = 0;
        result.push_back(ch);
    }
    result.append(slashes * 2, '\\');
    result.push_back('"');
    return result;
}

SourceLocation presumed_location(SourceLocation written) {
    if (!written.file || written.file->line_directives.empty()) return written;
    const auto& directives = written.file->line_directives;
    const auto after = std::upper_bound(directives.begin(), directives.end(), written.line,
        [](unsigned line, const SourceFile::LineDirective& directive) {
            return line < directive.physical_line;
        });
    if (after != directives.begin()) {
        const auto& directive = *std::prev(after);
        written.file = directive.presumed_file;
        written.line = directive.presumed_line + (written.line - directive.physical_line);
    }
    return written;
}

SourceLocation written_location(SourceLocation location) {
    for (unsigned depth = 0; location.valid() && depth < 64; ++depth) {
        const auto* file = location.file;
        if (const auto* expansion = file->expansion_at(location.offset);
            expansion && expansion->invocation.valid()) {
            location = expansion->invocation;
            continue;
        }
        if (location.line != 0 && location.line <= file->line_origins.size() &&
            file->line_origins[location.line - 1].valid())
            return presumed_location(file->logical_location(location));
        if (const auto* token = file->token_origin_at(location.offset);
            token && token->span.valid() && token->span.file != file) {
            location = token->span;
            continue;
        }
        break;
    }
    return presumed_location(location);
}

} // namespace cross
