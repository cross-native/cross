// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/model_image.hpp"

#include "model/model_syntax.hpp"

#include <mutex>

namespace cross {

struct InstructionTable::Prepared {
    struct Row {
        std::string_view name, mnemonic, body;
        std::once_flag once;
        std::unique_ptr<ModelInstruction> value;
    };
    struct Group {
        std::vector<std::pair<std::size_t, std::size_t>> indices;
        std::once_flag once;
        std::vector<X86Form> forms;
    };
    std::vector<Row> rows;
    std::unordered_map<std::string_view, Group> encodings;
    explicit Prepared(std::size_t count) : rows(count) {}
};

std::size_t InstructionTable::size() const {
    return prepared ? prepared->rows.size() : entries.size();
}

const ModelInstruction& InstructionTable::entry(std::size_t index) const {
    if (!prepared) return entries[index];
    auto& row = prepared->rows[index];
    std::call_once(row.once, [&] {
        ModelImage<false> data;
        data.input = row.body;
        auto decoded = std::make_unique<ModelInstruction>();
        data(*decoded);
        row.value = std::move(decoded);
    });
    return *row.value;
}

std::string_view InstructionTable::mnemonic_for(std::string_view name) const {
    if (prepared) {
        for (const auto& row : prepared->rows) if (row.name == name) return row.mnemonic;
    } else {
        for (const auto& row : entries) if (row.name == name) return row.mnemonic;
    }
    return {};
}

std::span<const InstructionTable::X86Form> InstructionTable::x86_forms(std::string_view mnemonic) const {
    if (!prepared) {
        const auto found = x86_encodings.find(mnemonic);
        if (found == x86_encodings.end()) return {};
        return found->second;
    }
    const auto found = prepared->encodings.find(mnemonic);
    if (found == prepared->encodings.end()) return {};
    auto& group = found->second;
    std::call_once(group.once, [&] {
        std::vector<X86Form> decoded;
        decoded.reserve(group.indices.size());
        for (const auto& [index, alternative] : group.indices) {
            const auto& row = entry(index);
            const auto& encoding = alternative ? row.x86->alternatives[alternative - 1].form : *row.x86->encoding;
            decoded.push_back({&encoding, &row});
        }
        group.forms = std::move(decoded);
    });
    return group.forms;
}

void read_catalog(InstructionTable& table, std::string_view image) {
    ModelImage<false> reader;
    reader.input = image;
    reader.registry_forms(table);
    std::size_t count{};
    std::string_view directory, records;
    reader(count, directory, records);
    reader.input = directory;
    table.forms.reserve(count);
    table.prepared = std::make_shared<InstructionTable::Prepared>(count);
    for (std::size_t i = 0; i < count; ++i) {
        std::string_view name, mnemonic;
        std::size_t encoded{}, alternatives{}, length{};
        bool encoding{};
        reader(name, mnemonic, encoded, encoding, alternatives);
        for (std::size_t j = 0; j < alternatives; ++j) {
            std::string_view spelling;
            reader(spelling);
            table.prepared->encodings[spelling].indices.emplace_back(i, j + 1);
        }
        reader(length);
        auto& row = table.prepared->rows[i];
        row.name = name;
        row.mnemonic = mnemonic;
        row.body = records.substr(0, length);
        records.remove_prefix(length);
        if (!alternatives) table.forms[mnemonic].push_back(i);
        if (encoding) table.prepared->encodings[mnemonic].indices.emplace_back(encoded, 0);
    }
}

// Changing costs on the first form preserves selection, expansions,
// aliases and builtin identities. Any structural edit can affect other
// instructions, so let complete_table check the edited catalog as a unit.
static bool preserves_forms(const InstructionTable& table, const ModelDeclaration& item) {
    if (item.domain != "instruction") return true;
    const auto& first = item.first_definition();
    if (!first.origin.starts_with("shipped:")) return false;
    if (!item.previous) return false;
    const auto same = [](const auto& a, const auto& b) {
        for (const auto& [key, property] : a) {
            if (key == "latency" || key == "issue") continue;
            if (!b.contains(key) || b.at(key).value != property.value) return false;
        }
        return true;
    };
    const auto& old = first.resolved_body().properties;
    const auto& now = item.resolved_body().properties;
    if (!same(old, now) || !same(now, old)) return false;
    const auto group = table.forms.find(table.mnemonic_for(item.canonical_name));
    if (group == table.forms.end()) return false;
    const auto& row = table.entry(group->second.front());
    return row.name == item.canonical_name && !row.is_alias() && !row.compressed &&
           (!row.x86 || row.x86->locked_mnemonic.empty());
}

void prepare_edits(InstructionTable& table, std::span<const std::shared_ptr<ModelDeclaration>> declarations) {
    for (const auto& item : declarations) {
        if (preserves_forms(table, *item)) continue;
        table.entries.resize(table.size());
        for (std::size_t i = 0; i < table.size(); ++i) {
            ModelImage<false> record;
            record.input = table.prepared->rows[i].body;
            record(table.entries[i]);
        }
        table.prepared.reset();
        table.forms.clear();
        return;
    }
}

void replace_instruction(InstructionTable& table, ModelInstruction&& replacement) {
    if (!table.prepared) {
        auto row = std::ranges::find(table.entries, replacement.name, &ModelInstruction::name);
        if (row == table.entries.end()) throw std::logic_error("missing prepared instruction");
        *row = std::move(replacement);
        return;
    }
    // prepare_edits has decoded this row. Configuration is still serial.
    const auto index = table.forms.at(replacement.mnemonic).front();
    auto& row = *table.prepared->rows[index].value;
    row.origin = std::move(replacement.origin);
    row.line = replacement.line;
    row.property_lines = std::move(replacement.property_lines);
    row.latency = replacement.latency;
    row.issue = replacement.issue;
    for (auto& cost : table.costs) {
        if (cost.name != row.mnemonic) continue;
        cost.latency = row.latency.value_or(1);
        cost.issue = row.issue.value_or(1);
    }
}

bool ModelRegistry::restore_shipped(const CompilerOptions& options) {
    if (!options.model_files.empty() || !options.model_paths.empty() ||
        !options.print_model_entries.empty()) return false;
    if (!prepared_files_.empty()) return false;
    if (!prepared_architecture_.empty())
        return selected_model_architecture(*this, options) == prepared_architecture_;
    if (!origins_.empty()) return false;
    ModelImage<false> reader;
    reader.input = shipped_model_image({});
    if (reader.input.empty()) return false;

    ModelRegistry next(false);
    reader.common(next);
    const auto arch = selected_model_architecture(next, options);
    if (!arch || arch->empty()) return false;
    reader.input = shipped_model_image(*arch);
    if (reader.input.empty()) return false;
    reader(next.abis_, next.cpus_);
    auto& table = next.instruction_tables_.emplace_back();
    read_catalog(table, reader.input);
    next.prepared_architecture_ = *arch;
    next.install_instruction_tables();
    *this = std::move(next);
    return true;
}

} // namespace cross
