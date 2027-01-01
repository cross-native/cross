// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/abi_lowering.hpp"
#include "target/variadic.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace cross {

bool layout_uses_register(const SignatureLayout& layout, std::string_view name) {
    const auto in = [&](const std::vector<ValuePiece>& pieces) {
        return std::any_of(pieces.begin(), pieces.end(), [&](const ValuePiece& piece) {
            return piece.location.kind == LocationKind::Register && piece.location.reg == name;
        });
    };
    return std::any_of(layout.call.implicit_register_values.begin(),
                       layout.call.implicit_register_values.end(),
                       [&](const AbiImplicitRegisterValue& value) { return value.reg == name; }) ||
           std::any_of(layout.call.arguments.begin(), layout.call.arguments.end(),
                       [&](const ArgumentAssignment& argument) {
                           return in(argument.pieces) || in(argument.shadows);
                       }) ||
           std::any_of(layout.results.begin(), layout.results.end(),
                       [&](const ReturnAssignment& result) {
                           return in(result.pieces) || result.indirect_result_reg == name;
                       });
}
namespace {

struct PieceRequest {
    const AbiRegisterBank* bank{};
    std::uint32_t value_bit_offset{};
    std::uint32_t value_bits{};
    std::uint32_t carrier_bits{};
    std::uint32_t indirect_value_bits{};
    AbiExtensionKind extension{AbiExtensionKind::None};
    // The kind of the value that the piece carries part of.
    ScalarKind kind{ScalarKind::Integer};
    // An indirect piece whose callee copies the value it addresses.
    bool callee_copies{};
    AbiExtensionKind promotion{AbiExtensionKind::None};
};

struct LoweredValue {
    std::vector<PieceRequest> pieces;
    const AbiRule* rule{};
    // Positions every cursor of the rule is aligned to before placement.
    std::size_t cursor_alignment{1};
    bool force_stack{};
    bool ignored{};
    bool indirect{};
};

struct AllocationState {
    std::unordered_map<std::string, std::size_t> cursors;
    std::unordered_map<std::string, std::size_t> bank_uses;
    std::size_t stack_cursor{};
    std::size_t high_water{};
};

// NamedArgument: a named argument of a variadic function, which
// fixed_arguments rules place unless they exclude variadic functions.
enum class RuleUse { FixedArgument, NamedArgument, VariadicArgument, Result, VariadicResult };

constexpr AbiValueKind model_kind(ScalarKind kind) {
    switch (kind) {
    case ScalarKind::Integer: return AbiValueKind::Integer;
    case ScalarKind::Floating: return AbiValueKind::Floating;
    case ScalarKind::Pointer: return AbiValueKind::Pointer;
    case ScalarKind::Pair: return AbiValueKind::Pair;
    case ScalarKind::Aggregate: return AbiValueKind::Aggregate;
    case ScalarKind::Array: return AbiValueKind::Array;
    case ScalarKind::Vector: return AbiValueKind::Vector;
    case ScalarKind::Zero: return AbiValueKind::Zero;
    }
    return AbiValueKind::Any;
}

const AbiRegisterBank* find_bank(const AbiEntry& abi,
                                 std::string_view name) {
    const auto found = std::find_if(
        abi.banks.begin(), abi.banks.end(),
        [&](const AbiRegisterBank& bank) {
            return bank.canonical_name == name;
        });
    return found == abi.banks.end() ? nullptr : &*found;
}

bool has_feature(AbiFeatureSet features, std::string_view sought) {
    return std::find(features.begin(), features.end(), sought) !=
           features.end();
}

bool feature_match(const AbiRule& rule, AbiFeatureSet features) {
    return std::all_of(
               rule.required_features.begin(),
               rule.required_features.end(),
               [&](const std::string& feature) {
                   return has_feature(features, feature);
               }) &&
           std::none_of(
               rule.forbidden_features.begin(),
               rule.forbidden_features.end(),
               [&](const std::string& feature) {
                   return has_feature(features, feature);
               });
}

// Whether every scalar is aligned at its place in the whole value, in which
// VALUE starts at bit BASE. A record of a lower alignment can hold them.
bool naturally_aligned(const AbiValue& value, std::uint32_t base = 0, unsigned depth = 0) {
    if (depth >= 64) return false;
    const auto aligned = [&](const AbiValue& element, std::uint32_t offset) {
        return (element.bits || element.alignment_bits == 0 || offset % element.alignment_bits == 0) &&
               naturally_aligned(element, offset, depth + 1);
    };
    std::uint32_t running = base;
    for (std::size_t index = 0; index < value.elements.size(); ++index) {
        const auto& element = value.elements[index];
        const auto offset = index < value.element_offsets_bits.size()
                                ? base + value.element_offsets_bits[index]
                                : running;
        if (!aligned(element, offset)) return false;
        running = offset + element.mode.bits;
    }
    if (value.mode.kind == ScalarKind::Array &&
        value.element_count > value.elements.size() &&
        value.elements.size() == 1) {
        // Places repeat their alignment after the largest one, 64 bytes.
        const auto& element = value.elements.front();
        for (std::uint32_t index = 1; index < std::min(value.element_count, 64U); ++index)
            if (!aligned(element, base + index * element.mode.bits)) return false;
    }
    return true;
}

std::size_t value_bytes(const AbiValue& value, const AbiEntry& abi) {
    if (value.transport == ValueTransport::ByReference) {
        return (abi.address_bits + 7U) / 8U;
    }
    if (value.mode.kind == ScalarKind::Zero) return 0;
    return std::max<std::size_t>(1, (value.mode.bits + 7U) / 8U);
}

std::size_t value_alignment(const AbiValue& value,
                            const AbiEntry& abi) {
    // By-reference Cross parameters transport an address, not the referent's
    // object representation.  A highly aligned record must therefore not
    // over-align a spilled pointer channel.
    if (value.transport == ValueTransport::ByReference) {
        const auto bytes = (abi.address_bits + 7U) / 8U;
        return std::max<std::size_t>(
            1, std::min<std::size_t>(bytes, abi.stack_alignment));
    }
    if (value.alignment_bits != 0) {
        return std::max<std::size_t>(
            1, (value.alignment_bits + 7U) / 8U);
    }
    const auto bytes = value_bytes(value, abi);
    const auto natural =
        bytes >= 16 ? 16U : bytes >= 8 ? 8U : bytes >= 4 ? 4U
                                                : bytes >= 2 ? 2U : 1U;
    return std::max<std::size_t>(
        std::min<std::size_t>(natural, abi.stack_alignment),
        std::min<std::size_t>(bytes, abi.stack_slot_bytes));
}

bool rule_matches(const AbiEntry& abi, const AbiRule& rule,
                  const AbiValue& value, RuleUse use,
                  AbiFeatureSet features,
                  const AllocationState* allocation = nullptr,
                  std::size_t argument_index = 0, bool member = false) {
    const auto kind = model_kind(
        value.transport == ValueTransport::ByReference
            ? ScalarKind::Pointer
            : value.mode.kind);
    const auto bits =
        value.transport == ValueTransport::ByReference
            ? static_cast<std::uint16_t>(abi.address_bits)
            : value.mode.bits;
    if (!feature_match(rule, features)) return false;
    if ((use == RuleUse::FixedArgument && !rule.fixed_arguments) ||
        (use == RuleUse::NamedArgument &&
         (!rule.fixed_arguments || !rule.variadic_functions)) ||
        (use == RuleUse::VariadicArgument &&
         (!rule.variadic_arguments || !rule.variadic_functions)) ||
        (use == RuleUse::VariadicResult && (!rule.results || !rule.variadic_functions)) ||
        (use == RuleUse::Result && !rule.results)) {
        return false;
    }
    if (use != RuleUse::Result && use != RuleUse::VariadicResult) {
        if (rule.argument_limit != 0 &&
            argument_index >= rule.argument_limit) {
            return false;
        }
        if (allocation && std::any_of(
                rule.requires_unused_banks.begin(),
                rule.requires_unused_banks.end(),
                [&](const std::string& bank) {
                    const auto found = allocation->bank_uses.find(bank);
                    return found != allocation->bank_uses.end() &&
                           found->second != 0;
                })) {
            return false;
        }
    }
    if ((rule.members == AbiMemberScope::Only && !member) ||
        (rule.members == AbiMemberScope::None && member)) {
        return false;
    }
    const auto form = value.union_value ? AbiValueKind::Union
                                        : AbiValueKind::Structure;
    if (std::none_of(rule.matches.begin(), rule.matches.end(),
                     [&](AbiValueKind wanted) {
                         return wanted == AbiValueKind::Any ||
                                wanted == kind ||
                                (kind == AbiValueKind::Aggregate &&
                                 wanted == form);
                     })) {
        return false;
    }
    if (bits < rule.min_bits ||
        (rule.max_bits != 0 && bits > rule.max_bits)) {
        return false;
    }
    if (rule.min_alignment != 0 && value_alignment(value, abi) < rule.min_alignment) return false;
    const bool repeats = kind == AbiValueKind::Array || kind == AbiValueKind::Vector;
    if ((repeats && value.element_count > rule.max_elements) ||
        (kind == AbiValueKind::Aggregate &&
         value.elements.size() > rule.max_elements)) {
        return false;
    }
    if (repeats && !rule.element_kinds.empty() &&
        (value.elements.empty() ||
         std::ranges::find(rule.element_kinds, model_kind(value.elements.front().mode.kind)) ==
             rule.element_kinds.end())) {
        return false;
    }
    return !rule.require_natural_alignment || naturally_aligned(value);
}

bool checked_align(std::size_t value, std::size_t alignment,
                   std::size_t& result) {
    if (alignment == 0) return false;
    const auto remainder = value % alignment;
    const auto padding = remainder == 0 ? 0 : alignment - remainder;
    if (value > std::numeric_limits<std::size_t>::max() - padding) {
        return false;
    }
    result = value + padding;
    return true;
}

bool checked_add(std::size_t left, std::size_t right,
                 std::size_t& result) {
    if (left > std::numeric_limits<std::size_t>::max() - right) {
        return false;
    }
    result = left + right;
    return true;
}

std::uint32_t element_offset(const AbiValue& value,
                             std::size_t index,
                             std::uint32_t running) {
    return index < value.element_offsets_bits.size()
               ? value.element_offsets_bits[index]
               : running;
}

std::optional<LoweredValue> lower_value(const AbiEntry& abi,
                                        const AbiValue& value,
                                        RuleUse use,
                                        AbiFeatureSet features,
                                        const AllocationState* allocation = nullptr,
                                        std::size_t argument_index = 0,
                                        unsigned depth = 0) {
    if (depth >= 64) return std::nullopt;
    for (const auto& candidate : abi.rules) {
        if (!rule_matches(abi, candidate, value, use, features,
                          allocation, argument_index, depth != 0)) {
            continue;
        }
        const auto* rule = &candidate;
        auto attempt = [&]() -> std::optional<LoweredValue> {
            LoweredValue result;
            result.rule = rule;
            result.cursor_alignment = rule->cursor_alignment;
            if (rule->cursor_alignment_value) {
                // The placed value's alignment, capped like the stack's;
                // an indirect rule places an address.
                const auto bytes = rule->action == AbiRuleAction::Indirect
                    ? (abi.address_bits + 7U) / 8U
                    : value_alignment(value, abi);
                result.cursor_alignment = std::max<std::size_t>(
                    1, std::min<std::size_t>(bytes, abi.stack_alignment) /
                           abi.stack_slot_bytes);
            }
            const auto effective_bits =
                value.transport == ValueTransport::ByReference
                    ? static_cast<std::uint16_t>(abi.address_bits)
                    : value.mode.bits;
            const auto kind = value.transport == ValueTransport::ByReference
                                  ? ScalarKind::Pointer
                                  : value.mode.kind;
            const auto* bank = find_bank(abi, rule->bank);
            const auto unit_bits =
                rule->unit_bits != 0
                    ? rule->unit_bits
                    : bank ? bank->register_bits : 0U;
            const auto carrier = [&](unsigned bits) {
                return std::max<unsigned>(bits, rule->carrier_bits);
            };
            // The carrier bits above a narrower integer piece.
            const auto promotion = [&](unsigned bits) {
                if (bits >= carrier(bits) || (kind != ScalarKind::Integer &&
                                              kind != ScalarKind::Pointer)) {
                    return AbiExtensionKind::None;
                }
                switch (rule->promotion) {
                case AbiPromotionKind::None: break;
                case AbiPromotionKind::Zero: return AbiExtensionKind::Zero;
                case AbiPromotionKind::Sign: return AbiExtensionKind::Sign;
                case AbiPromotionKind::Type:
                    return value.signed_integer && kind == ScalarKind::Integer
                        ? AbiExtensionKind::Sign
                        : AbiExtensionKind::Zero;
                }
                return AbiExtensionKind::None;
            };

            switch (rule->action) {
    case AbiRuleAction::Direct:
        if (!bank || effective_bits == 0 ||
            effective_bits > bank->register_bits) {
            return std::nullopt;
        }
        result.pieces.push_back(
            {bank, 0, effective_bits, carrier(effective_bits), 0,
             rule->extension, kind, false, promotion(effective_bits)});
        break;
    case AbiRuleAction::Split:
    case AbiRuleAction::Coerce: {
        if (!bank || unit_bits == 0 || effective_bits == 0) {
            return std::nullopt;
        }
        std::uint32_t unit = rule->short_unit_first && value.byte_order == ByteOrder::Big &&
                                     effective_bits % unit_bits
                                 ? effective_bits % unit_bits : unit_bits;
        for (std::uint32_t offset = 0; offset < effective_bits;
             offset += std::exchange(unit, unit_bits)) {
            const auto bits = static_cast<std::uint16_t>(
                std::min<std::uint32_t>(unit, effective_bits - offset));
            // Only the top piece holds the value's sign.
            const bool top = offset + bits >= effective_bits;
            result.pieces.push_back(
                {bank, offset, bits, carrier(bits), 0,
                 rule->extension, kind, false,
                 top ? promotion(bits) : AbiExtensionKind::None});
        }
        break;
    }
    case AbiRuleAction::Flatten: {
        std::uint32_t running{};
        for (std::size_t index = 0; index < value.elements.size();
             ++index) {
            const auto offset =
                element_offset(value, index, running);
            auto child =
                lower_value(abi, value.elements[index], use, features,
                            allocation, argument_index, depth + 1);
            if (!child || child->force_stack || child->indirect) {
                return std::nullopt;
            }
            for (auto piece : child->pieces) {
                piece.value_bit_offset += offset;
                result.pieces.push_back(std::move(piece));
            }
            running = offset + value.elements[index].mode.bits;
        }
        if ((value.mode.kind == ScalarKind::Array || value.mode.kind == ScalarKind::Vector) &&
            value.element_count > value.elements.size() &&
            value.elements.size() == 1) {
            const auto first = result.pieces;
            for (std::uint32_t index = 1;
                 index < value.element_count; ++index) {
                const auto offset = index * value.elements.front().mode.bits;
                for (auto piece : first) {
                    piece.value_bit_offset += offset;
                    result.pieces.push_back(std::move(piece));
                }
            }
        }
        if (rule->uniform_members) {
            // Members at one offset, as in a union, count once; the members
            // share one kind and width and fill the value.
            std::vector<PieceRequest> members;
            for (const auto& piece : result.pieces) {
                const auto same = std::find_if(
                    members.begin(), members.end(),
                    [&](const PieceRequest& member) {
                        return member.value_bit_offset ==
                               piece.value_bit_offset;
                    });
                if (same != members.end()) continue;
                if (members.size() == rule->max_members) return std::nullopt;
                members.push_back(piece);
            }
            std::sort(members.begin(), members.end(),
                      [](const PieceRequest& left, const PieceRequest& right) {
                          return left.value_bit_offset < right.value_bit_offset;
                      });
            const auto uniform = [&](const PieceRequest& piece) {
                return piece.kind == members.front().kind &&
                       piece.value_bits == members.front().value_bits;
            };
            if (members.empty()) return std::nullopt;
            // The object representation of a floating scalar may include
            // padding of its own (extended precision in a 16-byte slot).
            auto stride = unsigned(members.front().value_bits);
            if (members.front().kind == ScalarKind::Floating && !std::has_single_bit(stride) &&
                !value.elements.empty() && value.elements.front().mode.kind == ScalarKind::Floating)
                stride = std::max(stride, value.elements.front().alignment_bits);
            if (!std::all_of(result.pieces.begin(), result.pieces.end(), uniform) ||
                members.size() * stride != effective_bits) {
                return std::nullopt;
            }
            for (std::size_t index = 0; index < members.size(); ++index) {
                if (members[index].value_bit_offset !=
                    index * stride) {
                    return std::nullopt;
                }
            }
            result.pieces = std::move(members);
        }
        if (result.pieces.size() > rule->max_members) return std::nullopt;
        if (!rule->member_banks.empty() &&
            (value.flexible_array ||
             std::any_of(result.pieces.begin(), result.pieces.end(),
                        [&](const PieceRequest& piece) {
                            return !piece.bank ||
                                   std::find(rule->member_banks.begin(),
                                             rule->member_banks.end(),
                                             piece.bank->canonical_name) ==
                                       rule->member_banks.end();
                        }))) {
            return std::nullopt;
        }
        if (!rule->merge_banks.empty() && !result.pieces.empty()) {
            const auto requires_full_chunk = [&](const AbiRegisterBank* register_bank) {
                return register_bank && std::ranges::find(
                    rule->merge_full_chunk_banks, register_bank->canonical_name) !=
                    rule->merge_full_chunk_banks.end();
            };
            // A single wide child (notably a fixed vector) already names one
            // legal carrier and may encode an ABI continuation class inside
            // that carrier. Preserve it rather than splitting it into chunks.
            const bool preserve_wide =
                result.pieces.size() == 1 && result.pieces.front().bank &&
                std::find(rule->merge_banks.begin(),
                          rule->merge_banks.end(),
                          result.pieces.front().bank->canonical_name) !=
                    rule->merge_banks.end() &&
                !requires_full_chunk(result.pieces.front().bank) &&
                result.pieces.front().value_bits > rule->unit_bits &&
                result.pieces.front().value_bit_offset % rule->unit_bits == 0 &&
                result.pieces.front().value_bits <=
                    result.pieces.front().bank->register_bits;
            if (!preserve_wide) {
                std::vector<PieceRequest> merged;
                const auto precedence = [&](const AbiRegisterBank* piece_bank) {
                    const auto found = std::find(
                        rule->merge_banks.begin(), rule->merge_banks.end(),
                        piece_bank ? piece_bank->canonical_name : std::string{});
                    return found == rule->merge_banks.end()
                               ? rule->merge_banks.size()
                               : static_cast<std::size_t>(
                                     found - rule->merge_banks.begin());
                };
                for (std::uint32_t begin = 0; begin < effective_bits;
                     begin += rule->unit_bits) {
                    const auto end = std::min<std::uint32_t>(
                        effective_bits, begin + rule->unit_bits);
                    const AbiRegisterBank* selected{};
                    auto selected_precedence = rule->merge_banks.size();
                    for (const auto& piece : result.pieces) {
                        const auto piece_end =
                            piece.value_bit_offset + piece.value_bits;
                        if (piece.value_bit_offset >= end ||
                            piece_end <= begin) {
                            continue;
                        }
                        if (requires_full_chunk(piece.bank) &&
                            (piece.value_bit_offset != begin ||
                             piece.value_bits != rule->unit_bits)) {
                            continue;
                        }
                        const auto priority = precedence(piece.bank);
                        if (priority == rule->merge_banks.size()) {
                            return std::nullopt;
                        }
                        if (!selected || priority < selected_precedence) {
                            selected = piece.bank;
                            selected_precedence = priority;
                        }
                    }
                    if (!selected) {
                        if (const auto* padding =
                                find_bank(abi, rule->padding_bank)) {
                            merged.push_back(
                                {padding, begin,
                                 static_cast<std::uint16_t>(end - begin),
                                 static_cast<std::uint16_t>(rule->unit_bits)});
                        }
                        continue;
                    }
                    // Bank merging creates a new raw aggregate carrier.  A
                    // scalar child's extension does not describe aggregate
                    // padding (for example, a struct containing an i8 is not
                    // passed as a sign-extended scalar i8), so the rebuilt
                    // transport deliberately starts with no extension.
                    merged.push_back(
                        {selected, begin,
                         static_cast<std::uint16_t>(end - begin),
                         static_cast<std::uint16_t>(rule->unit_bits)});
                }
                result.pieces = std::move(merged);
            }
        }
        if (depth == 0 && (use == RuleUse::Result || use == RuleUse::VariadicResult) && rule->require_result_bank_capacity) {
            // Test the result's shape against empty banks. Placement may
            // still fail later if other results have used the shared cursor.
            std::unordered_map<std::string_view, std::size_t> cursors;
            for (const auto& piece : result.pieces) {
                if (cursors[piece.bank->cursor]++ >= piece.bank->results.size())
                    return std::nullopt;
            }
        }
        if (result.pieces.empty()) result.ignored = true;
        break;
    }
    case AbiRuleAction::Indirect: {
        if (!bank || bank->register_bits < abi.address_bits) {
            return std::nullopt;
        }
        result.indirect = true;
        const auto indirect_unit =
            rule->unit_bits != 0 ? rule->unit_bits : effective_bits;
        if (indirect_unit == 0 || indirect_unit > effective_bits) {
            return std::nullopt;
        }
        for (std::uint32_t offset = 0; offset < effective_bits;) {
            const auto chunk = std::min<std::uint32_t>(indirect_unit, effective_bits - offset);
            result.pieces.push_back(
                {bank, offset,
                 static_cast<std::uint16_t>(abi.address_bits),
                 static_cast<std::uint16_t>(bank->register_bits), chunk,
                 AbiExtensionKind::None, ScalarKind::Pointer, rule->callee_copies});
            offset += chunk;
        }
        break;
    }
    case AbiRuleAction::Stack:
        result.force_stack = true;
        break;
    case AbiRuleAction::Ignore:
        result.ignored = true;
        break;
            }
            return result;
        }();
        if (attempt) {
            if (!depth && !rule->required_member_bank.empty() &&
                std::ranges::none_of(attempt->pieces, [&](const auto& piece) {
                    return piece.bank && piece.bank->canonical_name == rule->required_member_bank;
                })) continue;
            // Test the complete candidate without consuming either bank.
            if (!depth && allocation && rule->require_argument_bank_capacity) {
                auto cursors = allocation->cursors;
                for (const auto& piece : attempt->pieces) {
                    auto& next = cursors[piece.bank->cursor];
                    next = (next + attempt->cursor_alignment - 1) & ~(attempt->cursor_alignment - 1);
                }
                if (std::ranges::any_of(attempt->pieces, [&](const auto& piece) {
                        return cursors[piece.bank->cursor]++ >= piece.bank->arguments.size();
                    })) continue;
            }
            if (!depth && use == RuleUse::VariadicArgument && abi.variadic_stack_slot_bytes)
                attempt->force_stack = true;
            return attempt;
        }
        // Recursive flattening is a tentative classification. If one of its
        // leaves cannot be represented by the rule's banks, later matching
        // rules remain authoritative (typically a model-declared memory
        // fallback). No ABI name or aggregate class is hard-coded here.
    }
    return std::nullopt;
}

ValuePiece register_piece(std::string reg,
                          const PieceRequest& request) {
    return {{LocationKind::Register, std::move(reg), 0},
            request.value_bit_offset, request.value_bits, request.carrier_bits,
            request.indirect_value_bits, request.extension,
            request.callee_copies, request.promotion};
}

ValuePiece stack_piece(const AbiEntry& abi, std::size_t offset,
                       const PieceRequest& request) {
    return {{LocationKind::Stack, {}, offset},
            request.value_bit_offset, request.value_bits, request.carrier_bits,
            request.indirect_value_bits, AbiExtensionKind::None,
            request.callee_copies, abi.promote_stack ? request.promotion : AbiExtensionKind::None};
}

AbiRegisterFailure failure_policy(const AbiEntry& abi,
                                  const LoweredValue& value,
                                  bool arguments) {
    if (value.rule && value.rule->failure_override) {
        return value.rule->failure;
    }
    return arguments ? abi.argument_register_failure
                     : abi.result_register_failure;
}

// The alignment of a whole value on the stack: its rule's stack_alignment
// or the value's own, at most the rule's max_stack_alignment, at least one
// slot.
std::size_t stack_value_alignment(const AbiEntry& abi, const AbiValue& value,
                                  const LoweredValue& lowered) {
    std::size_t alignment = lowered.rule && lowered.rule->stack_alignment != 0
                                ? lowered.rule->stack_alignment
                                : value_alignment(value, abi);
    if (lowered.rule && lowered.rule->max_stack_alignment != 0) {
        alignment = std::min<std::size_t>(alignment,
                                          lowered.rule->max_stack_alignment);
    }
    return std::max<std::size_t>(alignment, abi.stack_slot_bytes);
}

// The alignment of a value whose rule splits it between registers and the
// stack, if it finds no register: only what the rule states.
std::size_t partial_value_alignment(const AbiEntry& abi, const AbiValue& value, const LoweredValue& lowered) {
    const auto* rule = lowered.rule;
    if (rule && rule->stack_alignment_value)
        return std::min<std::size_t>(value_alignment(value, abi), abi.stack_alignment);
    return std::max(1U, rule ? rule->stack_alignment : 0U);
}

unsigned stack_object_alignment(const AbiEntry& abi, const ArgumentAssignment& assignment) {
    if (!abi.writable_stack_arguments || assignment.indirect || assignment.pieces.empty() ||
        assignment.value.transport != ValueTransport::Direct ||
        assignment.value.mode.kind != ScalarKind::Aggregate) return 0;
    const auto base = assignment.pieces.front().location.stack_offset;
    std::uint64_t bits = 0;
    for (const auto& piece : assignment.pieces) {
        if (piece.location.kind != LocationKind::Stack || piece.indirect_value_bits ||
            piece.value_bit_offset != bits || piece.value_bits % 8U ||
            piece.location.stack_offset != base + bits / 8U) return 0;
        bits += piece.value_bits;
    }
    if (bits != assignment.value.mode.bits) return 0;
    auto alignment = abi.stack_alignment;
    while (alignment > 1 && base % alignment) alignment /= 2;
    return alignment;
}

// What the stack area holds of an argument: the address of an indirect one,
// whose copy has the size and alignment of the value.
const AbiValue& stacked_value(const AbiValue& value, const LoweredValue& lowered) {
    static const AbiValue address{ScalarMode::pointer(), ValueTransport::ByReference};
    return lowered.indirect && lowered.pieces.size() == 1 ? address : value;
}

bool allocate_stack_value(const AbiEntry& abi, const AbiValue& value,
                          const LoweredValue& lowered,
                          AllocationState& state,
                          ArgumentAssignment& assignment, unsigned variadic_slot) {
    const auto alignment = std::max<std::size_t>(variadic_slot, stack_value_alignment(abi, value, lowered));
    std::size_t base{};
    if (!checked_align(state.stack_cursor, alignment, base)) return false;
    if (value_bytes(value, abi) == 0) {
        assignment.stack_alignment = alignment;
        PieceRequest request;
        assignment.pieces.push_back(stack_piece(abi, base, request));
        return true;
    }
    const auto size = std::max<std::size_t>(
        {abi.stack_slot_bytes, value_bytes(value, abi),
         lowered.rule ? lowered.rule->stack_size : 0U});
    std::size_t end{};
    if (!checked_add(base, size, end)) return false;
    if (variadic_slot && !checked_align(end, variadic_slot, end)) return false;
    state.stack_cursor = end;
    state.high_water = std::max(state.high_water, end);
    assignment.stack_size = end - base;
    assignment.stack_alignment = alignment;

    if (lowered.pieces.empty()) {
        PieceRequest request;
        request.value_bits = value.mode.bits;
        request.carrier_bits = value.mode.bits;
        assignment.pieces.push_back(stack_piece(abi, base, request));
        return true;
    }
    for (const auto& request : lowered.pieces) {
        assignment.pieces.push_back(stack_piece(
            abi, base + request.value_bit_offset / 8U, request));
    }
    return true;
}

bool allocate_partial_stack_piece(
    const AbiEntry& abi, const PieceRequest& request,
    std::size_t cursor, AllocationState& state,
    ArgumentAssignment& assignment, std::size_t minimum_alignment = 1) {
    // A piece wider than a slot keeps its whole carrier; in a packed area
    // it is also aligned like that carrier, and the first piece of a value
    // that no register holds like its rule's stack_alignment.
    const auto bytes = std::max<std::size_t>(
        abi.stack_slot_bytes, (request.carrier_bits + 7U) / 8U);
    std::size_t alignment =
        std::max<std::size_t>(abi.stack_slot_bytes, minimum_alignment);
    std::size_t offset{};
    if (abi.stack_layout == AbiStackLayout::Slots) {
        if (cursor >
            std::numeric_limits<std::size_t>::max() /
                abi.stack_slot_bytes) {
            return false;
        }
        offset = cursor * abi.stack_slot_bytes;
        offset = std::max<std::size_t>(
            offset, abi.argument_stack_base);
        std::size_t end{};
        if (!checked_add(offset, bytes, end)) {
            return false;
        }
        state.stack_cursor = std::max(state.stack_cursor, end);
        state.high_water = std::max(state.high_water, end);
    } else {
        alignment = std::max<std::size_t>(
            alignment, std::min<std::size_t>(bytes, abi.stack_alignment));
        if (!checked_align(state.stack_cursor, alignment, offset) ||
            !checked_add(offset, bytes, state.stack_cursor)) {
            return false;
        }
        state.high_water =
            std::max(state.high_water, state.stack_cursor);
    }
    assignment.pieces.push_back(stack_piece(abi, offset, request));
    assignment.stack_size += bytes;
    assignment.stack_alignment =
        std::max(assignment.stack_alignment, alignment);
    return true;
}

bool allocate_result_stack_value(
    const AbiEntry& abi, const AbiValue& value,
    const LoweredValue& lowered, AllocationState& state,
    ReturnAssignment& assignment) {
    const auto alignment = stack_value_alignment(abi, value, lowered);
    std::size_t base{};
    if (!checked_align(state.stack_cursor, alignment, base)) return false;
    if (value_bytes(value, abi) == 0) {
        assignment.stack_alignment = alignment;
        PieceRequest request;
        assignment.pieces.push_back(stack_piece(abi, base, request));
        return true;
    }
    const auto size = std::max<std::size_t>(
        {abi.stack_slot_bytes, value_bytes(value, abi),
         lowered.rule ? lowered.rule->stack_size : 0U});
    std::size_t end{};
    if (!checked_add(base, size, end)) return false;
    state.stack_cursor = end;
    state.high_water = std::max(state.high_water, end);
    assignment.stack_size = size;
    assignment.stack_alignment = alignment;

    if (lowered.pieces.empty()) {
        PieceRequest request;
        request.value_bits = value.mode.bits;
        request.carrier_bits = value.mode.bits;
        assignment.pieces.push_back(stack_piece(abi, base, request));
        return true;
    }
    for (const auto& request : lowered.pieces) {
        assignment.pieces.push_back(stack_piece(
            abi, base + request.value_bit_offset / 8U, request));
    }
    return true;
}

struct PendingPiece {
    PieceRequest request;
    std::size_t cursor{};
};

struct ArgumentWork {
    LoweredValue lowered;
    bool whole_stack{};
    bool spill{};
    std::vector<PendingPiece> partial_stack;
};

struct ResultWork {
    LoweredValue lowered;
    bool whole_stack{};
    std::vector<PendingPiece> partial_stack;
};

using CursorMap = std::unordered_map<std::string, std::size_t>;

// Some banks share addressable units. A whole homogeneous value
// takes the first aligned run left by earlier allocations, including
// holes below the high water mark. Failed runs consume no units.
struct Backfill {
    std::unordered_map<std::string, std::vector<bool>> used;

