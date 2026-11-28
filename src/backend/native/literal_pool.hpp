// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"
#include "target/assembly_format.hpp"

#include <iosfwd>

namespace cross::native {

class LiteralPool {
public:
    void prepare(const machine::Function& function, const hir::Function& entity,
                 std::string_view label_prefix, bool split_section,
                 bool include_rematerialized);

    [[nodiscard]] std::string reference(const machine::LiteralPoolOperand& operand) const;

    // Continue in the function's data section if jump tables follow the pool.
    bool emit(std::ostream& out, ObjectFormat format, const CompilerOptions& options,
              Diagnostics& diagnostics, bool followed_by_tables) const;

private:
    struct Entry {
        machine::LiteralPoolOperand literal;
        std::string label;
    };

    void intern(const machine::LiteralPoolOperand& operand, std::string_view label_prefix,
                std::size_t& next_vector);
    static bool matches(const Entry& entry, const machine::LiteralPoolOperand& operand);

    const machine::Function* function_{};
    const hir::Function* entity_{};
    bool split_section_{};
    std::vector<Entry> entries_;
    std::unordered_map<std::uint32_t, std::vector<Entry>> unit_entries_;
    std::vector<Entry>* shared_{};
};

} // namespace cross::native
