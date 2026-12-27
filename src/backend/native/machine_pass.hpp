// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"

#include <cstdint>
#include <functional>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

namespace cross::native {

// Targets own the dense ID space; the common pipeline owns stage ordering and
// instrumentation. This mirrors TargetOpcodeId without creating a global list
// that every new architecture would have to extend.
struct TargetMachinePassId {
    std::uint16_t value{};

    constexpr TargetMachinePassId() = default;
    constexpr explicit TargetMachinePassId(std::uint16_t raw) : value(raw) {}

    template <typename TargetPass>
        requires std::is_enum_v<TargetPass>
    constexpr TargetMachinePassId(TargetPass pass)
        : value(static_cast<std::uint16_t>(pass)) {}

    friend constexpr bool operator==(TargetMachinePassId,
                                     TargetMachinePassId) = default;
};

enum class MachineStage : std::uint8_t {
    Legalization,
    Canonicalization,
    InstructionCombining,
    ControlFlow,
    Scheduling,
    RegisterAllocation,
    FrameFinalization,
};

struct MachinePassInfo {
    TargetMachinePassId id;
    MachineStage stage{MachineStage::Canonicalization};
    // Keep the verifier flag in the padding before the name. Every
    // pipeline builds these records even when verification is off.
    bool ends_ssa{};
    // A presentation-only spelling for traces and diagnostics. No pass is
    // selected or dispatched by this string.
    std::string_view name;

    constexpr MachinePassInfo() = default;
    constexpr MachinePassInfo(TargetMachinePassId pass, MachineStage at,
                              std::string_view label, bool ends = false)
        : id(pass), stage(at), ends_ssa(ends), name(label) {}
};

using MachineFunctionPass = std::function<bool(machine::Function&)>;

// Instrumentation of a pipeline run: it sees the function before the first
// pass and after each pass.
class MachinePassObserver {
public:
    virtual ~MachinePassObserver() = default;
    [[nodiscard]] virtual bool active() const { return true; }
    // `passes` lists the pipeline in order.
    virtual void begin(std::span<const MachinePassInfo> passes,
                       const machine::Function& function) const = 0;
    // `stage_ends` when no later pass of the pipeline is of `pass.stage`.
    virtual void after(const MachinePassInfo& pass,
                       const machine::Function& function, bool changed,
                       bool stage_ends) const = 0;
};

using PhiPredicate = bool (*)(const machine::Instruction&);
using OperandPredicate = bool (*)(const machine::Function&, const machine::Instruction&);

[[nodiscard]] bool verify_machine_pass(const machine::Function& function,
                                       PhiPredicate is_phi, bool ssa,
                                       Diagnostics& diagnostics,
                                       OperandPredicate operands = nullptr);

class MachineFunctionPassManager {
public:
    void add(MachinePassInfo info, MachineFunctionPass pass);
    [[nodiscard]] bool run(machine::Function& function,
                           const MachinePassObserver& observer,
                           Diagnostics& diagnostics, PhiPredicate is_phi,
                           OperandPredicate operands = nullptr) const;
    [[nodiscard]] bool empty() const { return passes_.empty(); }

private:
    std::vector<MachinePassInfo> infos_;
    std::vector<MachineFunctionPass> passes_;
};

} // namespace cross::native
