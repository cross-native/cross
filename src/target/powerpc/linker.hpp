// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>

namespace cross::assembler { struct ObjectInfo; }
namespace cross::linker { class Target; }

namespace cross::powerpc {

[[nodiscard]] std::unique_ptr<linker::Target> make_linker_target(const assembler::ObjectInfo& output);

} // namespace cross::powerpc
