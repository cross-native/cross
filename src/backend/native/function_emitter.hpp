// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/debug_info.hpp"
#include "backend/native/shared_endings.hpp"
#include "backend/native/frame_cfi.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/target_facts.hpp"
#include "backend/native/unwind_records.hpp"
#include "backend/native/variable_locations.hpp"
#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "middle/hir.hpp"
#include "middle/machine_ir.hpp"
#include "middle/assembly.hpp"
#include "target/assembly_format.hpp"
#include "target/subtarget.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross::native {

// Prints a function of final words (word_selection.hpp) as GNU assembly: its
// section, symbol, and blocks, its literal pool, jump tables, and patch
// cells, and what debug information and unwinding need around each word. A
// target derives its printer from it and supplies the words.
class FunctionEmitter {
public:
    FunctionEmitter(const hir::Module& module, const Subtarget& subtarget, const CompilerOptions& options,
                    Diagnostics& diagnostics, DebugInfo* debug, const TargetFacts& facts);
    virtual ~FunctionEmitter() = default;
    FunctionEmitter(const FunctionEmitter&) = delete;
    FunctionEmitter& operator=(const FunctionEmitter&) = delete;

    template<class MakeEmitter>
    static mir::ManagedAssembly run(const machine::Module& module, const Subtarget& cpu, MakeEmitter make) {
        auto base = make(cpu);
        mir::ManagedAssembly result;
        for (const auto& function : module.functions) {
            if (function.target_override) make(*function.target_override).append(result, function);
            else base.append(result, function);
        }
        return result;
    }
    void append(mir::ManagedAssembly& result, const machine::Function& function);

protected:
    using Instruction = machine::Instruction;
    using Register = machine::Register;

    // --- What the target supplies ---

    // State of its own that a function starts with.
    virtual void begin_function(const machine::Function&) {}
    // The call destination can switch instruction sets before the frame.
    virtual void emit_entry() {}
    // Whether the address of the function's symbol also selects an
    // instruction set, so that it is not where the code begins.
    [[nodiscard]] virtual bool tagged_symbol() const { return false; }
    virtual void target_unwind(const machine::Function&, std::string_view) {}
    virtual void emit_target(const Instruction& instruction) = 0;
    // The words of an instruction with a frame effect, and a correction of
    // the call-frame state after it.
    virtual void emit_frame_words(const Instruction& instruction) = 0;
    virtual void adjust_frame_state(const Instruction&, CfiState&) const {}
    // A label inside the final words, other than those of blocks and of
    // relaxation.
    [[nodiscard]] virtual std::string local_label(std::uint64_t id) const = 0;
    // A slot's distance from a register that holds for the whole body, if it
    // has one, and that of the caller's stack pointer.
    using Place = std::pair<std::uint32_t, std::int64_t>;
    [[nodiscard]] virtual std::optional<Place> slot_place(const machine::Function& function,
                                                          const machine::StackSlot& slot) const = 0;
    [[nodiscard]] virtual Place frame_base(const machine::Function& function) const = 0;
    virtual void emit_jump_table(const machine::Function& function, std::size_t index) = 0;
    // For -fcheck-machine-writes: the registers that a word writes, and those
    // that no word may declare.
    [[nodiscard]] virtual DenseSet written_units(std::string_view text) = 0;
    [[nodiscard]] virtual DenseSet reserved_units(const machine::Function& function) const = 0;

    // --- What it uses ---

    [[nodiscard]] static std::string hex(std::uint64_t value);
    [[nodiscard]] std::uint32_t physical(const Register& value);
    [[nodiscard]] static const Register& register_at(const Instruction& instruction, std::size_t index);
    [[nodiscard]] static std::uint64_t immediate_at(const Instruction& instruction, std::size_t index);
    [[nodiscard]] std::string symbol(const machine::SymbolOperand& operand,
                                     std::string_view suffix = {}) const;
    // A local label of the function being printed.
    [[nodiscard]] std::string own_label(std::string_view name) const;
    [[nodiscard]] std::string block_label(machine::BlockId block) const;
    [[nodiscard]] std::string branch_target(const machine::Operand& operand) const;
    // The label of an entry of the function's literal pool.
    [[nodiscard]] std::string literal(const machine::Operand& operand);
    void line(const std::string& text, bool check = true);
    // Ends the locations of the variables that a frame exit restores.
    void leave_locations();

    const hir::Module& hir_;
    const Subtarget& subtarget_;
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    const TargetFacts& facts_;
    DebugInfo* debug_;
    ObjectFormat format_;
    virtual void begin_endings(const machine::Function&, unsigned alignment) = 0;
    EndingRecorder endings_;
    unsigned minimum_bytes_{4};
    std::ostringstream out_;
    const machine::Function* function_{};
    const Instruction* emitted_{};
    std::size_t emitted_instructions_{};
    FrameCfi cfi_frame_;
    CfiState cfi_state_;
    bool cfi_{};
    std::map<std::uint32_t, const Instruction*> patch_cells_;

private:
    bool emit_function(const machine::Function& function);
    void emit_frame(const Instruction& instruction);
    void emit_patch_cells(const hir::Function& entity);
    void emit_tables(const machine::Function& function);
    void describe_homes(const machine::Function& function);
    void check_writes(std::string_view text);

    std::string stem_;
    CfiState cfi_body_;
    std::optional<UnwindRecords> records_;
    // -g: where the variables of the function being printed are, and the
    // instruction being printed.
    std::optional<VariableLocations> locations_;
    machine::BlockId emitting_block_{};
    std::size_t emitting_index_{};
    bool audit_writes_;
    DenseSet audit_reserved_;
    struct Literal {
        std::array<std::uint64_t, 2> words{};
        unsigned bytes{};
    };
    std::vector<Literal> literals_; // Indexed by the label's suffix.
};

} // namespace cross::native
