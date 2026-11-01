// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/machine_pass.hpp"

#include <algorithm>
#include <utility>

namespace cross::native {

void MachineFunctionPassManager::add(MachinePassInfo info,
                                     MachineFunctionPass pass) {
    infos_.push_back(info);
    passes_.push_back(std::move(pass));
}

bool MachineFunctionPassManager::run(
    machine::Function& function,
    const MachinePassObserver& observer) const {
    observer.begin(infos_, function);
    bool any_changed = false;
    for (std::size_t index = 0; index < passes_.size(); ++index) {
        const bool changed = passes_[index](function);
        any_changed = any_changed || changed;
        const auto stage = infos_[index].stage;
        const bool stage_ends = std::none_of(
            infos_.begin() + static_cast<std::ptrdiff_t>(index) + 1,
            infos_.end(),
            [&](const MachinePassInfo& info) { return info.stage == stage; });
        observer.after(infos_[index], function, changed, stage_ends);
    }
    return any_changed;
}

} // namespace cross::native
