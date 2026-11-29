// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>

namespace cross {

namespace assembler {
struct ObjectInfo;
}
namespace linker {
class Target;
}

namespace x86_64 {

[[nodiscard]] std::unique_ptr<linker::Target> make_linker_target(
    const assembler::ObjectInfo& output);

} // namespace x86_64
} // namespace cross
