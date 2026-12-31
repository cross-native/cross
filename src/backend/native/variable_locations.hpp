// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "middle/machine_ir.hpp"
#include "middle/mir.hpp"
#include "target/abi_lowering.hpp"

#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

namespace cross::native {

// Selection's half of -g's variable tracking: what the MIR debug bindings
// leave each variable holding before each MIR value, which the instructions
// selected for the value carry.
class DebugBindingSelection {
public:
    // `result_address` addresses the caller's storage for the result. The
    // variable built there is bound to its address, where the backend keeps
    // no frame home for it.
    DebugBindingSelection(const hir::Module& module, const TargetInfo& info, const CompilerOptions& options,
                          const mir::ManagedFunction& source, machine::Function& target,
                          std::optional<machine::Register> result_address = {});

    [[nodiscard]] bool active() const { return active_; }
    // Starts the selection of MIR block `block` into `target`.
    void begin_block(const mir::ManagedBlock& block, machine::Block& target);
    // The instructions from `first` on hold what the variables hold before
    // the MIR value or terminator they were selected for.
    void mark(std::vector<machine::Instruction>& instructions, std::size_t first,
              std::optional<mir::ValueId> value = {});
    // The instructions of MIR value `value` are selected and marked.
    void after_value(mir::ValueId value);
    // Gives the states the machine registers of their MIR values, or their
    // constants, once every block is selected. `parts` lists the registers
    // of a value that the selector itself divides, in memory order.
    using Parts = std::function<std::vector<machine::Register>(mir::ValueId)>;
    void finish(const hir::Module& module, const TargetInfo& target,
                const std::function<std::optional<machine::Register>(mir::ValueId)>& reg,
                const std::function<std::optional<machine::Register>(unsigned, std::uint64_t)>& entry,
                const Parts& parts = {});

private:
    // The value a variable holds; Unknown before a block is reached.
    struct Held {
        enum class Kind : std::uint8_t { Unknown, None, Value, Local, Constant };
        Kind kind{Kind::Unknown};
        mir::ValueId value{};
        std::uint64_t constant{};
        friend bool operator==(const Held&, const Held&) = default;
    };
    using State = std::vector<Held>;

    struct Assignment {
        std::uint32_t variable;
        Held value;
    };
    static void apply(const std::vector<Assignment>& bindings, State& state);
    void advance(mir::ValueId id, State& state) const;
    void follow_memory(const hir::Module& module, const TargetInfo& info, const CompilerOptions& options);
    // What a MIR value does to a variable whose place in memory does not
    // always hold it.
    struct MemoryEvent {
        enum class Kind : std::uint8_t { Begins, Ends, Written, Touched };
        std::uint32_t variable;
        Kind kind;
    };
    std::unordered_map<std::uint32_t, std::vector<MemoryEvent>> memory_;
    // Variables that are in memory from the function's entry on.
    std::vector<std::uint32_t> arriving_;

    const mir::ManagedFunction& source_;
    machine::Function& target_;
    std::optional<machine::Register> result_address_;
    bool active_{};
    // Per MIR value, the bindings that follow it; per block, those at its
    // start; and the state on entry to each block.
    std::unordered_map<std::uint32_t, std::vector<Assignment>> after_;
    std::unordered_map<std::uint32_t, std::vector<Assignment>> starts_;
    std::vector<State> entries_;
    State current_;
    mir::BlockId block_{};
    // The states instructions carry, and the block of each.
    std::vector<State> states_;
    std::vector<mir::BlockId> origins_;
    std::uint32_t order_{};
};

// The incoming ABI piece of a scalar parameter that occupies one register.
const ValuePiece* debug_entry_piece(const CallLayout* layout, unsigned parameter,
                                   std::uint64_t bytes);

// A rewrite kept a virtual register but changed the value it computes.
// Liveness alone can no longer validate bindings to that register.
void discard_debug_values(machine::Function& function, const std::vector<bool>& changed);

// After PHI lowering, a removed definition invalidates every name of its
// register from the deletion point up to the next write on each path.
// Supply a CFG index when block numbers are not dense.
void end_register_locations(machine::Function& function, machine::BlockId block,
                            std::size_t index, std::uint32_t unit,
                            const MachineLiveness* cfg = nullptr);

// Where the variables of a function are before each instruction, from its
// final Machine IR. A variable is where its value is while that place holds
// it: the value's register while the value lives and the instruction does
// not write the register, its home once every path has stored it there, or
// a constant.
class VariableLocations {
public:
    struct Target {
        InstructionPredicate is_phi;
        // The DWARF register that holds a virtual register, or a physical
        // register.
        std::function<std::optional<unsigned>(machine::Register)> reg;
        // The frame home of a virtual register.
        std::function<std::optional<DebugLocation>(machine::Register)> home;
        // Whether an unassigned virtual register is stored to its home where
        // it is defined; otherwise only the values a call splits are.
        bool homes_at_definition{true};
        // The values a call stores to their homes before it runs.
        std::function<std::vector<machine::Register>(const machine::Instruction&)> splits;
        // The debug states already say where the variables are: in the
        // registers of the values and the constants they hold (resolve).
        bool resolved{};
        std::function<std::optional<DebugLocation>(machine::StackSlotId)> spill_location;
        // Explicitly saved call-split values. Their cells may outlive a reload.
        std::vector<std::optional<machine::StackSlotId>> saved_slots;
    };

