// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>

namespace cross {

// The names that one point of a source file sees. Copies share what they have
// in common, so that a context can keep a table without copying it: a table
// that changes after a copy continues in a layer of its own. Layers of similar
// size merge, which keeps a lookup to a logarithmic number of them.
template<class Value>
class NameTable {
public:
    [[nodiscard]] const Value* find(const std::string& name) const {
        for (const Layer* layer = top_.get(); layer; layer = layer->below.get())
            if (const auto found = layer->entries.find(name); found != layer->entries.end()) return &found->second;
        return nullptr;
    }
    [[nodiscard]] bool contains(const std::string& name) const { return find(name) != nullptr; }
    // The bytes that the entries were recorded with.
    [[nodiscard]] std::uint64_t storage() const { return storage_; }

    // A new name adds `storage` bytes.
    void set(const std::string& name, Value value, std::uint64_t storage) {
        if (!contains(name)) storage_ += storage;
        own().entries.insert_or_assign(name, std::move(value));
    }
    void add(const std::string& name, Value value, std::uint64_t storage) {
        if (!contains(name)) set(name, std::move(value), storage);
    }

    // Visits every name with its value until `visit` returns false.
    template<class Visit>
    bool each(Visit&& visit) const {
        for (const Layer* layer = top_.get(); layer; layer = layer->below.get())
            for (const auto& [name, value] : layer->entries) {
                bool hidden = false;
                for (const Layer* above = top_.get(); above != layer && !hidden; above = above->below.get())
                    hidden = above->entries.contains(name);
                if (!hidden && !visit(name, value)) return false;
            }
        return true;
    }

    bool operator==(const NameTable& other) const {
        const auto within = [](const NameTable& a, const NameTable& b) {
            return a.each([&](const std::string& name, const Value& value) {
                const auto* found = b.find(name);
                return found && *found == value;
            });
        };
        return top_ == other.top_ || (within(*this, other) && within(other, *this));
    }

private:
    struct Layer {
        std::unordered_map<std::string, Value> entries;
        std::shared_ptr<const Layer> below;
    };

    Layer& own() {
        if (top_ && top_.use_count() == 1) return *top_;
        auto layer = std::make_shared<Layer>();
        layer->below = top_;
        // The shared layer below joins those that are less than twice its size.
        while (layer->below && layer->below->below &&
               layer->below->below->entries.size() < 2 * layer->below->entries.size()) {
            auto merged = std::make_shared<Layer>(*layer->below->below);
            for (const auto& [name, value] : layer->below->entries) merged->entries.insert_or_assign(name, value);
            layer->below = std::move(merged);
        }
        top_ = std::move(layer);
        return *top_;
    }

    std::shared_ptr<Layer> top_;
    std::uint64_t storage_{};
};

} // namespace cross
