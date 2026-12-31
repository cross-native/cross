// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/options.hpp"
#include "common/source.hpp"
#include "middle/hir.hpp"
#include "middle/mir.hpp"
#include "target/subtarget.hpp"
#include "target/abi_lowering.hpp"

#include <functional>

#include <cstdint>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace cross::machine {
struct Function;
}

namespace cross::native {

inline bool returns_parameter_cell(const hir::Function& function, std::size_t index) {
    return index < function.dynamic_outputs.size() && !function.dynamic_outputs[index].empty();
}

// DWARF expression for a CFA at *(register + displacement) + offset.
std::vector<std::uint8_t> indirect_cfa_expression(unsigned reg, std::int64_t displacement,
                                                  std::int64_t offset);

// Where a variable's value is at a point of the code.
struct DebugLocation {
    // An argument is in the caller's area, `offset` bytes above the CFA.
    enum class Kind : std::uint8_t { None, Register, Memory, Constant, Composite, EntryRegister, LocalSlot, Argument };
    Kind kind{Kind::None};
    // The DWARF register that holds the value or addresses its memory.
    unsigned reg{};
    // The memory's displacement, or the constant.
    std::int64_t offset{};
    // The constant is a signed number.
    bool is_signed{};
    // Used only for a composite expression, in memory order.
    std::vector<DebugLocation> pieces{};
    std::uint64_t bytes{};
    // Width of a stored register, which can exceed the source value's size.
    std::uint32_t storage_bytes{};
    friend bool operator==(const DebugLocation&, const DebugLocation&) = default;
};

// A compilation unit has a dense file table. Primary paths have
// reserved indices; other paths in a multi-unit object have stable keys.
struct DebugFiles {
    DebugFiles(const CompilerOptions& options, bool multiple_units, bool separate_program);
    bool separate_program() const { return separate_program_; }
    const std::vector<std::string>& paths() const { return paths_; }
    unsigned number(const std::string& path);
    std::string directive(std::string_view op, unsigned file) const;
    std::string directives() const;

    bool used{};
private:
    std::vector<std::string> paths_;
    std::vector<std::string> keys_;
    std::unordered_map<std::string, unsigned> numbers_;
    bool multiple_{};
    bool separate_program_{};
};

// The DWARF description of one compilation group, written as assembler
// directives. Target emitters print line rows and call-frame directives and
// record each function they emit; finish() appends its debugging sections.
class DebugInfo {
public:
    DebugInfo(const CompilerOptions& options, hir::Module& module,
              const mir::ManagedModule& managed,
              const Program& program,
              const Subtarget& subtarget, DebugFiles& files);

    // DWARF numbers of registers holding singles in double format.
    void widened_floats(unsigned first, unsigned last) {
        float_first_ = first;
        float_last_ = last;
    }

    // Whether -g selected an entry, and the contents it asks for.
    [[nodiscard]] bool active() const { return options_.debug_info.has_value(); }
    [[nodiscard]] bool lines() const { return active() && options_.debug_info->lines; }
    [[nodiscard]] bool frames() const { return active() && options_.debug_info->frames; }
    [[nodiscard]] bool variables() const {
        return active() && options_.debug_info->variables;
    }

