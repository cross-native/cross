// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/model_syntax.hpp"
#include "model/inheritance.hpp"
#include "common/diagnostic.hpp"

#include <ostream>

namespace cross {
namespace {

void quote(std::ostream& out, std::string_view text) {
    out << '"';
    for (const char ch : text) {
        switch (ch) {
        case '"': out << "\\\""; break;
        case '\\': out << "\\\\"; break;
        case '\n': out << "\\n"; break;
        case '\r': out << "\\r"; break;
        case '\t': out << "\\t"; break;
        default: out << ch;
        }
    }
    out << '"';
}

void strings(std::ostream& out, const std::vector<std::string>& list) {
    out << '[';
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (i) out << ", ";
        quote(out, list[i]);
    }
    out << ']';
}

void write_value(std::ostream& out, const ModelValue& value) {
    switch (value.kind) {
    case ModelValue::Kind::Text: quote(out, value.text); break;
    case ModelValue::Kind::Integer:
        if (value.negative) out << '-';
        out << value.integer;
        break;
    case ModelValue::Kind::Boolean: out << (value.boolean ? "true" : "false"); break;
    case ModelValue::Kind::List: strings(out, value.list); break;
    case ModelValue::Kind::Groups:
        out << '[';
        for (std::size_t i = 0; i < value.groups.size(); ++i) {
            if (i) out << ", ";
            strings(out, value.groups[i]);
        }
        out << ']';
        break;
    }
}

void write_properties(std::ostream& out, const ModelProperties& properties, std::string_view indent) {
    for (const auto& [name, property] : properties) {
        out << indent << name << " = ";
        write_value(out, property.value);
        out << ";\n";
    }
}

void write_blocks(std::ostream& out, std::string_view kind, const std::vector<AbiNestedBlock>& blocks) {
    for (const auto& block : blocks) {
        out << "    " << kind << ' ';
        quote(out, block.name);
        out << " {\n";
        write_properties(out, block.properties, "        ");
        out << "    }\n";
    }
}

} // namespace

bool ModelRegistry::print_entry(std::ostream& out, std::string_view query, const TargetInfo& target,
                                std::string_view triple, Diagnostics& diagnostics) const {
    const auto colon = query.find(':');
    if (colon == query.npos || !colon || colon + 1 == query.size()) {
        diagnostics.command_error("--print-model-entry expects KIND:NAME");
        return false;
    }
    const auto kind = query.substr(0, colon);
    auto name = query.substr(colon + 1);
    const AbiEntry* abi{};
    if (kind == "abi") {
        abi = find_abi(target.architecture, name, triple);
        if (abi) name = abi->canonical_name;
    }
    const auto lookup = [&](std::string_view spelling, const AbiEntry* instance = nullptr) -> const ModelDeclaration* {
        for (const auto& item : declarations_) {
            if (item->domain != kind || item->canonical_name != spelling ||
                (!item->architecture.empty() && item->architecture != target.architecture)) continue;
            if (instance) {
                const auto& properties = item->resolved_body().properties;
                const auto width = properties.find("address_bits");
                if (width != properties.end() && width->second.value.integer != instance->address_bits) continue;
            }
            return item.get();
        }
        return nullptr;
    };
    const auto* entry = lookup(name, abi);
    if (!entry) {
        diagnostics.command_error("unknown model entry '" + std::string(query) + "' for " + std::string(triple));
        return false;
    }
    out << kind << ' ';
    quote(out, name);
    out << " {\n    replaces = true;\n";
    if (kind == "optimization" || kind == "cpu") {
        const auto graph = inheritance_graph(*entry, [&](const ModelDeclaration& item, std::string_view base) {
            if (item.previous && base == item.canonical_name) return static_cast<const ModelDeclaration*>(item.previous.get());
            return lookup(base);
        });
        ModelBody flat;
        std::optional<std::vector<std::string>> targets;
        for (const auto& [item, depth] : graph) {
            for (const auto& [key, property] : item->body.properties) {
                if (key == "features") continue;
                if (key != "targets") {
                    flat.properties.add(key, property);
                    continue;
                }
                const auto& value = property.value;
                if (value.kind == ModelValue::Kind::Text) targets.emplace();
                else if (!value.list.empty()) {
                    if (!targets) targets = value.list;
                    else std::erase_if(*targets, [&](const auto& t) {
                        return std::ranges::find(value.list, t) == value.list.end();
                    });
                }
            }
            const auto collect = [](auto& result, const auto& blocks) {
                for (const auto& block : blocks) {
                    if (std::ranges::find(result, block.name, &AbiNestedBlock::name) == result.end())
                        result.push_back(block);
                }
            };
            collect(flat.instructions, item->body.instructions);
            collect(flat.caches, item->body.caches);
            collect(flat.memories, item->body.memories);
        }
        write_properties(out, flat.properties, "    ");
        if (kind == "cpu") {
            const auto cpu = resolve_cpu(target, *find_cpu(target.architecture, name));
            out << "    features = ";
            strings(out, cpu.features);
            out << ";\n";
        }
        if (targets) {
            out << "    targets = ";
            if (targets->empty()) out << "none";
            else strings(out, *targets);
            out << ";\n";
        }
        write_blocks(out, "instruction", flat.instructions);
        write_blocks(out, "cache", flat.caches);
        write_blocks(out, "memory", flat.memories);
    } else {
        const auto& body = entry->resolved_body();
        write_properties(out, body.properties, "    ");
        write_blocks(out, "field", body.blocks.fields);
        write_blocks(out, "bank", body.blocks.banks);
        write_blocks(out, "rule", body.blocks.rules);
        write_blocks(out, "variadic_state", body.blocks.variadic_states);
        write_blocks(out, "variadic_shadow", body.blocks.variadic_shadows);
        if (body.mangling) {
            for (const auto& [key, spelling] : body.mangling->spellings)
                out << "    " << spelling << '\n';
        }
    }
    out << "}\n";
    return true;
}

} // namespace cross
