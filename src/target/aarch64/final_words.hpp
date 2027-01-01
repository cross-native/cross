// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/branch_relaxation.hpp"
#include "common/options.hpp"
#include "target/aarch64/machine.hpp"
#include "target/subtarget.hpp"

namespace cross { class Diagnostics; }

namespace cross::aarch64 {

void select_final_words(machine::Function& function, bool debug, Diagnostics& diagnostics,
                        CodeModel model = CodeModel::Small, unsigned probe_bytes = 4096,
                        ObjectFormat format = ObjectFormat::Elf);

// Target-local code labels use immediate operands. VLA labels come in
// trap/done pairs, while branch islands use a separate range of IDs.
using native::island_label_bit;
inline constexpr std::uint64_t stack_probe_label_bit = std::uint64_t{1} << 62;

[[nodiscard]] bool emits_word(const machine::Instruction& instruction);
[[nodiscard]] bool encodable_memory_offset(std::int64_t offset, unsigned bytes);
[[nodiscard]] unsigned scalar_access_bytes(machine::Register value);

} // namespace cross::aarch64