    // Starts `function`: its first row is printed even if it repeats the
    // last row of the previous function.
    void shared_entry(hir::FunctionId function);
    void begin_function(hir::FunctionId function, std::span<const mir::DebugFragment> fragments = {});
    void begin_function(const machine::Function& function);
    // Record the actual ABI of this function and of its direct callees. A
    // backend with `whole_carriers` stores a narrow stack argument as part of
    // its carrier even where the ABI does not extend it.
    void parameter_layouts(const std::function<std::optional<CallLayout>(const hir::Function&)>& classify,
                           const std::function<std::optional<unsigned>(const std::string&)>& dwarf_reg,
                           bool whole_carriers = false);
    using LocationState = std::vector<std::pair<std::uint32_t, DebugLocation>>;
    // Some call sequences contain a local stub after the return PC.
    void mark_call_return(std::ostream& output) {
        if (variables() && body_ && format_ != ObjectFormat::MachO)
            return_label_ = place_label(output).label;
    }
    // A tail transfer's PC, or a call's return PC after its delay slot.
    void call_site(std::ostream& output, std::optional<mir::ValueId> call, bool tail,
                   const LocationState& surviving = {});
    // Count emitted instructions, including continuations without their
    // own row. A source row or frame-exit marker need not emit any code.
    void instruction_end(std::ostream& out) {
        ++instruction_;
        instruction_since_label_ = true;
        // The incoming registers are directly readable at the first instruction.
        if (at_entry_) {
            at_entry_ = false;
            entry_end_ = place_label(out);
        }
    }
    // The next row that does not copy a parameter is the first after the
    // prologue.
    void end_prologue() { prologue_end_ = true; }
    // Prints the .loc row of `location` before an instruction unless the
    // location is unknown or repeats the previous row and, where the
    // instruction comes from other inlined calls than the previous one
    // (`site` is the innermost, in the MIR function being emitted), a label
    // that ends and starts their code.
    void row(std::ostream& output, SourceLocation location,
             std::optional<mir::InlineSiteId> site = std::nullopt);
    // Where MIR slot `slot`, named `name`, of the function being emitted
    // lives in all of its body: at DWARF register `reg` plus `offset`, in
    // that register, or, when `indirect`, at the address that the memory at
    // `reg` plus `offset` holds.
    void slot_home(std::uint32_t slot, std::string name, unsigned reg,
                   std::int64_t offset, bool in_register = false, bool indirect = false, bool shared = false);
    // Where the value of `in` parameter `index` lives in all of the body.
    void parameter_home(std::uint64_t index, unsigned reg, std::int64_t offset,
                        bool indirect = false);
    // The call-frame information of the function being emitted is exact at
    // every instruction, and in its body the CFA is DWARF register `reg`
    // plus `offset`: homes based on `reg` are described from the CFA.
    void frame_base(unsigned reg, std::int64_t offset) { base_ = {reg, offset}; }
    // From here on, the variables of the function being emitted that
    // `state` names (by their index in its MIR debug table, in increasing
    // order) are where it says, and the others nowhere; with `writing`,
    // only until the instruction that follows has emitted its first
    // instruction, and then where `writing` says.
    void variable_locations(std::ostream& output, const LocationState& state,
                            const LocationState* writing = nullptr);
    // Ends the code of the function being emitted in its first section, and
    // continues it at the label `cold_start`, which the emitter defines next in
    // another section, as the cold part of -freorder-blocks-and-partition.
    void split_function(std::ostream& output, std::string cold_start);
    // Records a function emitted from the label `start` up to the returned
    // one, which the emitter defines after the function, and whether .cfi
    // directives describe its frame.
    [[nodiscard]] std::string end_function(hir::FunctionId function,
                                           std::string start, bool frame);

    // The assembly with the file table and frame-section selection before it
    // and the DWARF sections after it.
    [[nodiscard]] std::string finish(std::string assembly);

private:
    struct Position {
        unsigned file{};
        unsigned line{};
        unsigned column{};
        unsigned discriminator{};
        // Not a place to stop: the statement runs elsewhere.
        bool moved{};
        friend bool operator==(const Position&, const Position&) = default;
    };
    struct LineRow {
        std::string label;
        Position position;
        bool prologue_end;
    };
    struct LineSequence {
        std::vector<LineRow> rows;
        std::string end;
    };
    std::vector<LineRow> line_rows_;
    std::vector<LineSequence> line_sequences_;
    void end_line_sequence(const std::string& end);
    void write_line_program(std::ostream& out, const std::string& label, unsigned address_bytes) const;
    struct Home {
        std::string name;
        unsigned reg{};
        std::int64_t offset{};
        bool in_register{};
        bool indirect{};
        bool shared{};
    };
    // Output order distinguishes boundaries without assembling their addresses.
    struct CodePosition {
        std::string label;
        std::size_t instruction{};
    };
    struct Range {
        CodePosition begin;
        CodePosition end;
    };
    // Where a variable is in a range of code.
    struct Placement {
        Range range;
        DebugLocation location;
    };
    struct Scope {
        std::size_t parent{};
        std::optional<mir::InlineSiteId> site{};
        SourceLocation begin{}, end{};
        std::vector<std::size_t> lexical_children{};
        std::vector<Range> ranges{};
        std::vector<const TypeRequirement*> aliases{};
        std::vector<std::pair<SourceLocation, SourceLocation>> loop_headers{};
    };
    struct ScopeTree {
        // Node zero is the physical function. Each inline copy and each
        // declaration suffix of a lexical scope has its own node.
        std::vector<Scope> nodes;
        std::vector<std::size_t> sites;
        std::vector<std::size_t> variables;
        std::size_t at(std::size_t instance, SourceLocation location) const;
    };
    struct EntryPiece {
        unsigned offset, bytes, reg;
        std::size_t index;
    };
    using Parameters = std::vector<std::vector<EntryPiece>>;
    std::unordered_map<std::uint32_t, Parameters> interfaces_;
    struct StackPiece {
        std::uint64_t offset, bytes;
        std::int64_t place;
    };
    // The parts of scalar `in` parameters on the stack, by function.
    // Functions with any argument there are in the map.
    std::unordered_map<std::uint32_t, std::vector<std::vector<StackPiece>>> stack_interfaces_;
    // The function being emitted fills the area again, for a sibling call or
    // with values of its own.
    bool refills_arguments_{};
    using CallValue = std::vector<std::variant<DebugLocation, std::uint8_t>>;
    struct CallSite {
        std::optional<hir::FunctionId> callee;
        std::string pc;
        bool tail;
        std::vector<std::pair<unsigned, CallValue>> arguments;
    };
    std::vector<CallSite> calls_;
    std::string return_label_;
    // What a call of the body passes to its callee, as far as `surviving`
    // tells.
    std::vector<std::pair<unsigned, CallValue>> passed_arguments(const mir::ManagedValue& call,
                                                                 const LocationState& surviving) const;
    // machine::Function::merged_calls by the call that is left.
    std::unordered_map<std::uint32_t, std::vector<mir::ValueId>> merged_calls_;
    // Variables bound to one SSA value, usable as a witness at a call.
    std::vector<std::optional<mir::ValueId>> single_values_;
    struct Function {
        hir::FunctionId source;
        std::string start;
        // Empty for an entry in the interior of another subprogram.
        std::string end_label;
        // A split function's hot part ends at `hot_end`, and its cold part
        // runs from `cold_start` to `end_label`.
        std::string hot_end;
        std::string cold_start;
        bool frame{};
        std::unordered_map<std::uint32_t, Home> homes;
        std::unordered_map<std::uint64_t, Home> parameter_homes;
        std::optional<std::pair<unsigned, std::int64_t>> base;
        // The code of each inline site of the MIR function.
        ScopeTree scopes;
        std::size_t split_instruction{}, end_instruction{};
        // Where each tracked variable is, by its index in the debug table.
        std::unordered_map<std::uint32_t, std::vector<Placement>> placements;
        std::vector<CallSite> calls;
        CodePosition entry_end;
        bool refills_arguments{};
    };

