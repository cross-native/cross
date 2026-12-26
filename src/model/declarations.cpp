// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/model_syntax.hpp"

#include "common/diagnostic.hpp"
#include "model/inheritance.hpp"

#include <map>
#include <set>

namespace cross {

std::string ModelDeclaration::description() const {
    std::string result = domain + " '" + canonical_name + "'";
    for (std::size_t i = 0; i < inherits.size(); ++i) {
        result += (i == 0 ? " inheriting '" : ", '") + inherits[i] + "'";
    }
    return result;
}

namespace {

bool local_property(std::string_view name) {
    return name == "aliases" || name == "private_carrier_bits" ||
           name == "elf_abi_tag" || name == "bare_elf_traditional_format" ||
           name == "compilation_selectable" ||
           name == "function_selectable";
}

bool set_property(std::string_view name) {
    return name == "features" || name == "call_clobbers" || name == "pic_call_clobbers" ||
           name == "call_preserved_views" || name == "reserved_registers" ||
           name == "default_for" || name == "fp_traps" || name == "known_registers" ||
           name == "tls_models";
}

using Bases = std::vector<std::shared_ptr<const ModelDeclaration>>;
using Graph = std::vector<std::pair<const ModelDeclaration*, unsigned>>;

struct Property {
    const ModelProperty* item;

    bool operator==(Property other) const {
        return item->removed == other.item->removed && item->value == other.item->value;
    }
};

std::optional<std::string> merge_properties(const ModelDeclaration& entry, const Bases& bases,
                                            const Graph& graph, ModelBody& result) {
    for (const auto& [key, property] : entry.body.properties) {
        if (!property.removed) {
            result.properties.add(key, property);
        } else if (local_property(key) || std::ranges::none_of(bases, [&](const auto& base) {
            return base->resolved_body().properties.contains(key);
        })) {
            return "cannot remove missing inherited property '" + key + "'";
        }
    }
    const auto values = [](const ModelDeclaration& owner) {
        std::map<std::string, Property> scalar;
        for (const auto& [key, property] : owner.body.properties) {
            if (!local_property(key) && !set_property(key)) scalar.emplace(key, Property{&property});
        }
        return scalar;
    };
    auto problem = nearest_definitions(graph, values,
        [&](const auto& key, Property property, const ModelDeclaration& owner) {
            if (&owner != &entry && !property.item->removed) {
                auto inherited = *property.item;
                inherited.line = entry.line;
                result.properties.add(key, std::move(inherited));
            }
        }, [](const auto& key) { return "property '" + key + "'"; });
    if (problem) return problem;

    std::map<std::string, ModelProperty> sets;
    for (const auto& base : bases) {
        for (const auto& [key, property] : base->resolved_body().properties) {
            if (!set_property(key) || entry.body.properties.contains(key)) continue;
            auto [it, inserted] = sets.emplace(key, property);
            if (!inserted) append_set_members(it->second.value.list, property.value.list);
        }
    }
    for (auto& [key, property] : sets) {
        property.line = entry.line;
        result.properties.add(key, std::move(property));
    }
    return {};
}

using BlockList = std::vector<AbiNestedBlock>;
using BlockMember = BlockList AbiBlocks::*;

// Feature-guarded variants of a variadic state constitute one named block.
struct BlockDefinition {
    std::vector<const AbiNestedBlock*> variants;
    bool rule{};

