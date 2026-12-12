// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "model/model.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Property values of model entries as the parser reads them, shared by the
// parts of the model loader.
namespace cross {

// A declaration's source range and the names needed before target selection.
struct ModelEntrySource {
    std::size_t offset{};
    std::size_t size{};
    unsigned line{};
    std::size_t property_count{};
    std::string domain;
    std::string name;
    std::string architecture;
    std::vector<std::string> aliases;
    bool function_selectable{true};
    bool replaces{};
    const std::string* previous_origin{};
    std::size_t previous_offset{};
    bool superseded{};
    bool explicit_aliases{};
    bool explicit_function_selectable{};
    // Zero explicitly restores the triple-derived width.
    std::optional<unsigned> address_bits;
    std::vector<std::string> inherits;
};

struct ModelValue {
    enum class Kind { Text, Integer, Boolean, List, Groups } kind{Kind::Text};
    std::string text;
    // The magnitude of an integer; `negative` gives its sign.
    std::uint64_t integer{};
    bool negative{};
    bool boolean{};
    std::vector<std::string> list;
    std::vector<std::vector<std::string>> groups;

    bool operator==(const ModelValue&) const = default;
};

struct ModelProperty {
    ModelValue value;
    unsigned line{};
    bool removed{};
};

// The properties of an entry or block in source order. Entries have few,
// so a lookup scans them.
class ModelProperties {
public:
    using Item = std::pair<std::string, ModelProperty>;

    [[nodiscard]] std::size_t size() const { return items_.size(); }
    void reserve(std::size_t count) { items_.reserve(count); }
    [[nodiscard]] auto begin() const { return items_.begin(); }
    [[nodiscard]] auto end() const { return items_.end(); }
    [[nodiscard]] std::vector<Item>::const_iterator find(
        std::string_view name) const {
        return std::find_if(items_.begin(), items_.end(),
                            [&](const Item& item) { return item.first == name; });
    }
    [[nodiscard]] bool contains(std::string_view name) const {
        return find(name) != items_.end();
    }
    [[nodiscard]] const ModelProperty& at(std::string_view name) const {
        const auto found = find(name);
        if (found == items_.end()) throw std::out_of_range("model property");
        return found->second;
    }
    void erase(std::string_view name) {
        std::erase_if(items_, [&](const Item& item) { return item.first == name; });
    }
    // False when the entry already has the property.
    bool add(std::string_view name, ModelProperty property) {
        if (contains(name)) return false;
        items_.emplace_back(name, std::move(property));
        return true;
    }

private:
    std::vector<Item> items_;
};

struct AbiNestedBlock {
    std::string name;
    ModelProperties properties;
    unsigned line{};
    bool removed{};
    std::optional<std::string> before{};
    std::optional<std::string> after{};
};

struct AbiBlocks {
    std::vector<AbiNestedBlock> banks;
    std::vector<AbiNestedBlock> rules;
    std::vector<AbiNestedBlock> variadic_states;
    std::vector<AbiNestedBlock> variadic_shadows;
    std::vector<AbiNestedBlock> fields;

    std::vector<AbiNestedBlock>* of_kind(std::string_view kind) {
        if (kind == "bank") return &banks;
        if (kind == "rule") return &rules;
        if (kind == "variadic_state") return &variadic_states;
        if (kind == "variadic_shadow") return &variadic_shadows;
        return nullptr;
    }
};

struct ManglingRule {
    ManglingExpression expression;
    unsigned line{};
};

// Keep each checked expression's source spelling for model-source output.
struct ManglingBody {
    std::unordered_map<std::string, ManglingRule> rules;
    std::unordered_map<std::string, ManglingHelper> helpers;
    std::map<std::string, std::string> spellings;
};

struct ModelBody {
    ModelProperties properties;
    AbiBlocks blocks;
    std::vector<AbiNestedBlock> instructions, caches, memories;
    std::shared_ptr<ManglingBody> mangling;
};

// Keep declarations as written: a resolved base alone loses the depth of
// each setting, and ABI defaults already depend on the target address width.
struct ModelDeclaration {
    std::string domain;
    std::string canonical_name;
    std::string origin;
    std::size_t offset{};
    std::string architecture;
    unsigned line{};
    std::vector<std::string> inherits;
    std::vector<std::shared_ptr<const ModelDeclaration>> bases;
    bool replaces{};
    std::shared_ptr<ModelDeclaration> previous;
    ModelBody body;
    std::optional<ModelBody> resolved;

    const ModelDeclaration& first_definition() const {
        const auto* first = this;
        while (first->previous) first = first->previous.get();
        return *first;
    }
    const ModelBody& resolved_body() const { return resolved ? *resolved : body; }
    std::string description() const;
};

bool resolve_declarations(std::span<const std::shared_ptr<ModelDeclaration>> declarations,
                          Diagnostics& diagnostics);

// The compiled-in target of an architecture name that `cc --print-targets`
// prints.
const TargetInfo* architecture_target(std::string_view architecture);

// An error at a line of the file being read.
struct ModelProblem {
    unsigned line{};
    std::string message;
};

// The `instruction` entry `name` of `origin` with `properties`, checked on
// its own; the checks of the whole table follow loading.
std::optional<ModelInstruction> make_instruction(
    std::string name, unsigned line, const std::string& origin,
    const ModelProperties& properties, ModelProblem& problem);

} // namespace cross
