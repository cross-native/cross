// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/branch_layout.hpp"
#include "target/mips/hazards.hpp"

#include <functional>

namespace cross::mips {

using MakeWord = std::function<IssuedInstruction(std::string_view, std::string_view)>;
using LongJump = std::function<std::vector<IssuedInstruction>(const std::string&, bool force_indirect)>;
using NewLabel = std::function<std::string()>;

std::vector<std::size_t> branch_overflows(std::span<const PlannedCode> code, unsigned entry_alignment);
void relax_issued_branches(HazardPass&, const MakeWord&, const LongJump&, const NewLabel&, unsigned entry_alignment = 4);

} // namespace cross::mips