    std::optional<bool> assign(const LoweredValue& value, bool arguments,
                               CursorMap& cursors, std::vector<ValuePiece>& pieces) {
        if (value.pieces.empty()) return {};
        const auto* bank = value.pieces.front().bank;
        if (!bank || !bank->backfill_units) return {};
        const auto& names = arguments ? bank->arguments : bank->results;
        const auto stride = bank->backfill_units;
        auto& occupied = used[bank->cursor];
        if (occupied.empty()) occupied.resize(names.size() * stride);
        if (std::ranges::any_of(value.pieces, [&](const auto& r) { return r.bank != bank; })) return false;
        const auto width = value.pieces.size() * stride;
        // A register group can start less often than its individual
        // registers (for example, a quad in a bank of doubles).
        const auto step = std::max<std::size_t>(stride, value.cursor_alignment);
        for (std::size_t start = 0; start + width <= occupied.size() &&
             start / stride + value.pieces.size() <= names.size(); start += step) {
            const auto first = occupied.begin() + static_cast<std::ptrdiff_t>(start);
            const auto last = first + static_cast<std::ptrdiff_t>(width);
            if (std::find(first, last, true) != last) continue;
            std::fill(first, last, true);
            for (std::size_t n = 0; n < value.pieces.size(); ++n)
                pieces.push_back(register_piece(names[start / stride + n], value.pieces[n]));
            auto& cursor = cursors[bank->cursor];
            cursor = std::max(cursor, start + width);
            return true;
        }
        return false;
    }