    [[nodiscard]] std::optional<Position> position(SourceLocation location);
    // Prints and returns a new label in the function being emitted.
    CodePosition place_label(std::ostream& output);

    const CompilerOptions& options_;
    hir::Module& module_;
    const mir::ManagedModule& managed_;
    const Program& program_;
    const Subtarget& subtarget_;
    unsigned float_first_{1}, float_last_{};
    [[nodiscard]] bool widened(unsigned reg, std::uint64_t bytes) const {
        return bytes == 4 && float_first_ <= reg && reg <= float_last_;
    }
    ObjectFormat format_;
    // The compilation unit is named after its group's first input.
    std::string name_;
    DebugFiles& files_;
    std::vector<Function> functions_;
    // The function being emitted: its homes, frame base, label stem and
    // label count, MIR body, the inline sites around the code printed last
    // (outermost first), and the code of each site.
    std::unordered_map<std::uint32_t, Home> homes_;
    std::unordered_map<std::uint64_t, Home> parameter_homes_;
    std::optional<std::pair<unsigned, std::int64_t>> base_;
    std::string stem_;
    std::size_t next_label_{};
    std::size_t instruction_{};
    std::span<const mir::DebugFragment> machine_fragments_;
    bool has_fragments_{};
    const mir::ManagedFunction* body_{};
    ScopeTree scopes_;
    std::vector<std::size_t> open_scopes_;
    void prepare_scopes(hir::FunctionId function);
    std::optional<Position> last_row_;
    // The assembler keeps `is_stmt` from one row to the next.
    bool moved_rows_{};
    SourceLocation function_location_;
    std::optional<mir::InlineSiteId> last_site_;
    // Where the hot part of the function being emitted ends and its cold
    // part starts, if it is split.
    CodePosition hot_end_, entry_end_;
    bool at_entry_{};
    std::string cold_start_;
    // The written positions of the parameters of the function being emitted.
    std::vector<Position> parameters_;
    bool prologue_end_{};
    bool rows_{};
    // The variable locations in force, the label where each variable's
    // current one starts, those that ended, the last location label, and
    // whether an instruction follows it.
    std::vector<std::pair<std::uint32_t, DebugLocation>> located_;
    std::unordered_map<std::uint32_t, std::pair<CodePosition, DebugLocation>> open_;
    std::unordered_map<std::uint32_t, std::vector<Placement>> placements_;
    CodePosition location_label_;
    bool instruction_since_label_{true};
    // The state after the first instruction of the code being emitted.
    std::optional<LocationState> writing_;
    bool writing_armed_{};

    [[nodiscard]] LocationState combine_fragments(const LocationState& state) const;
    void apply_locations(std::ostream& output, const LocationState& state);
};

} // namespace cross::native
