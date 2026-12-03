// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace cross {

inline void append_set_members(std::vector<std::string>& result,
                               const std::vector<std::string>& members) {
    for (const auto& member : members) {
        if (std::ranges::find(result, member) == result.end()) result.push_back(member);
    }
}

// An entry and its bases, each once, by inheritance depth: the entry has
// depth 0 and its direct bases depth 1; a base reached along several paths
// counts once, at its smallest depth. `base` finds a base by name.
template <typename Entry, typename Base>
std::vector<std::pair<const Entry*, unsigned>> inheritance_graph(
    const Entry& entry, Base base) {
    std::vector<std::pair<const Entry*, unsigned>> result{{&entry, 0U}};
    for (std::size_t index = 0; index < result.size(); ++index) {
        const auto [item, depth] = result[index];
        for (const auto& name : item->inherits) {
            const auto* found = base(*item, name);
            if (found && std::none_of(result.begin(), result.end(),
                                      [&](const auto& seen) {
                                          return seen.first == found;
                                      })) {
                result.emplace_back(found, depth + 1);
            }
        }
    }
    return result;
}

template <typename Iterator>
std::string inheritance_path(Iterator first, Iterator end) {
    std::string result;
    for (; first != end; ++first) {
        result += (result.empty() ? "" : " -> ") + (*first)->canonical_name;
    }
    return result;
}

// The inheritance cycle through `entry`, as "a -> b -> a", or nothing.
template <typename Entry, typename Base>
std::optional<std::string> inheritance_cycle(const Entry& entry, Base base) {
    std::vector<const Entry*> path{&entry};
    std::vector<const Entry*> finished;
    const auto visit = [&](const auto& self, const Entry& item) -> bool {
        for (const auto& name : item.inherits) {
            const auto* next = base(item, name);
            if (!next) continue;
            if (next == &entry) {
                path.push_back(next);
                return true;
            }
            if (std::find(path.begin(), path.end(), next) != path.end() ||
                std::find(finished.begin(), finished.end(), next) !=
                    finished.end()) {
                continue;
            }
            path.push_back(next);
            if (self(self, *next)) return true;
            path.pop_back();
            finished.push_back(next);
        }
        return false;
    };
    if (!visit(visit, entry)) return std::nullopt;
    return inheritance_path(path.begin(), path.end());
}

// Why an entry's nearest bases set different values of something that the
// entry does not set, or nothing. `values(entry)` maps the name of each
// property or block that an entry sets itself to its value.
template <typename Entry, typename Values, typename Accept, typename Describe>
std::optional<std::string> nearest_definitions(
    const std::vector<std::pair<const Entry*, unsigned>>& graph,
    Values values, Accept accept, Describe describe) {
    using Value = std::invoke_result_t<Values, const Entry&>;
    struct Nearest {
        typename Value::mapped_type value;
        const Entry* owner{};
        unsigned depth{};
    };
    std::map<typename Value::key_type, Nearest> nearest;
    for (const auto& [item, depth] : graph) {
        for (const auto& [key, value] : values(*item)) {
            const auto [found, inserted] =
                nearest.emplace(key, Nearest{value, item, depth});
            if (inserted) {
                accept(key, value, *item);
            } else if (found->second.depth == depth && !(found->second.value == value)) {
                return "inherits different values of " + describe(key) + " from '" +
                       found->second.owner->canonical_name + "' and '" +
                       item->canonical_name + "'";
            }
        }
    }
    return std::nullopt;
}

template <typename Entry, typename Values>
std::optional<std::string> inheritance_conflict(
    const std::vector<std::pair<const Entry*, unsigned>>& graph,
    Values values) {
    return nearest_definitions(graph, values, [](const auto&...) {},
                               [](const auto& key) { return key; });
}

} // namespace cross
