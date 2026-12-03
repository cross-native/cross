// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/target.hpp"
#include "target/x86_64/encodings.hpp"

namespace cross::x86_64 {

struct ModelOperandForm {
    InstructionOperandEntry field;
    encoding::Kind kind{};
    std::optional<InstructionOperandRole> memory_role;
};

struct NamedEncoding {
    std::string mnemonic;
    encoding::Form form;
};

// Built-in signature, individual encoding, or ordered assembler alternatives.
struct ModelInstructionForm {
    std::vector<NamedEncoding> alternatives;
    std::vector<ModelOperandForm> operands;
    std::optional<encoding::Form> encoding;
    std::vector<std::string> requires_features;
    std::string locked_mnemonic;
    int stack_delta{};
    int x87_stack_delta{};
    bool x87_stack_reset{};
    std::optional<unsigned> mask;
    bool zeroing{};
    std::optional<unsigned> broadcast;
    unsigned broadcast_count{};
    std::string_view rounding;
};

std::optional<ModelOperandForm> model_operand(const TargetInfo& target, std::string_view type);

// Fills the opcode and field layout of a declarative form. The caller
// supplies the mnemonic and the operands, in destination-first order.
std::optional<std::string> model_encoding(const TargetInfo& target, std::string_view text,
                                          encoding::Form& form);
std::optional<std::string> model_alternative(const TargetInfo& target, std::string_view row,
                                             const encoding::Form& defaults, NamedEncoding& result);
std::optional<std::string> model_encoding_defaults(std::string_view text, encoding::Form& defaults);
bool assembler_alias(std::string_view mnemonic);
unsigned mnemonic_suffix(char last);

} // namespace cross::x86_64
