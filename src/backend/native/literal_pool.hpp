// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"
#include "target/assembly_format.hpp"

#include <iosfwd>

namespace cross::native {

const DataBaseOptions* literal_data_base(const CompilerOptions& options, unsigned bytes);

// The data base that names the section of mergeable constants of a size.
const DataBaseOptions* merged_data_base(const CompilerOptions& options, unsigned bytes);

// Switches between the function's ordinary data section and ELF sections
// that permit fixed-size entries to share storage at link time.
class LiteralPoolSections {
public:
    LiteralPoolSections(std::ostream& out, ObjectFormat format, const CompilerOptions& options,
                        Diagnostics& diagnostics, const machine::Function& function,
                        const hir::Function& entity, bool split_section);

    bool select(unsigned size = 0, unsigned alignment = 0, const DataBaseOptions* base = nullptr);

private:
    std::ostream& out_;
    ObjectFormat format_;
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    const machine::Function& function_;
    std::string group_;
    bool split_section_;
    const DataBaseOptions* data_base_{};
    std::optional<unsigned> current_;
};

class LiteralPool {
public:
    void prepare(const machine::Function& function, const hir::Function& entity,
                 std::string_view label_prefix, bool split_section,
                 bool include_rematerialized, bool share_vectors);

    bool uses_shared_literals() const { return uses_shared_literals_; }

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
    bool shares(const machine::LiteralPoolOperand& literal) const;

    const machine::Function* function_{};
    const hir::Function* entity_{};
    bool split_section_{};
    bool share_vectors_{};
    bool uses_shared_literals_{};
    std::vector<Entry> entries_;
    std::unordered_map<std::uint32_t, std::vector<Entry>> unit_entries_;
    std::vector<Entry>* shared_{};
};

} // namespace cross::native