    void close(const LoweredValue& value, CursorMap& cursors) {
        for (const auto& piece : value.pieces) if (piece.bank && piece.bank->backfill_units) {
            auto& occupied = used[piece.bank->cursor];
            std::fill(occupied.begin(), occupied.end(), true);
            cursors[piece.bank->cursor] = occupied.size();
        }
    }
};

bool prepare_rule_cursors(const LoweredValue& lowered, CursorMap& cursors,
                          CursorMap& starts) {
    const auto alignment = lowered.cursor_alignment;
    for (const auto& piece : lowered.pieces) {
        if (!piece.bank || starts.contains(piece.bank->cursor)) continue;
        std::size_t aligned{};
        if (!checked_align(cursors[piece.bank->cursor], alignment,
                           aligned)) {
            return false;
        }
        cursors[piece.bank->cursor] = aligned;
        starts.emplace(piece.bank->cursor, aligned);
    }
    return true;
}

bool finish_rule_cursors(const LoweredValue& lowered, CursorMap& cursors,
                         const CursorMap& starts) {
    if (!lowered.rule || lowered.rule->cursor_advance == 0) return true;
    for (const auto& [name, start] : starts) {
        const auto found = cursors.find(name);
        if (found == cursors.end() || found->second < start) return false;
        const auto used = found->second - start;
        if (used > lowered.rule->cursor_advance ||
            start > std::numeric_limits<std::size_t>::max() -
                        lowered.rule->cursor_advance) {
            return false;
        }
        found->second = start + lowered.rule->cursor_advance;
    }
    return true;
}

// Moves each cursor that `lowered` uses past the last argument (or result)
// register of the banks that share it.
void exhaust_rule_cursors(const AbiEntry& abi, const LoweredValue& lowered,
                          CursorMap& cursors, bool arguments) {
    for (const auto& piece : lowered.pieces) {
        if (!piece.bank) continue;
        std::size_t end{};
        for (const auto& bank : abi.banks) {
            if (bank.cursor != piece.bank->cursor) continue;
            end = std::max(end, arguments ? bank.arguments.size()
                                          : bank.results.size());
        }
        auto& cursor = cursors[piece.bank->cursor];
        cursor = std::max(cursor, end);
    }
}

void record_rule_banks(const LoweredValue& lowered,
                       AllocationState& state) {
    std::unordered_set<std::string_view> seen;
    for (const auto& piece : lowered.pieces) {
        if (!piece.bank ||
            !seen.insert(piece.bank->canonical_name).second) {
            continue;
        }
        ++state.bank_uses[piece.bank->canonical_name];
    }
}

SignatureClassificationResult signature_fail(
    SignatureLayout layout, ClassificationError error,
    std::size_t value, bool result) {
    return {std::move(layout), error, value, result};
}

bool has_stack_region(const AbiEntry& abi, AbiStackRegion region) {
    return std::find(abi.stack_order.begin(), abi.stack_order.end(),
                     region) != abi.stack_order.end();
}

SignatureClassificationResult classify_signature_values(
    const AbiEntry& abi, std::span<const AbiValue> arguments,
    std::span<const AbiValue> results,
    std::optional<std::size_t> fixed_argument_count,
    AbiFeatureSet features) {
    SignatureLayout layout;
    layout.call.argument_stack_base_size = abi.argument_stack_base;
    layout.call.outgoing_area_alignment = abi.stack_alignment;
    layout.call.arguments.reserve(arguments.size());
    layout.results.reserve(results.size());

    if (fixed_argument_count && *fixed_argument_count > arguments.size()) {
        return signature_fail(
            std::move(layout), ClassificationError::InvalidScalarMode,
            *fixed_argument_count, false);
    }

    std::vector<ArgumentWork> argument_work(arguments.size());
    std::vector<ResultWork> result_work(results.size());
    for (std::size_t index = 0; index < results.size(); ++index) {
        auto lowered = lower_value(
            abi, results[index], fixed_argument_count ? RuleUse::VariadicResult : RuleUse::Result, features);
        if (!lowered) {
            return signature_fail(
                std::move(layout),
                ClassificationError::InvalidScalarMode, index, true);
        }
        ReturnAssignment assignment;
        assignment.result_index = index;
        assignment.value = results[index];
        assignment.mode = results[index].mode;
        assignment.indirect = lowered->indirect;
        layout.results.push_back(std::move(assignment));
        result_work[index].lowered = std::move(*lowered);
    }

    // Hidden result-area pointers are allocated before source arguments.
    // Sharing a model cursor with an ordinary argument bank makes the hidden
    // channel consume that bank; a dedicated cursor (for example AArch64 x8)
    // leaves ordinary arguments untouched.
    AllocationState argument_registers;
    for (std::size_t index = 0; index < results.size(); ++index) {
        auto& work = result_work[index];
        auto& assignment = layout.results[index];
        if (!work.lowered.indirect) continue;
        CursorMap starts;
        if (!prepare_rule_cursors(
                work.lowered, argument_registers.cursors, starts)) {
            return signature_fail(
                std::move(layout), ClassificationError::SizeOverflow,
                index, true);
        }
        for (const auto& request : work.lowered.pieces) {
            if (!request.bank) {
                return signature_fail(
                    std::move(layout),
                    ClassificationError::InvalidScalarMode, index, true);
            }
            auto& cursor =
                argument_registers.cursors[request.bank->cursor];
            if (cursor >= request.bank->arguments.size()) {
                return signature_fail(
                    std::move(layout),
                    ClassificationError::InvalidScalarMode, index, true);
            }
            assignment.pieces.push_back(register_piece(
                request.bank->arguments[cursor++], request));
            if (assignment.indirect_result_reg.empty() &&
                !request.bank->results.empty()) {
                assignment.indirect_result_reg =
                    request.bank->results.front();
            }
        }
        if (!finish_rule_cursors(
                work.lowered, argument_registers.cursors, starts)) {
            return signature_fail(
                std::move(layout), ClassificationError::InvalidScalarMode,
                index, true);
        }
        record_rule_banks(work.lowered, argument_registers);
    }

    // Snapshot after hidden channels and before the first unnamed value,
    // even when there are no named parameters or the last one used no bank.
    Backfill argument_runs, result_runs;
    bool stack_started = false;
    CursorMap named_register_cursors;
    const bool reserve_argument_spills =
        has_stack_region(abi, AbiStackRegion::ArgumentSpills);
    for (std::size_t index = 0; index < arguments.size(); ++index) {
        if (fixed_argument_count == index) {
            named_register_cursors = argument_registers.cursors;
        }
        const auto& value = arguments[index];
        const auto use =
            !fixed_argument_count ? RuleUse::FixedArgument
            : index < *fixed_argument_count ? RuleUse::NamedArgument
                                            : RuleUse::VariadicArgument;
        auto lowered = lower_value(
            abi, value, use, features, &argument_registers, index);
        if (!lowered) {
            return signature_fail(
                std::move(layout),
                ClassificationError::InvalidScalarMode, index, false);
        }
        ArgumentAssignment assignment;
        assignment.argument_index = index;
        assignment.value = value;
        assignment.indirect = lowered->indirect;
        auto& work = argument_work[index];
        work.lowered = std::move(*lowered);

        if (work.lowered.ignored) {
            layout.call.arguments.push_back(std::move(assignment));
            continue;
        }
        if (work.lowered.force_stack) {
            work.whole_stack = true;
            stack_started = true;
            layout.call.arguments.push_back(std::move(assignment));
            continue;
        }

        if (auto run = argument_runs.assign(work.lowered, true, argument_registers.cursors, assignment.pieces)) {
            if (!*run) {
                const auto failure = failure_policy(abi, work.lowered, true);
                if (failure == AbiRegisterFailure::Error)
                    return signature_fail(std::move(layout), ClassificationError::InvalidScalarMode, index, false);
                if (failure == AbiRegisterFailure::Exhaust)
                    argument_runs.close(work.lowered, argument_registers.cursors);
                stack_started = work.whole_stack = true;
            } else work.spill = reserve_argument_spills;
            record_rule_banks(work.lowered, argument_registers);
            layout.call.arguments.push_back(std::move(assignment));
            continue;
        }
        const auto saved_cursors = argument_registers.cursors;
        CursorMap starts;
        if (!prepare_rule_cursors(
                work.lowered, argument_registers.cursors, starts)) {
            return signature_fail(
                std::move(layout), ClassificationError::SizeOverflow,
                index, false);
        }
        bool exhausted = false;
        for (const auto& request : work.lowered.pieces) {
            if (!request.bank) {
                return signature_fail(
                    std::move(layout),
                    ClassificationError::InvalidScalarMode, index, false);
            }
            auto& cursor =
                argument_registers.cursors[request.bank->cursor];
            const auto position = cursor++;
            if (position < request.bank->arguments.size()) {
                assignment.pieces.push_back(register_piece(
                    request.bank->arguments[position], request));
            } else {
                exhausted = true;
                work.partial_stack.push_back({request, position});
            }
        }
        if (!finish_rule_cursors(
                work.lowered, argument_registers.cursors, starts)) {
            return signature_fail(
                std::move(layout), ClassificationError::InvalidScalarMode,
                index, false);
        }
        if (exhausted) {
            auto failure = failure_policy(abi, work.lowered, true);
            if (failure == AbiRegisterFailure::Partial && work.lowered.rule &&
                work.lowered.rule->partial_before_stack && (stack_started || assignment.pieces.empty()))
                failure = AbiRegisterFailure::Exhaust;
            stack_started = true;
            if (failure == AbiRegisterFailure::Error) {
                return signature_fail(
                    std::move(layout),
                    ClassificationError::InvalidScalarMode, index, false);
            }
            if (failure == AbiRegisterFailure::Stack ||
                failure == AbiRegisterFailure::Exhaust) {
                argument_registers.cursors = saved_cursors;
                if (failure == AbiRegisterFailure::Exhaust) {
                    exhaust_rule_cursors(abi, work.lowered,
                                         argument_registers.cursors, true);
                }
                assignment.pieces.clear();
                work.partial_stack.clear();
                work.whole_stack = true;
            }
        } else {
            work.spill = reserve_argument_spills;
        }
        record_rule_banks(work.lowered, argument_registers);
        layout.call.arguments.push_back(std::move(assignment));
    }

    std::unordered_map<std::string, std::size_t> result_cursors;
    for (std::size_t index = 0; index < results.size(); ++index) {
        auto& work = result_work[index];
        auto& assignment = layout.results[index];
        if (work.lowered.ignored || work.lowered.indirect) continue;
        if (work.lowered.force_stack) {
            work.whole_stack = true;
            continue;
        }
        if (auto run = result_runs.assign(work.lowered, false, result_cursors, assignment.pieces)) {
            if (!*run) {
                const auto failure = failure_policy(abi, work.lowered, false);
                if (failure == AbiRegisterFailure::Error)
                    return signature_fail(std::move(layout), ClassificationError::InvalidScalarMode, index, true);
                if (failure == AbiRegisterFailure::Exhaust) result_runs.close(work.lowered, result_cursors);
                work.whole_stack = true;
            }
            continue;
        }
        const auto saved_cursors = result_cursors;
        CursorMap starts;
        if (!prepare_rule_cursors(
                work.lowered, result_cursors, starts)) {
            return signature_fail(
                std::move(layout), ClassificationError::SizeOverflow,
                index, true);
        }
        bool exhausted = false;
        for (const auto& request : work.lowered.pieces) {
            if (!request.bank) {
                return signature_fail(
                    std::move(layout),
                    ClassificationError::InvalidScalarMode, index, true);
            }
            auto& cursor = result_cursors[request.bank->cursor];
            const auto position = cursor++;
            if (position < request.bank->results.size()) {
                assignment.pieces.push_back(register_piece(
                    request.bank->results[position], request));
            } else {
                exhausted = true;
                work.partial_stack.push_back({request, position});
            }
        }
        if (!finish_rule_cursors(
                work.lowered, result_cursors, starts)) {
            return signature_fail(
                std::move(layout), ClassificationError::InvalidScalarMode,
                index, true);
        }
        if (!exhausted) continue;
        const auto failure =
            failure_policy(abi, work.lowered, false);
        if (failure == AbiRegisterFailure::Error) {
            return signature_fail(
                std::move(layout),
                ClassificationError::InvalidScalarMode, index, true);
        }
        if (failure == AbiRegisterFailure::Stack ||
            failure == AbiRegisterFailure::Exhaust) {
            result_cursors = saved_cursors;
            if (failure == AbiRegisterFailure::Exhaust) {
                exhaust_rule_cursors(abi, work.lowered, result_cursors, false);
            }
            assignment.pieces.clear();
            work.partial_stack.clear();
            work.whole_stack = true;
        }
    }

    AllocationState stack;
    stack.stack_cursor = abi.argument_stack_base;
    stack.high_water = abi.argument_stack_base;
    bool allocated_arguments{};
    bool allocated_results{};
    bool allocated_spills{};
    for (const auto region : abi.stack_order) {
        switch (region) {
        case AbiStackRegion::Arguments:
            allocated_arguments = true;
            if (fixed_argument_count && *fixed_argument_count == 0) {
                layout.call.variadic_stack_offset = stack.stack_cursor;
            }
            for (std::size_t index = 0; index < arguments.size();
                 ++index) {
                auto& work = argument_work[index];
                auto& assignment = layout.call.arguments[index];
                if (work.whole_stack) {
                    if (!allocate_stack_value(
                            abi, stacked_value(arguments[index], work.lowered), work.lowered, stack, assignment,
                            fixed_argument_count && index >= *fixed_argument_count ? abi.variadic_stack_slot_bytes : 0)) {
                        return signature_fail(
                            std::move(layout),
                            ClassificationError::SizeOverflow, index,
                            false);
                    }
                } else {
                    auto alignment = assignment.pieces.empty()
                        ? partial_value_alignment(abi, arguments[index], work.lowered) : std::size_t{1};
                    for (const auto& pending : work.partial_stack) {
                        if (!allocate_partial_stack_piece(
                                abi, pending.request, pending.cursor,
                                stack, assignment, alignment)) {
                            return signature_fail(
                                std::move(layout),
                                ClassificationError::SizeOverflow,
                                index, false);
                        }
                        alignment = 1;
                    }
                }
                // A direct argument occupies its whole carrier, including
                // any promotion bits, in the low bytes of the slot.
                const auto& value = arguments[index];
                auto bytes = value_bytes(value, abi);
                if (work.lowered.rule && work.lowered.rule->action == AbiRuleAction::Direct &&
                    !assignment.pieces.empty())
                    bytes = (assignment.pieces.front().carrier_bits + 7U) / 8U;
                if (work.lowered.rule && work.lowered.rule->stack_low_bytes &&
                    value.byte_order == ByteOrder::Big && bytes < abi.stack_slot_bytes &&
                    assignment.stack_size == abi.stack_slot_bytes && !assignment.indirect &&
                    std::all_of(assignment.pieces.begin(), assignment.pieces.end(),
                        [](const ValuePiece& p) { return p.location.kind == LocationKind::Stack; })) {
                    for (auto& piece : assignment.pieces)
                        piece.location.stack_offset += abi.stack_slot_bytes - bytes;
                }
                assignment.stack_object_alignment = stack_object_alignment(abi, assignment);
                // The unnamed arguments start at the next slot.
                if (fixed_argument_count &&
                    index + 1 == *fixed_argument_count &&
                    !checked_align(stack.stack_cursor, std::max(abi.stack_slot_bytes, abi.variadic_stack_slot_bytes),
                                   layout.call.variadic_stack_offset)) {
                    return signature_fail(std::move(layout), ClassificationError::SizeOverflow, index, false);
                }
            }
            break;
        case AbiStackRegion::Results:
            allocated_results = true;
            for (std::size_t index = 0; index < results.size();
                 ++index) {
                auto& work = result_work[index];
                auto& assignment = layout.results[index];
                if (work.whole_stack) {
                    if (!allocate_result_stack_value(
                            abi, results[index], work.lowered, stack,
                            assignment)) {
                        return signature_fail(
                            std::move(layout),
                            ClassificationError::SizeOverflow, index,
                            true);
                    }
                } else {
                    for (const auto& pending : work.partial_stack) {
                        ArgumentAssignment temporary;
                        if (!allocate_partial_stack_piece(
                                abi, pending.request, pending.cursor,
                                stack, temporary)) {
                            return signature_fail(
                                std::move(layout),
                                ClassificationError::SizeOverflow,
                                index, true);
                        }
                        assignment.stack_size += temporary.stack_size;
                        assignment.stack_alignment = std::max(
                            assignment.stack_alignment,
                            temporary.stack_alignment);
                        for (auto piece : temporary.pieces) {
                            assignment.pieces.push_back(
                                std::move(piece));
                        }
                    }
                }
            }
            break;
        case AbiStackRegion::ArgumentSpills: {
            allocated_spills = true;
            std::size_t spill_begin{};
            if (!checked_align(stack.stack_cursor,
                               abi.stack_slot_bytes, spill_begin)) {
                return signature_fail(
                    std::move(layout),
                    ClassificationError::SizeOverflow,
                    arguments.size(), false);
            }
            stack.stack_cursor = spill_begin;
            for (std::size_t index = 0; index < arguments.size();
                 ++index) {
                if (!argument_work[index].spill) continue;
                std::size_t aligned{};
                if (!checked_align(
                        stack.stack_cursor,
                        value_alignment(arguments[index], abi), aligned) ||
                    !checked_add(
                        aligned, value_bytes(arguments[index], abi),
                                 stack.stack_cursor)) {
                    return signature_fail(
                        std::move(layout),
                        ClassificationError::SizeOverflow, index, false);
                }
            }
            std::size_t spill_end{};
            if (!checked_align(stack.stack_cursor,
                               abi.stack_slot_bytes, spill_end)) {
                return signature_fail(
                    std::move(layout),
                    ClassificationError::SizeOverflow,
                    arguments.size(), false);
            }
            stack.stack_cursor = spill_end;
            layout.call.register_spill_size =
                stack.stack_cursor - spill_begin;
            stack.high_water =
                std::max(stack.high_water, stack.stack_cursor);
            break;
        }
        }
    }

    const auto has_argument_stack = std::any_of(
        argument_work.begin(), argument_work.end(),
        [](const ArgumentWork& work) {
            return work.whole_stack || !work.partial_stack.empty();
        });
    const auto has_result_stack = std::any_of(
        result_work.begin(), result_work.end(),
        [](const ResultWork& work) {
            return work.whole_stack || !work.partial_stack.empty();
        });
    if ((has_argument_stack && !allocated_arguments) ||
        (has_result_stack && !allocated_results) ||
        (reserve_argument_spills && !allocated_spills)) {
        return signature_fail(
            std::move(layout), ClassificationError::InvalidScalarMode,
            has_result_stack && !allocated_results ? results.size()
                                                   : arguments.size(),
            has_result_stack && !allocated_results);
    }

    for (const auto& assignment : layout.call.arguments) {
        layout.call.outgoing_area_alignment = std::max(
            layout.call.outgoing_area_alignment,
            assignment.stack_alignment);
    }
    for (const auto& assignment : layout.results) {
        layout.call.outgoing_area_alignment = std::max(
            layout.call.outgoing_area_alignment,
            assignment.stack_alignment);
    }
    layout.call.used_stack_size = stack.high_water;
    if (!checked_align(stack.high_water,
                       layout.call.outgoing_area_alignment,
                       layout.call.outgoing_area_size)) {
        return signature_fail(
            std::move(layout), ClassificationError::SizeOverflow,
            arguments.size(), false);
    }
    if (fixed_argument_count) {
        const auto ordered_cursors = [](const auto& source) {
            std::vector<AbiCursorUsage> result;
            result.reserve(source.size());
            for (const auto& [cursor, count] : source) {
                result.push_back({cursor, count});
            }
            std::sort(result.begin(), result.end(),
                      [](const AbiCursorUsage& left,
                         const AbiCursorUsage& right) {
                          return left.cursor < right.cursor;
                      });
            return result;
        };
        layout.call.cursors =
            ordered_cursors(argument_registers.cursors);
        layout.call.named_cursors = *fixed_argument_count == arguments.size()
            ? layout.call.cursors
            : ordered_cursors(named_register_cursors);

        // A model can request another register-bank view of the same argument
        // slot (for example Win64 floating arguments mirrored in GPRs).
        for (std::size_t index = 0; index < layout.call.arguments.size();
             ++index) {
            auto& assignment = layout.call.arguments[index];
            for (const auto& shadow : abi.variadic_shadows) {
                const bool named = index < *fixed_argument_count;
                if ((named && !shadow.fixed_arguments) ||
                    (!named && !shadow.unnamed_arguments)) {
                    continue;
                }
                const auto* source = find_bank(abi, shadow.source_bank);
                const auto* target = find_bank(abi, shadow.target_bank);
                if (!source || !target) continue;
                for (const auto& piece : assignment.pieces) {
                    if (piece.location.kind != LocationKind::Register) {
                        continue;
                    }
                    const auto found = std::find(
                        source->arguments.begin(), source->arguments.end(),
                        piece.location.reg);
                    if (found == source->arguments.end()) continue;
                    const auto position = static_cast<std::size_t>(
                        found - source->arguments.begin());
                    if (position >= target->arguments.size()) continue;
                    auto duplicate = piece;
                    duplicate.location.reg = target->arguments[position];
                    duplicate.extension = AbiExtensionKind::None;
                    assignment.shadows.push_back(std::move(duplicate));
                }
            }
        }

        if (!abi.variadic_count_cursor.empty() &&
            !abi.variadic_count_register.empty()) {
            const std::uint64_t count = abi_cursor_count(
                layout.call.cursors, abi.variadic_count_cursor);
            // A narrow register says at least how many.
            const auto limit = ~std::uint64_t{} >> (64 - std::clamp(abi.variadic_count_bits, 1U, 64U));
            layout.call.implicit_register_values.push_back(
                {abi.variadic_count_register, std::min(count, limit), abi.variadic_count_bits});
        }
    }
    return {std::move(layout), ClassificationError::None, 0, false};
}

} // namespace

