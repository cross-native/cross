// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cross {

void lift_static_locals(Program& program, FunctionDecl& function);

void lift_pointer_argument_strings(Program& program, std::unique_ptr<Expr>& expression,
                                   const FunctionDecl* caller);

bool matches_adapter_signature(const FunctionDecl& source,
                           const FunctionType& destination);

void lift_function_pointer_adapters(Program& program,
                                    std::string_view default_abi);

void lift_initializer_table_entries(Program& program, Diagnostics& diagnostics);

bool expand_raw_inline(Program& program, Diagnostics& diagnostics);

class StringPoolLifter {
public:
    explicit StringPoolLifter(Program& program) : program_(program) {}

    void pointer_argument(std::unique_ptr<Expr>& expression,
                          const FunctionDecl* caller);

    void constant_pointers();

    void run();

private:
    std::string unit_ordinal(const std::string& unit);

    static bool u8_array_string(const TypePtr& type,
                                const std::unique_ptr<Expr>& initializer);

    void rewrite(std::unique_ptr<Expr>& expression,
                 const TypePtr& destination = {});

    void rewrite(Statement& statement);

    Program& program_;
    std::string source_unit_;
    std::shared_ptr<const FunctionScopeIdentity> scope_;
    bool static_initializer_{};
    bool pointers_{};
};

void lift_string_literals(Program& program);

// A compound literal in a static initializer outside a function body is an
// unnamed static object: lift it to a hidden one. A compound literal that
// initializes an object or member of its own type is that initializer.
class CompoundLiteralLifter {
public:
    explicit CompoundLiteralLifter(Program& program) : program_(program) {}

    void run();

private:
    static bool same_value_type(const TypePtr& literal, const TypePtr& destination);

    // The steps of an entry's destination path: members and inclusive array
    // intervals, whose endpoints may still be unknown.
    struct ArraySelection {
        std::optional<std::uint64_t> first, last;
        bool operator==(const ArraySelection&) const = default;
    };
    using Step = std::variant<const RecordMemberDecl*, ArraySelection>;
    std::optional<std::vector<Step>> steps(TypePtr type, const Expr::InitializerEntry& entry,
                                           std::size_t position) const;

    bool replaced_later(const Expr& list, std::size_t index, const TypePtr& type, std::size_t position) const;

    void rewrite(std::unique_ptr<Expr>& expression, const TypePtr& destination = {});

    Program& program_;
    std::string source_unit_;
    bool file_scope_{};
};

} // namespace cross