    using State = std::vector<std::pair<std::uint32_t, DebugLocation>>;

    VariableLocations(const machine::Function& function, Target target);

    [[nodiscard]] bool active() const { return active_; }
    // The locations before instruction `index` of block `block`, and once
    // its code has begun to write its registers.
    [[nodiscard]] const State& before(machine::BlockId block, std::size_t index) const;
    [[nodiscard]] const State& writing(machine::BlockId block, std::size_t index) const;
    // Whether the instruction is no place to stop at its statement: memory
    // there is not as the statements before it leave it, because the
    // instruction and a store moved past each other, and others of the
    // statement stayed.
    [[nodiscard]] bool displaced(machine::BlockId block, std::size_t index) const;
    // The locations while a call at `index` runs, after it has stored the
    // values it splits to their homes.
    [[nodiscard]] State during_call(machine::BlockId block, std::size_t index) const;
    // The places an instruction writes: its registers, and the homes of
    // the unassigned values it defines.
    [[nodiscard]] std::vector<DebugLocation> written(const machine::Instruction& instruction) const;
    // What the variables hold before instruction `index` of block `block`.
    [[nodiscard]] const std::vector<machine::DebugValue>* bindings(machine::BlockId block,
                                                                   std::size_t index) const;
    // The locations before instruction `index` of block `block` that a
    // frame teardown keeping only the registers `kept` names leaves. The
    // variables' own cells stay readable from the CFA.
    [[nodiscard]] State leaving(machine::BlockId block, std::size_t index,
                                const std::function<bool(unsigned)>& kept) const;
    // The locations where the prologue of a frame that `block` sets up runs.
    [[nodiscard]] State entering(machine::BlockId block) const;
    // The locations every return with a frame leaves the same before a
    // teardown shared by them.
    [[nodiscard]] State at_exit(const std::function<bool(unsigned)>& kept) const;
    // Rewrites the function's debug states into what holds the variables
    // before each instruction, the values in their registers and constants,
    // for a target whose later passes remove phis and rename registers.
    void resolve(machine::Function& function) const;

private:
    // Whether one of the places `written` is a register that holds a part
    // of `value`.
    [[nodiscard]] bool overwritten(machine::Register value, const std::vector<DebugLocation>& written) const;

    const machine::Function& function_;
    Target target_;
    bool active_{};
    std::unordered_map<std::uint32_t, std::size_t> blocks_;
    std::vector<std::vector<State>> states_;
    std::vector<std::unordered_map<std::size_t, State>> writing_;
    // The index in debug_states of what each instruction holds, plus one.
    std::vector<std::vector<std::uint32_t>> held_;
    std::vector<std::unordered_map<std::size_t, State>> calls_;
    std::vector<std::vector<bool>> displaced_;
    State empty_;
};

// What each instruction of `block` holds: one more than the index of a
// state in debug_states, or zero for nothing.
[[nodiscard]] std::vector<std::uint32_t> held_states(const machine::Function& function,
                                                     const machine::Block& block);

// Gives each instruction that a pass added the state it holds and its place
// in the original order, to keep where a later pass moves it.
void hold_states(machine::Function& function);

// After passes move or add instructions of a function with resolved debug
// states: a variable leaves a register that an instruction of its block
// writes after its location there began.
void settle_resolved_locations(machine::Function& function);

// STORE moved to or from the other side of the instructions in PASSED. The
// locals that it writes are not in memory there.
void move_store_locations(machine::Function& function, std::span<machine::Instruction> passed,
                          const machine::Instruction& store);

// Once locations are resolved, a word that a scheduler moves within RUN can
// describe a register where another value is in it. Removes the locations in
// registers that the run writes. Where RUN is still in its old order and word
// ORDER[N] of it moves to place N, only those that another write reaches go.
// Each element of RUN is a word behind the debug anchors that move with it.
void restrict_locations(machine::Function& function, std::span<const std::span<machine::Instruction>> run,
                        std::span<const unsigned> order = {});

} // namespace cross::native