ClassificationResult classify_parameters(
    const AbiEntry& abi, std::span<const AbiValue> parameters,
    AbiFeatureSet features) {
    return classify_call_arguments(abi, parameters, features);
}

ClassificationResult classify_call_arguments(
    const AbiEntry& abi, std::span<const AbiValue> arguments,
    AbiFeatureSet features) {
    auto classified = classify_signature_values(
        abi, arguments, {}, std::nullopt, features);
    return {std::move(classified.layout.call), classified.error,
            classified.error_value};
}

ClassificationResult classify_variadic_call_arguments(
    const AbiEntry& abi, std::span<const AbiValue> arguments,
    std::size_t fixed_argument_count, AbiFeatureSet features) {
    auto classified = classify_signature_values(
        abi, arguments, {}, fixed_argument_count, features);
    return {std::move(classified.layout.call), classified.error,
            classified.error_value};
}

ReturnAssignment classify_return(const AbiEntry& abi,
                                 const AbiValue& value,
                                 AbiFeatureSet features) {
    const std::array values{value};
    auto classified = classify_signature_values(
        abi, {}, values, std::nullopt, features);
    if (!classified || classified.layout.results.empty()) {
        ReturnAssignment result;
        result.value = value;
        result.mode = value.mode;
        result.error = classified.error == ClassificationError::None
                           ? ClassificationError::InvalidScalarMode
                           : classified.error;
        return result;
    }
    auto result = std::move(classified.layout.results.front());
    result.error = classified.error;
    return result;
}

