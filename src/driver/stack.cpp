// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "driver/driver.hpp"

#include "common/workers.hpp"

namespace cross {

int run_with_compiler_stack(int (*entry)(int, char**), int argc, char** argv) {
    struct EntryCall {
        int (*entry)(int, char**);
        int argc;
        char** argv;
        int result;
    } call{entry, argc, argv, 1};
    run_on_compiler_stack([](void* data) {
        auto& request = *static_cast<EntryCall*>(data);
        request.result = request.entry(request.argc, request.argv);
    }, &call);
    return call.result;
}

} // namespace cross
