// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/machine_liveness.hpp"
#include "target/target.hpp"

#include <span>

namespace cross::native {

struct InstructionConstraints {
    bool same_bits{};
    std::vector<std::pair<machine::Register, machine::Register>> distinct;
};
using SelectConstraints = std::function<InstructionConstraints(const machine::Instruction&)>;

struct RegisterUnit {
    machine::PhysicalRegisterId id;
    std::uint16_t bits{};
    std::string_view register_class;
    bool compiler_owned{};
    bool writable{true};
};
struct RegisterCandidate {
    std::uint16_t first{};
    std::uint16_t count{1};
    friend bool operator==(RegisterCandidate, RegisterCandidate) = default;
};
struct RegisterClass {
    std::vector<RegisterCandidate> order;
};
struct ClassRule {
    machine::VirtualRegisterClass kind;
    std::uint16_t minimum_bits{}, maximum_bits{};
    std::uint16_t register_class{};
};
// A value of register class `from` that is at most `bits` wide may live in
// a register of class `to` as its home (machine::Function::
// virtual_register_homes): one instruction moves it each way, the move that
// replaces a reload in `reload_cycles` and the one that replaces a store in
// `store_cycles`, both weighed like the target's frame accesses.
struct RegisterTransfer {
    std::uint16_t from{}, to{};
    std::uint16_t bits{};
    std::uint16_t reload_cycles{}, store_cycles{};
};
struct CallPreservation {
    std::vector<std::uint16_t> preserved_bits;
    [[nodiscard]] bool preserves(RegisterCandidate candidate, unsigned bits) const;
    [[nodiscard]] DenseSet required_saves(const CallPreservation& callee) const;
};
struct RegisterFile {
    // Indexed by target physical identity; gaps have zero bits.
    std::vector<RegisterUnit> units;
    std::vector<RegisterClass> classes;
    std::vector<ClassRule> class_rules;
    std::vector<RegisterTransfer> transfers;
    std::vector<DenseSet> subsets;
    DenseSet reserved;
    // Registers that only copies reach. Moving one to or from memory takes
    // the scratch of a PHI edge.
    DenseSet copy_only;
    // The register that the address of a distant home takes, if any.
    std::optional<std::uint32_t> home_address;
    // Whether a copy can move a value to a register of another class.
    bool copies_between_classes{true};
    // For overlapping scalar views, the smallest independently addressable
    // part of a register, in increasing address and register order.
    std::uint16_t part_bits{};
    [[nodiscard]] RegisterCandidate view(std::uint32_t id, unsigned bits) const {
        return {static_cast<std::uint16_t>(id),
                static_cast<std::uint16_t>(part_bits && bits > part_bits ? bits / part_bits : 1)};
    }
    [[nodiscard]] std::optional<std::uint16_t> class_for(
        machine::VirtualRegisterClass kind, unsigned bits) const;
    template <typename Visitor> void each_unit(RegisterCandidate candidate, Visitor&& visitor) const {
        for (unsigned unit = candidate.first; unit < candidate.first + unsigned(candidate.count); ++unit) {
            visitor(unit);
        }
    }
    [[nodiscard]] bool intersects(const DenseSet& set, RegisterCandidate candidate) const {
        bool found = false;
        each_unit(candidate, [&](unsigned unit) { found |= set.contains(unit); });
        return found;
    }
    void insert_units(DenseSet& set, RegisterCandidate candidate) const {
        each_unit(candidate, [&](unsigned unit) { set.insert(unit); });
    }
    [[nodiscard]] bool overlaps(RegisterCandidate a, RegisterCandidate b) const {
        return a.first < b.first + b.count && b.first < a.first + a.count;
    }
    [[nodiscard]] DenseSet candidate_units(RegisterCandidate candidate) const;
    [[nodiscard]] bool available(RegisterCandidate candidate) const;
    [[nodiscard]] std::vector<unsigned> tuple_candidates(unsigned bank) const {
        std::vector<unsigned> order;
        for (auto color : classes[bank].order)
            if (available(color)) order.push_back(color.first);
        return order;
    }

};
using RegisterIdentity = std::function<std::optional<machine::PhysicalRegisterId>(std::string_view)>;
// The target may release compiler-owned storage for a function whose frame
// does not need it. Model and option reservations still apply to every alias.
[[nodiscard]] RegisterFile build_register_file(const TargetInfo& target,
    const CompilerOptions& options, const AbiEntry& abi, const RegisterIdentity& identity,
    std::span<const machine::PhysicalRegisterId> released = {});
[[nodiscard]] CallPreservation call_preservation(const RegisterFile& file,
    const TargetInfo& target, const AbiEntry& abi, bool pic, const RegisterIdentity& identity);
[[nodiscard]] CallPreservation instruction_preservation(const RegisterFile& file,
    const machine::Instruction& call);

} // namespace cross::native