SignatureClassificationResult classify_signature(
    const AbiEntry& abi, std::span<const AbiValue> arguments,
    std::span<const AbiValue> results, AbiFeatureSet features) {
    return classify_signature_values(
        abi, arguments, results, std::nullopt, features);
}

SignatureClassificationResult classify_variadic_signature(
    const AbiEntry& abi, std::span<const AbiValue> arguments,
    std::span<const AbiValue> results, std::size_t fixed_argument_count,
    AbiFeatureSet features) {
    return classify_signature_values(
        abi, arguments, results, fixed_argument_count, features);
}

std::size_t abi_cursor_count(std::span<const AbiCursorUsage> cursors,
                             std::string_view cursor) {
    const auto found = std::find_if(
        cursors.begin(), cursors.end(), [&](const AbiCursorUsage& value) {
            return value.cursor == cursor;
        });
    return found == cursors.end() ? 0 : found->count;
}

std::size_t variadic_save_bank_offset(const AbiEntry& abi,
                                      std::string_view bank) {
    std::size_t offset{};
    for (const auto& name : abi.variadic_save_banks) {
        const auto* entry = find_bank(abi, name);
        if (!entry) continue;
        if (name == bank) return offset;
        offset += entry->arguments.size() *
                  std::max<unsigned>(1, entry->register_bits / 8U);
    }
    return offset;
}

