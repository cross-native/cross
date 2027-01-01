// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/native_backend.hpp"
#include "target/mips/function_plan.hpp"

#include <cstddef>
#include <optional>

namespace cross::mips {

namespace detail {

bool select_frame_access(machine::Instruction& value, machine::StackSlotOperand slot);

std::optional<std::size_t> stored_value(const machine::Instruction& value);

std::optional<Opcode> other_bank(Opcode opcode);

std::optional<machine::Register> register_home_access(const machine::Function& function,
                                                       const machine::Instruction& value);

} // namespace detail

} // namespace cross::mips
