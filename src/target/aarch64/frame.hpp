// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/diagnostic.hpp"
#include "backend/native/register_file.hpp"
#include "common/options.hpp"
#include "middle/hir.hpp"
#include "target/aarch64/selection.hpp"
#include "target/target.hpp"

namespace cross::aarch64 {

// The scratch register of frame accesses whose offset no load, store, or
// add immediate reaches; an instruction that needs it lists it as a clobber.
inline constexpr std::uint32_t frame_scratch = 16;
inline unsigned access_scratch(const machine::Function& function) {
    return function.expansion_registers ? function.expansion_registers->front().value : frame_scratch;
}
inline unsigned probe_interval(const CompilerOptions& options) {
    const auto bytes = resolved_text(options, "m.stack-probe-interval");
    return bytes == "16384" ? 16384U : bytes == "65536" ? 65536U : 4096U;
}
// StackSlot and FrameAddressOperand use signed 32-bit byte displacements.
inline constexpr std::uint32_t max_frame_offset = INT32_MAX;

// Fixed locals use the aligned body SP. With a VLA, reconstruct that
// base from the frame record. Incoming arguments always use the entry SP.
struct FrameAddress {
    unsigned base;
    std::int64_t offset;
    bool mask_base;
};
[[nodiscard]] FrameAddress frame_address(const machine::Function& function,
                                         const machine::StackSlot& slot);

enum class Opcode : std::uint16_t;
[[nodiscard]] unsigned memory_access_bytes(Opcode opcode);

[[nodiscard]] bool mark_frame_accesses(machine::Function& function, const AbiEntry& abi,
    const CompilerOptions& options, Diagnostics& diagnostics);

[[nodiscard]] bool check_naked_writes(const SelectedFunction& selected, const hir::Function& entity,
                                       Diagnostics& diagnostics);

// Lays out the frame of an allocated function and builds its frame
// program: a frame record (x29, x30) at the top, the registers of its ABI
// that the body writes, then the spill homes, locals, and the outgoing
// argument area at sp, 16-byte aligned. Reports whether a body access uses
// the frame scratch. Returns false after a diagnostic.
[[nodiscard]] bool finalize_frame(SelectedFunction& selected, const hir::Function& entity,
                                  const AbiEntry& abi, const native::CallPreservation& own, const CompilerOptions& options,
                                  Diagnostics& diagnostics, bool& needs_scratch);

// Place the fixed frame and its independently movable save groups after
// allocation and PHI copy insertion.
void shrink_wrap_frame(machine::Function& function, const hir::Function& entity,
                       const hir::Module& hir, const native::CallPreservation& own,
                       const CompilerOptions& options);

} // namespace cross::aarch64