std::optional<VariadicArgument> classify_variadic_read(
    const AbiEntry& abi, const AbiVariadicState& state,
    const AbiValue& value, AbiFeatureSet features) {
    using K = AbiVariadicStateKind;
    const auto lowered = lower_value(abi, value, RuleUse::VariadicArgument, features);
    // A list contains bank positions, not an argument index or call history.
    if (!lowered || lowered->ignored || lowered->rule->argument_limit ||
        !lowered->rule->requires_unused_banks.empty() ||
        (lowered->indirect && lowered->pieces.size() != 1)) return {};

    VariadicArgument result;
    result.failure = failure_policy(abi, *lowered, true);
    result.cursor_alignment = lowered->cursor_alignment;
    result.indirect = lowered->indirect;
    const auto& transport = stacked_value(value, *lowered);
    const auto bytes = value_bytes(transport, abi);
    const bool low = value.byte_order == ByteOrder::Big &&
        (result.indirect || lowered->rule->stack_low_bytes ||
         value.mode.kind == ScalarKind::Integer || value.mode.kind == ScalarKind::Pointer ||
         value.mode.kind == ScalarKind::Floating);
    const auto slot = std::max(abi.stack_slot_bytes, abi.variadic_stack_slot_bytes);
    result.stack_alignment = std::max<std::size_t>(abi.variadic_stack_slot_bytes,
                                                   stack_value_alignment(abi, transport, *lowered));
    result.partial_alignment = partial_value_alignment(abi, transport, *lowered);
    if (!checked_align(std::max<std::size_t>(bytes, lowered->rule->stack_size),
                       slot, result.stack_size)) return {};
    if (low && bytes < slot) result.stack_offset = slot - bytes;

    // Home slots and stack slots form one array, including a value that
    // straddles the two. A shadow may supply the saved view of a slot.
    if (state.kind == K::CursorAddress) {
        const auto* home = find_bank(abi, abi.variadic_home_bank);
        if (!home || state.cursor != home->cursor || state.base != abi.variadic_home_base ||
            state.stride != static_cast<int>(abi.variadic_home_stride) ||
            abi.variadic_home_stride != slot || state.limit || lowered->force_stack ||
            state.base + static_cast<std::int64_t>(slot * home->arguments.size()) !=
                abi.argument_stack_base) return {};
        for (const auto& piece : lowered->pieces) {
            if (piece.bank->cursor != home->cursor ||
                (piece.bank != home && std::ranges::none_of(abi.variadic_shadows,
                    [&](const AbiVariadicShadow& shadow) {
                        return shadow.unnamed_arguments &&
                            shadow.source_bank == piece.bank->canonical_name &&
                            shadow.target_bank == home->canonical_name;
                    }))) return {};
        }
        result.stack_alignment = result.cursor_alignment * slot;
        const auto advance = lowered->rule->cursor_advance;
        result.stack_size = (advance ? advance : lowered->pieces.size()) * slot;
        return result;
    }
    if (state.kind == K::StackAddress && lowered->force_stack) return result;
    if (state.kind != K::RecordAddress) return {};
    const auto member = [&](const AbiVariadicField& field) -> const AbiVariadicState& {
        return abi.variadic_states[field.state.value];
    };
    for (const auto& field : state.fields)
        if (member(field).kind == K::StackAddress && member(field).type.ends_with('*'))
            result.stack = &field;
    if (!result.stack) return {};
    if (lowered->force_stack) return result;

    for (const auto& piece : lowered->pieces) {
        const auto& bank = *piece.bank;
        const auto positions = bank.arguments.size();
        if (positions == 0) return result.pieces.empty()
            ? std::optional{result} : std::nullopt;
        const auto field = std::ranges::find_if(state.fields, [&](const AbiVariadicField& f) {
            return member(f).kind == K::CursorOffset && member(f).cursor == bank.cursor;
        });
        if (field == state.fields.end() || !member(*field).stride ||
            member(*field).limit.value_or(~0U) < positions) return {};
        const auto kind = builtin_kind(member(*field).type);
        if (!kind || *kind < BuiltinType::I8 || *kind > BuiltinType::Uptr) return {};
        auto cursor = std::ranges::find(result.cursors, &*field, &VariadicCursor::field);
        if (cursor == result.cursors.end()) {
            result.cursors.push_back({&*field, positions, 0});
            cursor = result.cursors.end() - 1;
        }
        if (cursor->capacity != positions) return {};

        // Match a saved view of the bank. Aliased positions (a register
        // pair) may be represented once in the save area.
        const bool home = bank.canonical_name == abi.variadic_home_bank;
        std::int64_t origin = abi.variadic_home_base;
        std::size_t scale = abi.variadic_home_stride, group = 1;
        if (!home) {
            scale = 0;
            for (const auto& name : abi.variadic_save_banks) {
                const auto* saved = find_bank(abi, name);
                if (!saved || saved->cursor != bank.cursor || saved->arguments.empty() ||
                    positions % saved->arguments.size()) continue;
                const auto step = positions / saved->arguments.size();
                // A rule may use only the first position of each register.
                const auto taken = lowered->cursor_alignment == step ? step : 1;
                bool same = true;
                for (std::size_t i = 0; i < positions; i += taken)
                    same &= bank.arguments[i] == saved->arguments[i / step];
                if (!same) continue;
                scale = saved->register_bits / (8U * step);
                group = taken;
                origin = static_cast<std::int64_t>(variadic_save_bank_offset(abi, name));
                break;
            }
        }
        if (!scale) return {};
        // An ABI may expose one common save base, or the top of each
        // bank separately. C need not keep distinct areas adjacent.
        const AbiVariadicField* area{};
        for (const auto& f : state.fields) {
            const auto& anchor = member(f);
            if (anchor.kind != (home ? K::CursorAddress : K::RegisterSaveAddress) ||
                !anchor.cursor.empty() || !anchor.type.ends_with('*')) continue;
            if (!area || anchor.base == origin) area = &f;
            if (anchor.base == origin + static_cast<std::int64_t>(scale * positions)) {
                area = &f;
                break;
            }
        }
        // A list can instead carry the current address alongside its
        // position. Its stride must describe the actual saved slots.
        if (!area) {
            for (const auto& f : state.fields) {
                const auto& anchor = member(f);
                if (anchor.kind == (home ? K::CursorAddress : K::RegisterSaveAddress) &&
                    anchor.cursor == bank.cursor && anchor.type.ends_with('*') &&
                    anchor.stride == static_cast<std::int64_t>(scale) &&
                    anchor.limit.value_or(~0U) >= positions) {
                    area = &f;
                    break;
                }
            }
        }
        if (!area) return {};
        const auto offset = origin - member(*area).base +
            static_cast<std::int64_t>(cursor->advance++ * scale);
        const auto size = (piece.value_bits + 7U) / 8U;
        // A merged aggregate starts at the first byte of its carrier.
        // The carrier itself can occupy just the low word of a saved FPR.
        const auto carrier = (piece.carrier_bits + 7U) / 8U;
        const auto space = scale * group;
        const auto occupied = low ? size : group > 1 || !lowered->rule->merge_banks.empty()
            ? carrier : scale;
        const auto pad = value.byte_order == ByteOrder::Big && occupied < space
            ? space - occupied : 0;
        result.pieces.push_back({static_cast<std::size_t>(cursor - result.cursors.begin()),
            area, offset + static_cast<std::int64_t>(pad), scale,
            piece.value_bit_offset / 8U, size,
            piece.kind == ScalarKind::Floating && piece.value_bits == 32 &&
                bank.register_class == "floating" && scale == 8});
    }
    for (auto& cursor : result.cursors) {
        if (lowered->rule->cursor_advance) {
            if (cursor.advance > lowered->rule->cursor_advance) return {};
            cursor.advance = lowered->rule->cursor_advance;
        }
    }
    return result;
}