    bool operator==(const BlockDefinition& other) const {
        if (variants.front()->removed || other.variants.front()->removed)
            return variants.front()->removed == other.variants.front()->removed;
        if (rule || variants.size() != other.variants.size()) return false;
        for (std::size_t i = 0; i < variants.size(); ++i) {
            const auto& a = variants[i]->properties;
            const auto& b = other.variants[i]->properties;
            if (std::distance(a.begin(), a.end()) != std::distance(b.begin(), b.end())) return false;
            for (const auto& [key, value] : a) {
                const auto it = b.find(key);
                if (it == b.end() || it->second.value != value.value) return false;
            }
        }
        return true;
    }
};

std::optional<std::string> merge_blocks(const ModelDeclaration& entry, const Bases& bases,
                                        const Graph& graph, std::string_view kind,
                                        BlockMember member, BlockList& result) {
    const bool rules = kind == "rule";
    const auto values = [&](const ModelDeclaration& owner) {
        std::map<std::string, BlockDefinition> definitions;
        for (const auto& block : owner.body.blocks.*member) {
            auto& definition = definitions[block.name];
            definition.rule = rules;
            definition.variants.push_back(&block);
        }
        return definitions;
    };
    std::map<std::string, BlockDefinition> winners;
    if (const auto problem = nearest_definitions(graph, values,
        [&](const auto& name, const BlockDefinition& definition, const auto&) {
            winners.emplace(name, definition);
        }, [&](const auto& key) { return std::string(kind) + " '" + key + "'"; })) return problem;

    // Retain the first base's slots for each name. Conditional variants can
    // be interleaved with other states, whose implicit offsets depend on order.
    std::vector<std::string> order;
    std::map<std::string, std::size_t> slots;
    for (const auto& base : bases) {
        std::map<std::string, std::size_t> added;
        for (const auto& block : base->resolved_body().blocks.*member) {
            if (slots.contains(block.name)) continue;
            order.push_back(block.name);
            ++added[block.name];
        }
        slots.merge(added);
    }
    std::erase_if(order, [&](const auto& name) { return winners.at(name).variants.front()->removed; });
    // Index gaps between inherited slots. An "after" and a "before" can
    // designate the same gap; all insertions there retain declaration order.
    std::vector<BlockList> additions(order.size() + 1);
    for (const auto& block : entry.body.blocks.*member) {
        const bool inherited = slots.contains(block.name);
        const auto& variants = winners.at(block.name).variants;
        if (variants.size() > 1 && (block.removed || variants.front()->removed))
            return "both removes and defines " + std::string(kind) + " '" + block.name + "'";
        if (block.removed && !inherited)
            return "cannot remove missing inherited " + std::string(kind) + " '" + block.name + "'";
        std::size_t gap = rules ? 0 : order.size();
        if (block.before || block.after) {
            if (inherited || (block.before && block.after))
                return "rule '" + block.name + "' may set before or after only once on a new rule";
            const auto& anchor = block.before ? *block.before : *block.after;
            const auto at = std::ranges::find(order, anchor);
            if (at == order.end() || winners.at(anchor).variants.front()->removed)
                return "rule '" + block.name + "' names missing inherited rule '" + anchor + "'";
            gap = static_cast<std::size_t>(at - order.begin()) + (block.after ? 1U : 0U);
        }
        if (!inherited) additions[gap].push_back(block);
    }

    std::map<std::string, std::size_t> emitted;
    for (std::size_t gap = 0; gap <= order.size(); ++gap) {
        for (auto& block : additions[gap]) result.push_back(std::move(block));
        if (gap == order.size()) break;
        const auto& name = order[gap];
        const auto& variants = winners.at(name).variants;
        auto& index = emitted[name];
        // If a replacement adds variants, put the extras in its last slot.
        const auto end = --slots[name] == 0 ? variants.size() : std::min(index + 1, variants.size());
        while (index < end) {
            const auto* variant = variants[index++];
            if (variant->removed) continue;
            auto& block = result.emplace_back(*variant);
            if (std::ranges::none_of(entry.body.blocks.*member,
                                     [&](const auto& local) { return &local == variant; })) {
                block.line = entry.line;
                ModelProperties properties;
                for (const auto& [key, property] : block.properties)
                    properties.add(key, {property.value, entry.line});
                block.properties = std::move(properties);
            }
        }
    }
    return {};
}

const std::pair<std::string_view, BlockMember> block_kinds[] = {
    {"bank", &AbiBlocks::banks}, {"rule", &AbiBlocks::rules},
    {"variadic_state", &AbiBlocks::variadic_states}, {"variadic_shadow", &AbiBlocks::variadic_shadows},
    {"field", &AbiBlocks::fields}
};

std::optional<std::string> compose_body(ModelDeclaration& entry) {
    if (entry.bases.empty()) {
        for (const auto& [key, property] : entry.body.properties) {
            if (property.removed) return "cannot remove missing inherited property '" + key + "'";
        }
        for (const auto& [kind, member] : block_kinds) {
            for (const auto& block : entry.body.blocks.*member) {
                if (block.before || block.after || block.removed)
                    return std::string(kind) + " '" + block.name + "' requires an inherited block";
            }
        }
        return {};
    }
    const auto graph = inheritance_graph(entry, [](const ModelDeclaration& item, std::string_view name) {
        const auto index = std::ranges::find(item.inherits, name) - item.inherits.begin();
        return item.bases[static_cast<std::size_t>(index)].get();
    });
    auto& body = entry.resolved.emplace();
    if (auto problem = merge_properties(entry, entry.bases, graph, body)) return problem;
    if (entry.body.mangling) {
        auto mangling = std::make_shared<ManglingBody>(*entry.body.mangling);
        const auto& parent = *entry.bases.front()->resolved_body().mangling;
        mangling->rules.insert(parent.rules.begin(), parent.rules.end());
        mangling->helpers.insert(parent.helpers.begin(), parent.helpers.end());
        mangling->spellings.insert(parent.spellings.begin(), parent.spellings.end());
        body.mangling = std::move(mangling);
    }
    if (entry.domain == "profile") {
        const TargetInfo* target{};
        for (const auto& [owner, depth] : graph) {
            const auto setting = owner->body.properties.find("target");
            if (setting == owner->body.properties.end() || setting->second.removed) continue;
            const auto* inherited = target_for_triple(setting->second.value.text);
            if (!inherited) continue; // The complete profile check diagnoses an unknown triple.
            if (target && target->architecture != inherited->architecture)
                return "target architecture differs from base '" + owner->canonical_name + "'";
            target = inherited;
        }
    } else if (entry.domain == "abi" || entry.domain == "unwind") {
        for (const auto& [kind, member] : block_kinds) {
            if (auto problem = merge_blocks(entry, entry.bases, graph, kind, member, body.blocks.*member))
                return problem;
        }
    }
    return {};
}

} // namespace

bool resolve_declarations(std::span<const std::shared_ptr<ModelDeclaration>> declarations,
                          Diagnostics& diagnostics) {
    using Entry = std::shared_ptr<ModelDeclaration>;
    std::map<std::pair<std::string, std::string>, std::vector<Entry>> names;
    for (const auto& entry : declarations) {
        if (entry->domain != "abi" && entry->domain != "profile" && entry->domain != "unwind") continue;
        names[{entry->domain, entry->canonical_name}].push_back(entry);
        if (entry->domain != "abi") continue;
        const auto aliases = entry->body.properties.find("aliases");
        if (aliases != entry->body.properties.end()) {
            for (const auto& name : aliases->second.value.list) names[{"abi", name}].push_back(entry);
        }
    }
    const auto fail = [&](const ModelDeclaration& entry, std::string problem) {
        diagnostics.file_error(entry.origin + ':' + std::to_string(entry.line),
                               entry.description() + ": " + problem);
        return false;
    };
    std::set<const ModelDeclaration*> done;
    std::vector<const ModelDeclaration*> path;
    const auto resolve = [&](const auto& self, ModelDeclaration& entry) -> bool {
        if (entry.domain == "cpu" || entry.domain == "optimization") return true;
        if (entry.domain != "abi" && entry.domain != "profile" && entry.domain != "unwind" &&
            entry.inherits.empty()) return true;
        if (done.contains(&entry)) return true;
        entry.bases.clear();
        entry.resolved.reset();
        const auto cycle = std::ranges::find(path, &entry);
        if (cycle != path.end())
            return fail(entry, "inheritance cycle: " + inheritance_path(cycle, path.end()) + " -> " + entry.canonical_name);
        path.push_back(&entry);
        for (const auto& name : entry.inherits) {
            auto candidates = entry.previous && name == entry.canonical_name
                ? std::vector<Entry>{entry.previous} : names[{entry.domain, name}];
            if (!entry.architecture.empty()) {
                std::erase_if(candidates, [&](const auto& item) { return item->architecture != entry.architecture; });
            }
            // A width-specific ABI has priority over a triple-sized alias.
            const auto bits = entry.body.properties.find("address_bits");
            if (candidates.size() > 1 && bits != entry.body.properties.end() && !bits->second.removed) {
                std::vector<Entry> fixed, from_triple;
                for (const auto& candidate : candidates) {
                    if (!candidate->body.properties.contains("address_bits") && !self(self, *candidate))
                        return false;
                    const auto& properties = candidate->resolved_body().properties;
                    const auto width = properties.find("address_bits");
                    if (width == properties.end() || width->second.removed) from_triple.push_back(candidate);
                    else if (width->second.value == bits->second.value) fixed.push_back(candidate);
                }
                candidates = fixed.empty() ? std::move(from_triple) : std::move(fixed);
            }
            if (candidates.size() != 1) {
                return fail(entry, (candidates.empty() ? "unknown" : "ambiguous") +
                    std::string(" base '") + name + "'" +
                    (entry.architecture.empty() ? "" : " for architecture '" + entry.architecture + "'"));
            }
            const auto& parent = candidates.front();
            if (std::ranges::find(entry.bases, parent) != entry.bases.end())
                return fail(entry, "names base '" + parent->canonical_name + "' twice");
            if (!self(self, *parent)) return false;
            entry.bases.push_back(parent);
        }
        if (const auto problem = compose_body(entry)) return fail(entry, *problem);
        done.insert(&entry);
        path.pop_back();
        return true;
    };
    for (const auto& entry : declarations) {
        if (!resolve(resolve, *entry)) return false;
    }
    return true;
}

} // namespace cross
