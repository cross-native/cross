// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/model_image.hpp"
#include "model/model_syntax.hpp"

#include "common/diagnostic.hpp"

#include <fstream>
#include <iostream>
#include <unordered_set>

namespace cross {

namespace {

void emit(std::ostream& out, std::string_view key, std::string_view bytes) {
    out << "    if (key == \"" << key << "\") {\n        static constexpr char data[] =\n";
    if (bytes.empty()) out << "            \"\"\n";
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i % 64 == 0) out << "            \"";
        const auto c = static_cast<unsigned char>(bytes[i]);
        out << '\\' << (c >> 6) << ((c >> 3) & 7) << (c & 7);
        if (i % 64 == 63 || i + 1 == bytes.size()) out << "\"\n";
    }
    out << "            ;\n        return {data, sizeof(data) - 1};\n    }\n";
}

} // namespace

int prepare(const char* path) {
    CompilerOptions options;
    options.target = default_target();
    options.print_models = true;
    Diagnostics diagnostics(std::cerr);
    if (!configure_models(options, diagnostics)) return 1;
    auto& registry = model_registry();
    std::ofstream out(path, std::ios::binary);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out << "#include <string_view>\nnamespace cross {\n"
           "std::string_view shipped_model_image(std::string_view key) {\n";
    ModelImage<true> common;
    common.common(registry);
    emit(out, {}, common.output);
    // Preserve source ranges for instruction bodies which a replacement
    // can inherit. A lookup never has to tokenize the other declarations.
    for (const auto& source : shipped_model_sources()) {
        if (source.instruction_architecture.empty()) continue;
        ModelImage<true> index;
        for (const auto& declaration : common.declarations(registry)) {
            const auto& first = declaration->first_definition();
            if (first.origin != source.name) continue;
            std::string_view name = first.canonical_name;
            auto offset = first.offset;
            auto line = first.line;
            index(name, offset, line);
        }
        emit(out, source.name, index.output);
    }
    std::unordered_set<std::string_view> seen;
    for (const auto* target : all_targets()) {
        const auto arch = target->architecture;
        if (!seen.insert(arch).second) continue;
        auto* table = registry.instruction_table(arch);
        if (!table) continue;
        auto abis = registry.abis();
        auto cpus = registry.cpus();
        const auto other = [arch](const auto& row) { return row.architecture != arch; };
        std::erase_if(abis, other);
        std::erase_if(cpus, other);
        for (std::size_t i = 0; i < abis.size(); ++i)
            abis[i].id.value = static_cast<std::uint32_t>(i);
        ModelImage<true> image;
        image(abis, cpus);
        auto copy = *table;
        image.registry_forms(copy);
        // Keep the directory together so a lookup need not touch the
        // pages containing the unrequested instruction bodies.
        ModelImage<true> directory;
        ModelImage<true> records;
        auto count = copy.entries.size();
        image(count);
        for (auto& row : copy.entries) {
            const auto& form = row.is_alias() ? copy.entries[row.alias_entry] : row;
            auto alternatives = row.x86 ? row.x86->alternatives.size() : 0;
            bool encoding = form.x86 && form.x86->encoding.has_value();
            auto encoded = static_cast<std::size_t>(&form - copy.entries.data());
            directory(row.name, row.mnemonic, encoded, encoding, alternatives);
            if (row.x86)
                for (auto& alternative : row.x86->alternatives) directory(alternative.mnemonic);
            const auto start = records.output.size();
            records(row);
            auto length = records.output.size() - start;
            directory(length);
        }
        image(directory.output, records.output);
        emit(out, arch, image.output);
    }
    out << "    return {};\n}\n} // namespace cross\n";
    out.close();
    return 0;
}

} // namespace cross

int main(int argc, char** argv) {
    return argc == 2 ? cross::prepare(argv[1]) : 1;
}