std::size_t variadic_save_area_size(const AbiEntry& abi) {
    return variadic_save_bank_offset(abi, {});
}

VariadicStateValue variadic_state_value(
    const AbiVariadicState& state,
    std::span<const AbiCursorUsage> named_cursors,
    std::size_t variadic_stack_offset) {
    auto count = abi_cursor_count(named_cursors, state.cursor);
    if (state.limit) count = std::min<std::size_t>(count, *state.limit);
    const auto displacement =
        static_cast<std::int64_t>(state.base) +
        static_cast<std::int64_t>(count) * state.stride;
    switch (state.kind) {
    case AbiVariadicStateKind::CursorOffset:
        return {VariadicStateBase::None, displacement};
    case AbiVariadicStateKind::CursorAddress:
        return {VariadicStateBase::IncomingArguments, displacement};
    case AbiVariadicStateKind::RegisterSaveAddress:
        return {VariadicStateBase::SaveArea, displacement};
    case AbiVariadicStateKind::RecordAddress:
        // MIR builds a record from its fields; no target resolves one.
        return {};
    case AbiVariadicStateKind::StackAddress:
        break;
    }
    const auto alignment = static_cast<std::size_t>(state.alignment);
    return {VariadicStateBase::IncomingArguments,
            static_cast<std::int64_t>(
                (variadic_stack_offset + alignment - 1U) & ~(alignment - 1U)) +
                state.base};
}

