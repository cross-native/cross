// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/code_ending.hpp"
#include "target/target.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace cross::mir {

struct RegisterOperand {
    std::string name;
    std::string storage;
    unsigned bits{};
};

struct ImmediateOperand {
    std::uint64_t value{};
    unsigned bits{};
    bool patch{};
    std::optional<PatchSink> patch_sink;
    std::uint32_t patch_id{};
    std::optional<data::AddressConstant> address;
};

struct LabelOperand {
    BlockId target;
    std::optional<hir::LabelId> external;
    std::optional<hir::FunctionId> function{};
};

struct MemoryOperand {
    RegisterOperand base;
    std::optional<RegisterOperand> index;
    unsigned scale{1};
    std::int64_t displacement{};
    unsigned bits{};
    bool is_volatile{};
    bool is_atomic{};
    // A static-duration object, addressed relative to the instruction
    // pointer or at its fixed address; base and index are then unused.
    std::optional<hir::ObjectId> object;
};

struct Operand {
    enum class Kind { Register, Immediate, Label, Memory } kind{Kind::Immediate};
    SourceLocation location;
    RegisterOperand reg;
    ImmediateOperand immediate;
    LabelOperand label;
    MemoryOperand memory;
};

struct Instruction {
    SourceLocation location;
    const InstructionEntry* form{};
    std::vector<Operand> operands;
};

enum class BlockExitKind { None, Fallthrough, Instruction, Unreachable };

struct RawBlock {
    BlockId id;
    SourceLocation location;
    std::string source_label;
    std::optional<hir::LabelId> source_label_id;
    std::vector<Instruction> instructions;
    std::vector<BlockId> predecessors;
    std::vector<BlockId> successors;
    BlockExitKind exit{BlockExitKind::None};
    bool reachable{};
};

struct RawFunction {
    hir::FunctionId source;
    SourceLocation location;
    std::string symbol;
    Linkage linkage{Linkage::Group};
    std::optional<std::string> section;
    unsigned minimum_alignment{1};
    BlockId entry;
    std::vector<RawBlock> blocks;
    std::vector<BlockId> layout;
    struct PatchOrigin {
        hir::FunctionId lexical_function;
        SourceLocation expression;
    };
    std::vector<PatchOrigin> patch_origins;
    // The most bytes the body's own stack instructions hold.
    std::uint64_t stack_depth{};
};

struct RawModule {
    [[nodiscard]] bool owns(hir::FunctionId id) const {
        return definitions.contains(id.value);
    }

    std::vector<RawFunction> functions;
    std::unordered_set<std::uint32_t> definitions;
    std::unordered_set<std::uint32_t> object_definitions;
    // Objects that raw bodies read, write, or take the address of.
    std::unordered_set<std::uint32_t> object_references;
    // Direct jump targets that managed MIR alone cannot see.
    std::unordered_set<std::uint32_t> function_references;
};

// The stack a function uses itself: the most bytes below its caller's
// stack pointer, and whether it also allocates at run time.
struct StackUsage {
    std::uint64_t bytes{};
    bool dynamic{};
};

// The assembly of one function followed by its jump tables and literals.
struct FunctionAssembly {
    hir::FunctionId function;
    std::string text;
    StackUsage stack{};
    // The function draws on its unit's shared literal pool.
    bool unit_literals{};
    Endings endings{};
};

// Managed functions, after directives that precede every definition.
struct ManagedAssembly {
    std::string header;
    std::vector<FunctionAssembly> functions;
};

struct AssemblyBundle {
    struct PatchRelocation {
        PatchSink sink;
        std::string end_label;
        unsigned field_bytes{};
    };

    [[nodiscard]] bool owns(hir::FunctionId id) const {
        return definitions.contains(id.value);
    }
    [[nodiscard]] bool owns(hir::ObjectId id) const {
        return object_definitions.contains(id.value);
    }

    std::unordered_set<std::uint32_t> definitions;
    std::unordered_set<std::uint32_t> object_definitions;
    std::vector<PatchRelocation> patch_relocations;
    // Each raw function; module_assembly holds them all followed by the data
    // that the serializers emit as top-level assembly.
    std::vector<FunctionAssembly> functions;
    std::string module_assembly;
};

} // namespace cross::mir