unsigned preserved_integer_bits(const AbiEntry& abi, unsigned register_bits) {
    for (const auto& bank : abi.banks) {
        if (bank.register_class == "integer") {
            register_bits = std::min(register_bits, bank.register_bits);
        }
    }
    return register_bits;
}

unsigned transport_instructions(const AbiEntry& abi, const SignatureLayout& layout) {
    const auto integer_register = [&](std::string_view name) {
        for (const auto& bank : abi.banks) {
            if (std::find(bank.arguments.begin(), bank.arguments.end(), name) !=
                    bank.arguments.end() ||
                std::find(bank.results.begin(), bank.results.end(), name) != bank.results.end())
                return bank.register_class == "integer";
        }
        return true;
    };
    const auto pieces = [&](const AbiValue& value, const std::vector<ValuePiece>& placed) {
        const bool floating = value.mode.kind == ScalarKind::Floating;
        const bool integer = value.mode.kind == ScalarKind::Integer ||
                             value.mode.kind == ScalarKind::Pointer ||
                             value.mode.kind == ScalarKind::Pair;
        unsigned count = 0;
        for (const auto& piece : placed) {
            const bool stack = piece.location.kind == LocationKind::Stack;
            const bool general = !stack && integer_register(piece.location.reg);
            count += stack || (floating && general) || (integer && !general) ? 2U : 1U;
        }
        return count;
    };
    unsigned total = 0;
    for (const auto& argument : layout.call.arguments)
        total += pieces(argument.value, argument.pieces);
    for (const auto& result : layout.results)
        total += pieces(result.value, result.pieces) + (result.indirect ? 1U : 0U);
    return total;
}

} // namespace cross
