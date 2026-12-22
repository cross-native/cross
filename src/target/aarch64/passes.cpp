// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/passes.hpp"

#include "backend/native/flag_reuse.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_pass.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/variable_locations.hpp"
#include "common/control_flow.hpp"
#include "common/options.hpp"
#include "target/subtarget.hpp"
#include "target/aarch64/final_words.hpp"
#include "target/aarch64/jump_tables.hpp"
#include "target/aarch64/machine.hpp"
#include "target/aarch64/schedule.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <iterator>
#include <limits>
#include <list>
#include <numeric>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace cross::aarch64 {
namespace {

using machine::Instruction;
using machine::Register;

enum class Pass : std::uint16_t {
    FormJumpTables,
    PropagateCopies,
    EliminateRedundantExtensions,
    EliminateRedundantExpressions,
    EliminateRedundantLoads,
    ReuseComparisonFlags,
    EliminateDeadDefinitions,
    HoistLoopConstants,
    CopyRotatingPhis,
    RebaseUpdates,
    ClusterAccesses,
    FormCopiedConstants,
    FoldExtendedRegisters,
    ShortenCallArguments,
    ScheduleValues,
};

bool virtual_register(const Register& value) {
    return value.kind == machine::RegisterKind::Virtual;
}

// A register-to-register copy without memory or other effects.
bool plain_copy(const Instruction& instruction) {
    return instruction.kind == machine::InstructionKind::Copy && instruction.defs.size() == 1 &&
           instruction.uses.size() == 1 && instruction.operands.empty() && !instruction.may_load &&
           !instruction.may_store && !instruction.has_side_effects;
}

// These scalar instructions encode both source registers at the result width.
bool reads_word_operands(const Instruction& instruction) {
    if (instruction.defs.size() != 1 || instruction.defs[0].mode.bits > 32) return false;
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::Add: case Opcode::AddImmediate: case Opcode::Sub: case Opcode::SubImmediate:
    case Opcode::And: case Opcode::AndImmediate: case Opcode::Orr: case Opcode::OrrImmediate:
    case Opcode::Eor: case Opcode::EorImmediate: case Opcode::Orn: case Opcode::Eon: case Opcode::Bic:
    case Opcode::Mul: case Opcode::Madd: case Opcode::Msub: case Opcode::Neg:
        return true;
    default: return false;
    }
}

// Uses of a copy's result read its source instead when both are virtual
// registers of one class, each defined once, and of one width or both of
// at most 32 bits: a w register is what such readers see, and a narrow
// reader ignores the bits above its width, while a wider one reads what an
// extension that became the copy left there. A PHI's inputs keep its width,
// and a copy that something still reads stays.
bool propagate_copies(machine::Function& function) {
    std::vector<unsigned> definitions(function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& def : instruction.defs) {
                if (virtual_register(def)) ++definitions[def.id];
            }
        }
    }
    std::unordered_map<std::uint32_t, Register> replacements;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            // A PHI that receives the same virtual register on every edge
            // gives that value a second name, just as a copy does.
            if (instruction.opcode == Opcode::Phi) {
                if (instruction.uses.empty() || !std::ranges::all_of(instruction.uses,
                    [&](Register use) { return use == instruction.uses.front(); })) continue;
            } else if (!plain_copy(instruction)) continue;
            const auto to = instruction.defs.front();
            const auto from = instruction.uses.front();
            if (!virtual_register(to) || !virtual_register(from) || definitions[to.id] != 1 ||
                definitions[from.id] != 1 ||
                function.virtual_register_classes[to.id] != function.virtual_register_classes[from.id]) {
                continue;
            }
            const bool words = function.virtual_register_classes[to.id] == machine::VirtualRegisterClass::Integer &&
                               to.mode.bits <= 32 && from.mode.bits <= 32;
            if (to.mode == from.mode || words) replacements.emplace(to.id, from);
        }
    }
    if (replacements.empty()) return false;
    const auto resolve = [&](Register value, bool same_width) {
        for (std::size_t step = 0; virtual_register(value) && step <= replacements.size(); ++step) {
            const auto found = replacements.find(value.id);
            if (found == replacements.end() || (same_width && found->second.mode != value.mode)) break;
            value = found->second;
        }
        return value;
    };
    std::vector<bool> read(function.virtual_registers.size());
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            const bool phi = instruction.opcode == Opcode::Phi;
            for (auto& use : instruction.uses) {
                const auto resolved = resolve(use, phi);
                changed = changed || resolved != use;
                use = resolved;
            }
            for (auto& live : instruction.live_across_call) live = resolve(live, false);
            for (auto& operand : instruction.operands) {
                if (auto* reg = std::get_if<machine::RegisterOperand>(&operand)) {
                    reg->value = resolve(reg->value, phi);
                }
            }
            for (const auto* registers : {&instruction.uses, &instruction.live_across_call}) {
                for (const auto& use : *registers) {
                    if (virtual_register(use)) read[use.id] = true;
                }
            }
        }
    }
    for (auto& block : function.blocks) {
        changed = std::erase_if(block.instructions, [&](const Instruction& instruction) {
            if (instruction.opcode != Opcode::Phi && !plain_copy(instruction)) return false;
            const auto to = instruction.defs.front();
            return virtual_register(to) && replacements.contains(to.id) && !read[to.id];
        }) != 0 || changed;
    }
    // A variable held in a copy is in its source, which has its width.
    for (auto& state : function.debug_states) {
        for (auto& value : state) {
            if (value.value) value.value = resolve(*value.value, true);
        }
    }
    return changed;
}

// Operations and copies whose virtual results nothing reads.
bool eliminate_dead_definitions(machine::Function& function) {
    bool any = false;
    for (bool changed = true; changed;) {
        changed = false;
        std::vector<unsigned> uses(function.virtual_registers.size());
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                for (const auto* registers : {&instruction.uses, &instruction.live_across_call}) {
                    for (const auto& use : *registers) {
                        if (virtual_register(use)) ++uses[use.id];
                    }
                }
            }
        }
        for (auto& block : function.blocks) {
            const auto before = block.instructions.size();
            std::erase_if(block.instructions, [&](const Instruction& instruction) {
                const bool removable =
                    (instruction.kind == machine::InstructionKind::Target || plain_copy(instruction)) &&
                    !instruction.may_load && !instruction.may_store && !instruction.has_side_effects &&
                    !instruction.patch && !instruction.defs.empty();
                return removable &&
                       std::all_of(instruction.defs.begin(), instruction.defs.end(), [&](const Register& def) {
                           return virtual_register(def) && uses[def.id] == 0;
                       });
            });
            changed = changed || block.instructions.size() != before;
        }
        any = any || changed;
    }
    return any;
}

// What a virtual register's 64 bits are known to hold: zeros from bit
// `zero` up, and for `sign` up to 32, copies of bit sign - 1 up to bit 31
// with zeros above; 64 knows nothing. A write of a w register clears bits
// 32-63. A register narrower than 32 bits that returns from its spill home
// is zero-extended from its width, so only its zeros are known.
struct KnownBits {
    unsigned zero{64};
    unsigned sign{64};
};

constexpr unsigned bit_width(std::uint64_t value) {
    return static_cast<unsigned>(std::bit_width(value));
}

// The bits that `instruction` leaves in its result, from what its operands
// hold.
KnownBits known_result(const Instruction& instruction, const std::vector<KnownBits>& known) {
    const auto source = [&](std::size_t index) -> KnownBits {
        if (index >= instruction.uses.size() || !virtual_register(instruction.uses[index])) return {};
        return known[instruction.uses[index].id];
    };
    const auto immediate = [&](std::size_t index) {
        return std::get<machine::ImmediateOperand>(instruction.operands[index]).value;
    };
    // A nonnegative value of fewer than 32 bits is its own sign extension.
    const auto unsigned_value = [](unsigned zero) { return KnownBits{zero, zero < 32U ? zero + 1U : 64U}; };
    const bool word = instruction.defs.front().mode.bits <= 32;
    if (instruction.kind == machine::InstructionKind::Copy) {
        return plain_copy(instruction) ? source(0) : KnownBits{};
    }
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::Csel: {
        const auto upper_bound_bits = [&](std::size_t index) {
            const auto reg = std::get<machine::RegisterOperand>(instruction.operands[index]).value;
            if (virtual_register(reg)) return known[reg.id].zero;
            return reg.id == zero_register ? 0U : 64U;
        };
        return unsigned_value(std::min(word ? 32U : 64U,
            std::max(upper_bound_bits(0), upper_bound_bits(1))));
    }
    case Opcode::Phi: {
        KnownBits result{0, 1};
        for (std::size_t index = 0; index < instruction.uses.size(); ++index) {
            const auto incoming = source(index);
            result.zero = std::max(result.zero, incoming.zero);
            result.sign = std::max(result.sign, incoming.sign);
        }
        return result;
    }
    case Opcode::MovImmediate: {
        const auto value = immediate(0);
        if (!word) return {bit_width(value), 64};
        const auto low = value & 0xffffffffU;
        // The fewest bits whose sign extension to 32 bits gives the value.
        const auto extended = [&](unsigned bits) {
            const auto sign = std::uint64_t{1} << (bits - 1U);
            return (((low & ((sign << 1U) - 1U)) ^ sign) - sign) & 0xffffffffU;
        };
        unsigned sign = 1;
        while (sign < 32 && extended(sign) != low) ++sign;
        return {bit_width(low), sign};
    }
    case Opcode::LoadU8:
    case Opcode::Uxtb: return unsigned_value(8);
    case Opcode::LoadU16:
    case Opcode::Uxth: return unsigned_value(16);
    case Opcode::Uxtw: return {32, 64};
    // Each halfword keeps its place, so the upper ones stay zero.
    case Opcode::Rev16:
        if (source(0).zero <= 16) return unsigned_value(16);
        return word ? KnownBits{32, 64} : KnownBits{};
    case Opcode::Cset: return unsigned_value(1);
    case Opcode::Clz: return unsigned_value(7);
    case Opcode::Ubfx: return unsigned_value(static_cast<unsigned>(immediate(2)));
    case Opcode::Ubfiz:
        return unsigned_value(static_cast<unsigned>(immediate(1)) +
                              std::min(source(0).zero, static_cast<unsigned>(immediate(2))));
    // umov zero-extends its lane.
    case Opcode::VectorExtract: return unsigned_value(static_cast<unsigned>(immediate(2)));
    case Opcode::LoadS8:
    case Opcode::Sxtb: return word ? KnownBits{32, 8} : KnownBits{};
    case Opcode::LoadS16:
    case Opcode::Sxth: return word ? KnownBits{32, 16} : KnownBits{};
    case Opcode::Csetm: return word ? KnownBits{32, 1} : KnownBits{};
    case Opcode::AndImmediate: {
        const auto mask = immediate(1) & (word ? 0xffffffffU : ~std::uint64_t{0});
        return unsigned_value(std::min(bit_width(mask), source(0).zero));
    }
    case Opcode::Orr:
    case Opcode::Eor:
        if (instruction.operands.size() == 2) {
            return unsigned_value(std::min(word ? 32U : 64U,
                std::max(source(0).zero, source(1).zero)));
        }
        return word ? KnownBits{32, 64} : KnownBits{};
    case Opcode::Mul:
        return unsigned_value(std::min(word ? 32U : 64U, source(0).zero + source(1).zero));
    case Opcode::AddImmediate:
        return unsigned_value(std::min(word ? 32U : 64U,
            1U + std::max(source(0).zero, bit_width(immediate(1)))));
    case Opcode::LslImmediate:
        return unsigned_value(std::min(word ? 32U : 64U,
            source(0).zero + static_cast<unsigned>(immediate(1))));
    case Opcode::LsrImmediate: {
        const auto amount = static_cast<unsigned>(immediate(1));
        const auto zero = std::min(source(0).zero, word ? 32U : 64U);
        return unsigned_value(zero > amount ? zero - amount : 0U);
    }
    default: return word ? KnownBits{32, 64} : KnownBits{};
    }
}

// Find a multiplier whose high product equals floor(x / divisor) for
// every x in [0, limit]. For m >= ceil(2^64 / divisor), the quotient
// cannot be too small. The upper bound keeps x * (m * divisor - 2^64)
// below 2^64, so even a remainder of divisor - 1 cannot round up.
std::optional<std::uint64_t> word_reciprocal(std::uint32_t divisor, unsigned precision,
                                             bool pack_divisor = false) {
    constexpr auto max = std::numeric_limits<std::uint64_t>::max();
    const auto exact = max / divisor + 1;
    const auto error = divisor - 1 - max % divisor;
    const auto limit = (std::uint64_t{1} << precision) - 1;
    const auto last = exact + (max / limit - error) / divisor;
    std::optional<std::uint64_t> best;
    const auto consider = [&](std::uint64_t multiplier) {
        if (pack_divisor) {
            constexpr auto word = std::uint64_t{1} << 32;
            multiplier = (multiplier & ~(word - 1)) | divisor;
            if (multiplier < exact) multiplier += word;
        }
        if (multiplier <= last &&
            (!best || constant_instructions(multiplier, 64) < constant_instructions(*best, 64))) {
            best = multiplier;
        }
    };
    consider(exact);
    for (const unsigned bits : {48U, 32U, 16U}) {
        const auto low = (std::uint64_t{1} << bits) - 1;
        consider((exact + low) & ~low);
    }
    return best;
}

// A known word fits the exact reciprocal interval with one UMULH. Keep
// the same number of operations in the quotient and in its MSUB users.
bool reduce_constant_divides(machine::Function& function, const Subtarget& subtarget,
                             std::vector<KnownBits>& known) {
    struct Constant {
        std::optional<std::uint64_t> value;
        unsigned definitions{};
        unsigned reads{};
    };
    // MIR may already have replaced the division with a high word.
    const bool has_divide = std::ranges::any_of(function.blocks, [](const machine::Block& block) {
        return std::ranges::any_of(block.instructions, [](const Instruction& i) {
            return i.opcode == Opcode::Udiv || i.opcode == Opcode::Umull;
        });
    });
    if (!has_divide) return false;
    const auto word = find_instruction_cost(subtarget.target(), "udiv/w");
    const auto xword = find_instruction_cost(subtarget.target(), "udiv/x");
    const auto high_multiply = find_instruction_cost(subtarget.target(), "umulh");
    if (!word || !xword || !high_multiply || !subtarget.has_instruction(*high_multiply)) {
        return false;
    }
    const auto multiply = subtarget.instruction_cost(*high_multiply);
    std::vector<Constant> constants(known.size());
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::MovImmediate && !instruction.patch &&
                instruction.defs.size() == 1 && virtual_register(instruction.defs.front())) {
                const auto id = instruction.defs.front().id;
                constants[id].value = std::get<machine::ImmediateOperand>(instruction.operands[0]).value;
            }
            for (const auto def : instruction.defs) {
                if (virtual_register(def)) ++constants[def.id].definitions;
            }
            for (const auto use : instruction.uses) {
                if (virtual_register(use)) ++constants[use.id].reads;
            }
        }
    }

    // A word remainder x - ((x*m) >> k)*d can share a packed multiplier.
    // The long product may have come from arbitrary arithmetic. Require
    // 0 <= (m*d - 2^k) * limit < 2^k, as for word_reciprocal above.
    const auto pack = [&](Instruction& product, Instruction& shift, const Instruction& low,
                          Instruction& rem) {
        if (shift.opcode != Opcode::LsrImmediate || !plain_copy(low) || rem.opcode != Opcode::Msub ||
            product.patch || shift.patch || low.patch || rem.patch ||
            product.uses.size() != 2 || shift.uses.size() != 1 || rem.uses.size() != 3 ||
            low.defs[0].mode.bits != 32 || rem.defs.front().mode.bits != 32 ||
            !std::ranges::all_of(product.uses, virtual_register) || !virtual_register(rem.uses[1]) ||
            shift.uses[0] != product.defs[0] || low.uses[0] != shift.defs[0] ||
            rem.uses[0] != low.defs[0] || rem.uses[2] != product.uses[0]) return false;
        const auto x = product.uses[0], literal = product.defs[0];
        const auto precision = known[x.id].zero;
        const auto amount = std::get<machine::ImmediateOperand>(shift.operands[1]).value;
        if (precision == 0 || precision > 32 || amount < 32 || amount >= 64 ||
            !virtual_register(literal) || constants[literal.id].definitions != 1 ||
            constants[literal.id].reads != 1) return false;
        const auto& m = constants[product.uses[1].id];
        const auto& d = constants[rem.uses[1].id];
        if (m.definitions != 1 || d.definitions != 1 || m.reads != 1 || d.reads != 1 ||
            !m.value || !d.value || *m.value > 0xffffffffU || *d.value < 2 ||
            bit_width(*d.value) > precision) return false;
        const auto scale = std::uint64_t{1} << amount;
        const auto limit = (std::uint64_t{1} << precision) - 1;
        const auto scaled = *m.value * *d.value;
        if (scaled < scale || scaled - scale > (scale - 1) / limit) return false;
        const auto packed = word_reciprocal(static_cast<std::uint32_t>(*d.value), precision, true);
        if (!packed) return false;
        // As for UDIV below, budget another formation for the extra live
        // multiplier. On a tie prefer the version without a shift.
        const auto setup = constant_instructions(*m.value, 32);
        const auto separate = setup + constant_instructions(*d.value, 32);
        const auto combined = constant_instructions(*packed, 64);
        const auto word_cost = subtarget.integer_operation_cost(CostedIntegerOperation::MultiplyHigh,
                                                                 {32, false});
        if (!word_cost || combined > separate ||
            std::max(multiply.latency, multiply.issue) + combined > *word_cost + separate + setup)
            return false;
        product.opcode = machine_opcode(Opcode::MovImmediate);
        product.uses.clear();
        product.operands = {machine::ImmediateOperand{*packed, 0, machine::i64, false}};
        shift.opcode = machine_opcode(Opcode::Umulh);
        shift.uses = {x, literal};
        shift.operands = {machine::RegisterOperand{x}, machine::RegisterOperand{literal}};
        rem.uses[1] = literal;
        rem.operands[1] = machine::RegisterOperand{literal};
        // The remainder is below d. A following extension can use this bound.
        if (virtual_register(rem.defs[0]) && constants[rem.defs[0].id].definitions == 1) {
            const auto bits = bit_width(*d.value - 1);
            known[rem.defs[0].id] = {bits, bits < 32 ? bits + 1 : 64U};
        }
        return true;
    };

    const auto new_multiplier = [&] {
        const machine::VirtualRegisterId id{static_cast<std::uint32_t>(function.virtual_registers.size())};
        function.virtual_registers.push_back(machine::i64);
        function.virtual_register_classes.push_back(machine::VirtualRegisterClass::Integer);
        function.virtual_register_assignments.push_back(std::nullopt);
        function.rematerialized_immediates.push_back(std::nullopt);
        return Register::virtual_register(id, machine::i64);
    };
    bool changed = false;
    for (auto& block : function.blocks) {
        auto& instructions = block.instructions;
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            auto& divide = instructions[index];
            if (divide.opcode == Opcode::Umull && index + 3 < instructions.size() &&
                pack(divide, instructions[index + 1], instructions[index + 2], instructions[index + 3])) {
                changed = true;
                continue;
            }
            if (divide.opcode != Opcode::Udiv || divide.patch || divide.defs.size() != 1 ||
                divide.uses.size() != 2 || !std::ranges::all_of(divide.uses, virtual_register)) continue;
            const auto dividend = divide.uses[0];
            const auto rhs = divide.uses[1];
            const auto destination = divide.defs[0];
            const bool wide = destination.mode.bits > 32;
            const auto cost = subtarget.instruction_cost(wide ? *xword : *word);
            if (!cost.latency || !cost.available) continue;
            const auto precision = known[dividend.id].zero;
            const auto& constant = constants[rhs.id];
            if (constant.definitions != 1 || !constant.value ||
                *constant.value < 2 || *constant.value > 0xffffffffU ||
                precision > 32 || precision < bit_width(*constant.value)) continue;
            const auto divisor = static_cast<std::uint32_t>(*constant.value);
            auto magic = *word_reciprocal(divisor, precision);
            const auto divisor_setup = constant_instructions(divisor, wide ? 64U : 32U);
            const auto setup = constant_instructions(magic, 64);
            auto remainder = instructions.end();
            if (constant.reads == 2) {
                // The W-form multiply-subtract ignores the upper half of
                // the divisor register. Use that half for reciprocal bits
                // when the low word can be fixed without losing exactness.
                remainder = std::find_if(instructions.begin() + static_cast<std::ptrdiff_t>(index + 1),
                    instructions.end(), [&](const Instruction& use) {
                        return use.opcode == Opcode::Msub && !use.patch && use.defs.size() == 1 &&
                               use.defs.front().mode.bits <= 32 && use.uses.size() == 3 &&
                               use.uses[0] == destination && use.uses[1] == rhs &&
                               use.uses[2] == dividend;
                    });
                if (remainder != instructions.end()) {
                    const auto packed = word_reciprocal(divisor, precision, true);
                    if (packed && constant_instructions(*packed, 64) <= setup + divisor_setup) {
                        magic = *packed;
                    } else {
                        remainder = instructions.end();
                    }
                }
            }
            const bool extra_register = constant.reads > 1 && remainder == instructions.end();
            const auto old_setup = extra_register ? 0U : divisor_setup;
            // The midpoint is the tuning estimate for an unrestricted
            // input. Credit early termination below half the divider's width
            // when the dividend has that many significant bits at most.
            const auto width = wide ? 64U : 32U;
            const auto estimate = [&](unsigned upper, std::optional<unsigned> lower) {
                if (!lower) return upper;
                return *lower + (upper - *lower) * std::min(precision, width / 2U) / width;
            };
            const auto latency = estimate(cost.latency, cost.minimum_latency);
            const auto occupancy = estimate(cost.issue, cost.minimum_issue);
            // Budget one extra formation if the new constant needs a
            // register while the original divisor is also live.
            const auto register_cost = extra_register ? setup : 0U;
            if (std::max(multiply.latency, multiply.issue) + constant_instructions(magic, 64) +
                register_cost >= std::max(latency, occupancy) + old_setup) continue;

            const auto multiplier = new_multiplier();
            if (remainder != instructions.end()) {
                remainder->uses[1] = multiplier;
                remainder->operands[1] = machine::RegisterOperand{multiplier};
            }
            Instruction formation;
            formation.location = divide.location;
            formation.inline_site = divide.inline_site;
            formation.opcode = machine_opcode(Opcode::MovImmediate);
            formation.defs = {multiplier};
            formation.operands = {machine::ImmediateOperand{magic, 0, machine::i64, false}};
            divide.opcode = machine_opcode(Opcode::Umulh);
            divide.uses = {dividend, multiplier};
            divide.operands = {machine::RegisterOperand{dividend}, machine::RegisterOperand{multiplier}};
            instructions.insert(instructions.begin() + static_cast<std::ptrdiff_t>(index), std::move(formation));
            ++index;
            changed = true;
        }
    }
    return changed;
}

// Extensions and masks of values that already hold their result become
// copies (-fmachine-combine): a load's zero or sign extension, a loop
// index that w registers compute, and a masked field.
bool eliminate_redundant_extensions(machine::Function& function, const ResultWidth& callee_width,
                                    unsigned& result_width, const Subtarget* division_tune) {
    std::vector<KnownBits> known(function.virtual_registers.size());
    const auto integer = [&](const Register& value) {
        return virtual_register(value) &&
               function.virtual_register_classes[value.id] == machine::VirtualRegisterClass::Integer;
    };
    const auto computed = [&](const Instruction& instruction) {
        return instruction.defs.size() == 1 && integer(instruction.defs.front()) &&
               (instruction.kind == machine::InstructionKind::Target ||
                instruction.kind == machine::InstructionKind::Copy);
    };
    // A narrow ABI result need not clear its high bits. Only import the
    // stronger fact from the immediately preceding, resolved private call.
    std::unordered_map<unsigned, unsigned> captures;
    for (const auto& block : function.blocks) {
        for (std::size_t k = 1; k < block.instructions.size(); ++k) {
            const auto& call = block.instructions[k - 1];
            const auto& capture = block.instructions[k];
            if (call.kind != machine::InstructionKind::Call || !call.direct_callee ||
                call.defs.size() != 1 || !plain_copy(capture) || !integer(capture.defs.front()) ||
                capture.uses.front() != call.defs.front() || call.defs.front() != gpr(0, call.defs.front().mode.bits))
                continue;
            const auto width = callee_width(*call.direct_callee);
            if (width <= 16 && width <= capture.defs.front().mode.bits)
                captures.emplace(capture.defs.front().id, width);
        }
    }
    // The values it computes start knowing everything and only lose what
    // their inputs lack, so a cycle of PHIs settles.
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (computed(instruction)) known[instruction.defs.front().id] = {0, 1};
        }
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (!computed(instruction)) continue;
                auto result = known_result(instruction, known);
                if (const auto it = captures.find(instruction.defs.front().id); it != captures.end())
                    result = {it->second, it->second + 1U};
                if (instruction.defs.front().mode.bits < 32) {
                    result.sign = result.zero < instruction.defs.front().mode.bits ? result.zero + 1U : 64U;
                }
                auto& current = known[instruction.defs.front().id];
                if (result.zero != current.zero || result.sign != current.sign) {
                    current = result;
                    changed = true;
                }
            }
        }
    }
    // Publish only single-register narrow returns whose actual producer
    // clears the upper bits on every return. A tail transfer can have a
    // different producer, and a fixed ABI input can contain arbitrary bits.
    unsigned widest = 0;
    bool returns = false;
    for (const auto& block : function.blocks) {
        for (std::size_t k = 0; k < block.instructions.size(); ++k) {
            const auto& ret = block.instructions[k];
            if (ret.must_tail || ret.tail_transfer) widest = 64;
            if (ret.kind != machine::InstructionKind::Return) continue;
            returns = true;
            if (!k || ret.uses.size() != 1 || ret.uses[0].mode.bits > 16 ||
                ret.uses[0] != gpr(0, ret.uses[0].mode.bits)) { widest = 64; continue; }
            const auto& copy = block.instructions[k - 1];
            if (!plain_copy(copy) || copy.defs.front() != ret.uses[0] || !integer(copy.uses[0])) {
                widest = 64;
                continue;
            }
            widest = std::max(widest, known[copy.uses[0].id].zero);
        }
    }
    result_width = returns && widest <= 16 ? widest : 64;
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.kind == machine::InstructionKind::Target && instruction.opcode == Opcode::Sdiv &&
                instruction.defs.size() == 1 && instruction.uses.size() == 2 &&
                std::ranges::all_of(instruction.uses, [&](Register r) {
                    return integer(r) && known[r.id].zero < (instruction.defs.front().mode.bits <= 32 ? 32U : 64U);
                })) {
                instruction.opcode = machine_opcode(Opcode::Udiv);
                changed = true;
            }
        }
    }
    if (division_tune) changed |= reduce_constant_divides(function, *division_tune, known);
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Target || instruction.defs.size() != 1 ||
                instruction.uses.size() != 1 || !integer(instruction.uses.front()) ||
                !integer(instruction.defs.front())) {
                continue;
            }
            const auto from = known[instruction.uses.front().id];
            const bool word = instruction.defs.front().mode.bits <= 32;
            if (instruction.opcode == Opcode::Ubfiz &&
                from.zero <= std::get<machine::ImmediateOperand>(instruction.operands[2]).value) {
                instruction.opcode = machine_opcode(Opcode::LslImmediate);
                instruction.operands.pop_back();
                changed = true;
                continue;
            }
            bool redundant = false;
            switch (decode_opcode(instruction.opcode)) {
            case Opcode::Uxtb: redundant = from.zero <= 8; break;
            case Opcode::Uxth: redundant = from.zero <= 16; break;
            case Opcode::Uxtw: redundant = from.zero <= 32; break;
            case Opcode::Sxtb: redundant = from.zero <= 7 || (word && from.sign <= 8); break;
            case Opcode::Sxth: redundant = from.zero <= 15 || (word && from.sign <= 16); break;
            case Opcode::Sxtw: redundant = from.zero <= 31; break;
            case Opcode::AndImmediate: {
                const auto mask = std::get<machine::ImmediateOperand>(instruction.operands[1]).value &
                                  (word ? 0xffffffffU : ~std::uint64_t{0});
                redundant = (mask & (mask + 1U)) == 0 && from.zero <= bit_width(mask);
                break;
            }
            default: break;
            }
            if (!redundant) continue;
            Instruction copy;
            copy.kind = machine::InstructionKind::Copy;
            copy.location = instruction.location;
            copy.inline_site = instruction.inline_site;
            copy.defs = instruction.defs;
            copy.uses = instruction.uses;
            instruction = std::move(copy);
            changed = true;
        }
    }
    // An immediate mask can itself discard the extended bits. Rewrite the
    // use after simplifying redundant masks, so the two proofs cannot
    // remove both an extension and the mask that made it unnecessary.
    std::vector<std::optional<std::pair<Register, unsigned>>> extensions(known.size());
    for (const auto& block : function.blocks) for (const auto& i : block.instructions) {
        if (i.opcode != Opcode::Uxth && i.opcode != Opcode::Uxtb &&
            i.opcode != Opcode::Sxth && i.opcode != Opcode::Sxtb) continue;
        if (i.defs.size() == 1 && integer(i.defs[0]) && i.uses.size() == 1 && integer(i.uses[0]))
            extensions[i.defs[0].id] = {i.uses[0], i.opcode == Opcode::Uxth || i.opcode == Opcode::Sxth ? 16U : 8U};
    }
    for (auto& block : function.blocks) for (auto& i : block.instructions) {
        if (i.opcode != Opcode::AndImmediate || i.uses.size() != 1 || !integer(i.uses[0])) continue;
        const auto& e = extensions[i.uses[0].id];
        if (e && bit_width(std::get<machine::ImmediateOperand>(i.operands[1]).value) <= e->second) {
            i.uses[0] = e->first;
            i.operands[0] = machine::RegisterOperand{e->first};
            changed = true;
        }
    }
    return changed;
}

// Bits above the widest observed low field need not be extended. Carry
// the demand backwards through modular arithmetic and PHIs to a fixed
// point. Unmodelled instructions and physical outputs observe the full word.
bool discard_unused_extensions(machine::Function& function, bool& narrowed_extract) {
    const auto width = [](Opcode op) {
        switch (op) {
        case Opcode::Uxtb: case Opcode::Sxtb: return 8U;
        case Opcode::Uxth: case Opcode::Sxth: return 16U;
        default: return 0U;
        }
    };
    std::vector<unsigned> demand(function.virtual_registers.size());
    // Meet across every definition, including edge copies after PHIs.
    constexpr unsigned unseen = 65;
    std::vector<unsigned> low_zeros(demand.size(), unseen);
    bool any = false;
    for (const auto& block : function.blocks) for (const auto& i : block.instructions) {
        unsigned zeros = 0;
        if (i.opcode == Opcode::MovImmediate)
            zeros = static_cast<unsigned>(std::countr_zero(std::get<machine::ImmediateOperand>(i.operands[0]).value));
        for (auto r : i.defs) {
            if (virtual_register(r)) low_zeros[r.id] = std::min(low_zeros[r.id], zeros);
        }
        any |= width(decode_opcode(i.opcode)) != 0 || i.opcode == Opcode::VectorExtract || zeros != 0;
    }
    if (!any) return false;

    bool changed;
    do {
        changed = false;
        const auto require = [&](Register r, unsigned bits) {
            if (virtual_register(r) && demand[r.id] < bits) {
                demand[r.id] = bits;
                changed = true;
            }
        };
        for (const auto& block : function.blocks) for (auto it = block.instructions.rbegin();
             it != block.instructions.rend(); ++it) {
            const auto& i = *it;
            const auto op = decode_opcode(i.opcode);
            const auto result = i.defs.size() == 1 && virtual_register(i.defs[0]) ? demand[i.defs[0].id] : 64U;
            const auto imm = [&](unsigned k) { return std::get<machine::ImmediateOperand>(i.operands[k]).value; };
            for (auto r : i.live_across_call) require(r, 64);
            for (std::size_t k = 0; k < i.uses.size(); ++k) {
                unsigned bits = 64;
                if (const auto field = width(op)) bits = std::min(result, field);
                else if (plain_copy(i) || op == Opcode::Phi) bits = result;
                else switch (op) {
                case Opcode::AddImmediate: case Opcode::SubImmediate: case Opcode::Mul:
                case Opcode::Csel: case Opcode::Csneg: case Opcode::Csinv: case Opcode::Csinc:
                case Opcode::Madd: case Opcode::Msub: case Opcode::Neg:
                case Opcode::OrrImmediate: case Opcode::EorImmediate:
                    bits = result; break;
                case Opcode::Add: case Opcode::Sub: case Opcode::Eor: case Opcode::Orr: case Opcode::And:
                case Opcode::Orn: case Opcode::Bic: case Opcode::Eon:
                    // The zero register has no entry in uses. Identify the
                    // unshifted operand by its encoded register as well.
                    if (i.operands.size() == 2 ||
                        (!k && std::get<machine::RegisterOperand>(i.operands[0]).value == i.uses[k]))
                        bits = result;
                    else if (imm(2) == 0) // LSL
                        bits = result > imm(3) ? result - static_cast<unsigned>(imm(3)) : 0;
                    break;
                case Opcode::LslImmediate:
                    bits = result > imm(1) ? result - static_cast<unsigned>(imm(1)) : 0;
                    break;
                case Opcode::LsrImmediate: bits = std::min(64U, result + static_cast<unsigned>(imm(1))); break;
                case Opcode::AndImmediate: bits = std::min(result, bit_width(imm(1))); break;
                case Opcode::TstImmediate: bits = bit_width(imm(1)); break;
                case Opcode::Ubfx: case Opcode::Sbfx:
                    bits = static_cast<unsigned>(imm(1)) + std::min(result, static_cast<unsigned>(imm(2)));
                    break;
                case Opcode::Store8: case Opcode::Store16:
                    if (k == 0 && std::get<machine::RegisterOperand>(i.operands[0]).value == i.uses[k])
                        bits = op == Opcode::Store8 ? 8U : 16U;
                    break;
                default: break;
                }
                require(i.uses[k], bits);
            }
        }
    } while (changed);

    bool removed = false;
    for (auto& block : function.blocks) for (auto& i : block.instructions) {
        if (i.defs.size() != 1 || !virtual_register(i.defs[0])) continue;
        const auto bits = demand[i.defs[0].id];
        // UMOV can read the low byte, halfword or word of a wider lane
        // directly. It also clears the remaining bits in the integer bank.
        if (i.opcode == Opcode::VectorExtract && bits && bits <= 32) {
            auto& lane_bits = std::get<machine::ImmediateOperand>(i.operands[2]).value;
            const auto needed = std::max(8U, std::bit_ceil(bits));
            if (needed < lane_bits) {
                std::get<machine::ImmediateOperand>(i.operands[1]).value *= lane_bits / needed;
                lane_bits = needed;
                narrowed_extract = true;
            }
        }
        // When the minuend is zero modulo every observed bit, SUB is NEG.
        // CSNEG can then use the original operand directly.
        if (i.opcode == Opcode::Sub && bits && i.operands.size() == 2 && i.uses.size() == 2 &&
            virtual_register(i.uses[0]) && low_zeros[i.uses[0].id] != unseen && low_zeros[i.uses[0].id] >= bits) {
            i.opcode = machine_opcode(Opcode::Neg);
            i.operands.erase(i.operands.begin());
            i.uses.erase(i.uses.begin());
            removed = true;
        }
        const auto field = width(decode_opcode(i.opcode));
        if (!field || bits > field) continue;
        i.kind = machine::InstructionKind::Copy;
        i.opcode = {};
        i.operands.clear();
        removed = true;
    }
    return removed;
}

std::optional<Extend> register_extension(Opcode opcode) {
    switch (opcode) {
    case Opcode::Uxtb: return Extend::Uxtb;
    case Opcode::Uxth: return Extend::Uxth;
    case Opcode::Uxtw: return Extend::Uxtw;
    case Opcode::Sxtb: return Extend::Sxtb;
    case Opcode::Sxth: return Extend::Sxth;
    case Opcode::Sxtw: return Extend::Sxtw;
    default: return std::nullopt;
    }
}

// Fold a private operand after common shifts and extending loads have
// been shared, and known-bit simplification has handled free W extensions.
bool fold_register_operands(machine::Function& function) {
    std::vector<unsigned> uses(function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (virtual_register(use)) ++uses[use.id];
            }
            for (auto r : instruction.live_across_call) if (virtual_register(r)) ++uses[r.id];
        }
    }
    bool changed = false;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        for (std::size_t at = 1; at < code.size(); ++at) {
            const auto& producer = code[at - 1];
            auto& alu = code[at];
            const bool add = alu.opcode == Opcode::Add;
            const bool compare = alu.opcode == Opcode::Cmp || alu.opcode == Opcode::Cmn;
            if ((!add && !compare && alu.opcode != Opcode::Sub) || alu.uses.size() != 2 ||
                producer.defs.size() != 1 || producer.uses.size() != 1) continue;
            const auto result = producer.defs.front();
            if (!virtual_register(result) || uses[result.id] != 1 ||
                (result.mode.bits > 32) != ((compare ? alu.uses.front() : alu.defs.front()).mode.bits > 32)) continue;

            // (x<<2)-x is 3*x. The shifted ADD uses just x. Wait until
            // CSE so a second use of 4*x keeps the shared shift alive.
            if (producer.opcode == Opcode::LslImmediate && alu.opcode == Opcode::Sub &&
                alu.operands.size() == 2 && alu.uses[0] == result && alu.uses[1] == producer.uses[0] &&
                std::get<machine::ImmediateOperand>(producer.operands[1]).value == 2) {
                alu.opcode = Opcode::Add;
                alu.uses[0] = alu.uses[1];
                alu.operands[0] = alu.operands[1];
                alu.operands.push_back(machine::ImmediateOperand{0, 0, machine::i64, false});
                alu.operands.push_back(machine::ImmediateOperand{1, 0, machine::i64, false});
                code.erase(code.begin() + static_cast<std::ptrdiff_t>(at - 1));
                changed = true;
                continue;
            }

            // A field that reaches the top of the encoded word is a
            // logical right shift. Use the ALU's shifted operand.
            if (producer.opcode == Opcode::Ubfx && !compare && alu.operands.size() == 2) {
                const auto lsb = std::get<machine::ImmediateOperand>(producer.operands[1]).value;
                const auto width = std::get<machine::ImmediateOperand>(producer.operands[2]).value;
                const auto bits = result.mode.bits > 32 ? 64U : 32U;
                const bool swap = add && alu.uses[0] == result;
                if (lsb + width == bits && (swap || alu.uses[1] == result)) {
                    const auto first = alu.uses[swap ? 1 : 0];
                    const auto input = producer.uses.front();
                    alu.uses = {first, input};
                    alu.operands = {machine::RegisterOperand{first}, machine::RegisterOperand{input},
                                    machine::ImmediateOperand{1, 0, machine::i64, false},
                                    machine::ImmediateOperand{lsb, 0, machine::i64, false}};
                    code.erase(code.begin() + static_cast<std::ptrdiff_t>(at - 1));
                    changed = true;
                    continue;
                }
            }

            const auto kind = register_extension(decode_opcode(producer.opcode));
            if (!kind) continue;
            const bool swap = add && alu.uses[0] == result && alu.operands.size() == 2;
            if (!swap && alu.uses[1] != result) continue;
            const auto first = alu.uses[swap ? 1 : 0];
            // The extended encoding interprets Rn=31 as SP.
            if (first.kind == machine::RegisterKind::Physical && first.id == zero_register) continue;
            std::uint64_t shift = 0;
            if (alu.operands.size() == 4) {
                if (std::get<machine::ImmediateOperand>(alu.operands[2]).value != 0) continue;
                shift = std::get<machine::ImmediateOperand>(alu.operands[3]).value;
                if (shift > 4) continue;
            }
            const auto input = producer.uses.front();
            if (!compare) alu.opcode = add ? Opcode::AddExtended : Opcode::SubExtended;
            alu.uses = {first, input};
            alu.operands = {machine::RegisterOperand{first}, machine::RegisterOperand{input},
                            machine::ImmediateOperand{shift, 0, machine::i64, false},
                            machine::ImmediateOperand{static_cast<unsigned>(*kind), 0, machine::i64, false}};
            code.erase(code.begin() + static_cast<std::ptrdiff_t>(at - 1));
            changed = true;
        }
    }
    return changed;
}

// Reuse x*k for (x +/- 2^s)*k. A shifted ADD or SUB takes the
// multiplier in its register operand and absorbs the power of two.
bool reuse_shifted_products(machine::Function& function) {
    const auto size = function.virtual_registers.size();
    std::vector<const Instruction*> definitions(size);
    std::vector<unsigned> writes(size), reads(size);
    unsigned multiplies = 0;
    for (const auto& block : function.blocks) for (const auto& i : block.instructions) {
        multiplies += i.opcode == Opcode::Mul;
        for (auto r : i.defs) if (virtual_register(r)) {
            definitions[r.id] = &i;
            ++writes[r.id];
        }
        for (auto r : i.uses) if (virtual_register(r)) ++reads[r.id];
    }
    if (multiplies < 2) return false;
    const auto unique = [&](Register r) { return virtual_register(r) && writes[r.id] == 1; };
    const auto key = [](Register a, Register b) {
        return (std::uint64_t{std::min(a.id, b.id)} << 32) | std::max(a.id, b.id);
    };
    bool changed = false;
    for (auto& block : function.blocks) {
        std::unordered_map<std::uint64_t, Register> products;
        for (auto& i : block.instructions) {
            if (i.kind == machine::InstructionKind::Call) products.clear();
            if (i.opcode != Opcode::Mul || i.defs.size() != 1 || !unique(i.defs[0]) ||
                i.uses.size() != 2 || !unique(i.uses[0]) || !unique(i.uses[1])) continue;
            const auto a = i.uses[0], b = i.uses[1];
            if (i.defs[0].mode.bits != 32 && i.defs[0].mode.bits != 64) continue;
            for (unsigned side = 0; side < 2; ++side) {
                const auto index = i.uses[side], factor = i.uses[1 - side];
                const auto& step = *definitions[index.id];
                if ((step.opcode != Opcode::AddImmediate && step.opcode != Opcode::SubImmediate) ||
                    step.uses.size() != 1 || reads[index.id] != 1 || !unique(step.uses[0])) continue;
                const auto amount = std::get<machine::ImmediateOperand>(step.operands[1]).value;
                if (!std::has_single_bit(amount)) continue;
                const auto shift = static_cast<unsigned>(std::countr_zero(amount));
                const auto prior = products.find(key(step.uses[0], factor));
                if (prior == products.end() || prior->second.mode != i.defs[0].mode ||
                    index.mode != i.defs[0].mode || shift >= index.mode.bits) continue;
                i.opcode = step.opcode == Opcode::AddImmediate ? Opcode::Add : Opcode::Sub;
                i.uses = {prior->second, factor};
                i.operands = {machine::RegisterOperand{prior->second}, machine::RegisterOperand{factor}};
                if (shift) {
                    i.operands.push_back(machine::ImmediateOperand{0, 0, machine::i64, false});
                    i.operands.push_back(machine::ImmediateOperand{shift, 0, machine::i64, false});
                }
                changed = true;
                break;
            }
            products[key(a, b)] = i.defs[0];
        }
    }
    return changed;
}

// A logical right shift can disappear when every reader can select its
// field directly from the original word. Keep the original live range if
// a call or a block boundary separates a reader from the shift.
bool fold_shifted_fields(machine::Function& function) {
    std::vector<unsigned> defs(function.virtual_registers.size()), uses(defs.size());
    bool any = false;
    for (const auto& block : function.blocks) for (const auto& i : block.instructions) {
        any |= i.opcode == Opcode::LsrImmediate;
        for (auto r : i.defs) if (virtual_register(r)) ++defs[r.id];
        for (auto r : i.uses) if (virtual_register(r)) ++uses[r.id];
        for (auto r : i.live_across_call) if (virtual_register(r)) ++uses[r.id];
    }
    if (!any) return false;
    bool changed = false;
    for (auto& block : function.blocks) {
        std::unordered_map<unsigned, std::vector<Instruction*>> fields;
        for (auto it = block.instructions.rbegin(); it != block.instructions.rend(); ++it) {
            auto& i = *it;
            if (i.kind == machine::InstructionKind::Call || !i.clobbers.empty()) fields.clear();
            if (i.uses.size() != 1 || !virtual_register(i.uses[0])) continue;
            const auto source = i.uses[0];
            if (i.opcode == Opcode::AndImmediate || i.opcode == Opcode::TstImmediate) {
                fields[source.id].push_back(&i);
                continue;
            }
            if (i.opcode != Opcode::LsrImmediate || !virtual_register(i.defs[0]) ||
                defs[i.defs[0].id] != 1 || defs[source.id] != 1) continue;
            const auto dest = i.defs[0];
            const auto bits = dest.mode.bits;
            const auto shift = std::get<machine::ImmediateOperand>(i.operands[1]).value;
            const auto found = fields.find(dest.id);
            if ((bits != 32 && bits != 64) || bits != source.mode.bits || !shift || shift >= bits ||
                found == fields.end() || found->second.size() != uses[dest.id]) continue;
            const auto encodable = [&](const Instruction* user) {
                const auto mask = std::get<machine::ImmediateOperand>(user->operands[1]).value;
                if (user->uses[0].mode != dest.mode || !mask || bit_width(mask) + shift > bits) return false;
                if (user->opcode == Opcode::AndImmediate)
                    return user->defs[0].mode == dest.mode && (mask & (mask + 1)) == 0;
                // TST preserves C and V at zero. Keep N clear as well.
                return bit_width(mask) + shift < bits && logical_immediate(mask << shift, bits);
            };
            if (!std::ranges::all_of(found->second, encodable)) continue;
            for (auto* user : found->second) {
                user->uses[0] = source;
                user->operands[0] = machine::RegisterOperand{source};
                auto& imm = std::get<machine::ImmediateOperand>(user->operands[1]);
                if (user->opcode == Opcode::AndImmediate) {
                    const auto width = bit_width(imm.value);
                    imm.value = shift;
                    user->opcode = machine_opcode(Opcode::Ubfx);
                    user->operands.push_back(machine::ImmediateOperand{width, 0, machine::i64, false});
                } else imm.value <<= shift;
            }
            changed = true;
        }
    }
    return changed;
}

bool redundant_candidate(const Instruction& instruction) {
    const auto opcode = decode_opcode(instruction.opcode);
    // A physical input, including a call result or NZCV, can be redefined
    // between otherwise identical instructions in the same block.
    return opcode != Opcode::Phi && opcode != Opcode::AtomicRmw && instruction.clobbers.empty() &&
           std::ranges::all_of(instruction.uses, virtual_register);
}

bool plain_load(const Instruction& instruction) {
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::LoadU8:
    case Opcode::LoadS8:
    case Opcode::LoadU16:
    case Opcode::LoadS16:
    case Opcode::Load32:
    case Opcode::LoadS32:
    case Opcode::Load64:
    case Opcode::LoadGot: return instruction.clobbers.empty();
    default: return false;
    }
}

bool writes_flags(const Instruction& instruction) {
    const auto flag = [](const Register& value) {
        return value.kind == machine::RegisterKind::Physical && value.id == flags;
    };
    return std::any_of(instruction.defs.begin(), instruction.defs.end(), flag) ||
           std::any_of(instruction.clobbers.begin(), instruction.clobbers.end(), flag);
}

// The operand that holds the condition of an instruction that reads the
// flags through one.
std::optional<std::size_t> condition_operand(const Instruction& instruction) {
    if (instruction.kind == machine::InstructionKind::ConditionalBranch) {
        if (!instruction.condition_predicate.empty()) return std::nullopt;
        return 0;
    }
    if (instruction.kind != machine::InstructionKind::Target) return std::nullopt;
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::Cset:
    case Opcode::Csetm: return 0;
    case Opcode::Cinc: return 1;
    case Opcode::Csel:
    case Opcode::Csinc:
    case Opcode::Csneg:
    case Opcode::Csinv:
    case Opcode::Fcsel: return 2;
    case Opcode::Ccmp:
    case Opcode::CcmpImmediate:
    case Opcode::CcmnImmediate:
    case Opcode::Fccmp:
    case Opcode::Fccmpe: return 3;
    default: return std::nullopt;
    }
}

Condition condition_at(const Instruction& instruction, std::size_t index) {
    return static_cast<Condition>(std::get<machine::ImmediateOperand>(instruction.operands[index]).value);
}

void set_condition(Instruction& instruction, std::size_t index, Condition condition) {
    std::get<machine::ImmediateOperand>(instruction.operands[index]).value = static_cast<std::uint64_t>(condition);
}

bool branch_on_flags(Instruction& branch, Condition holds) {
    const bool zero = branch.condition_predicate == Opcode::BranchZero;
    const bool bit = branch.condition_predicate == Opcode::BranchBit &&
                     std::get<machine::ImmediateOperand>(branch.operands[1]).value == 0;
    if ((!zero && !bit) || branch.patch) return false;
    const bool nonzero = std::get<machine::ImmediateOperand>(branch.operands[zero ? 1 : 2]).value != 0;
    branch.operands.erase(branch.operands.begin(), branch.operands.end() - 3);
    set_condition(branch, 0, nonzero ? holds : invert(holds));
    branch.condition_predicate = {};
    branch.uses = {flags_register()};
    return true;
}

// A value that cset or csetm sets is tested again where the flags it read
// still hold, as a bool that two selects or a select and a branch read: a
// tst or a comparison with zero that only equality conditions read, or a
// branch on its bit 0 or on its zero, reads those flags instead
// (-fmachine-combine).
bool reuse_comparison_flags(machine::Function& function) {
    bool changed = false;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        // The condition that holds where each value that a cset or csetm of
        // the current flags set is nonzero.
        std::unordered_map<std::uint32_t, Condition> sets;
        const auto set_condition_of = [&](const Register& value) -> std::optional<Condition> {
            if (!virtual_register(value)) return std::nullopt;
            const auto found = sets.find(value.id);
            if (found == sets.end()) return std::nullopt;
            return found->second;
        };
        for (std::size_t index = 0; index < code.size(); ++index) {
            auto& instruction = code[index];
            if (instruction.kind == machine::InstructionKind::ConditionalBranch &&
                instruction.uses.size() == 1) {
                const auto holds = set_condition_of(instruction.uses.front());
                if (holds && branch_on_flags(instruction, *holds)) {
                    changed = true;
                    continue;
                }
            }
            if (writes_flags(instruction) && instruction.defs.size() == 1 && instruction.uses.size() == 1 &&
                instruction.clobbers.empty()) {
                const auto opcode = decode_opcode(instruction.opcode);
                const auto immediate = instruction.operands.size() == 2
                                           ? std::get_if<machine::ImmediateOperand>(&instruction.operands[1])
                                           : nullptr;
                const auto holds = set_condition_of(instruction.uses.front());
                const bool test = immediate && ((opcode == Opcode::TstImmediate && (immediate->value & 1U) != 0) ||
                                                (opcode == Opcode::CmpImmediate && immediate->value == 0));
                if (holds && test) {
                    // Every reader up to the next write of the flags tests
                    // equality.
                    std::vector<std::size_t> readers;
                    bool equality = true;
                    for (auto later = index + 1; later < code.size() && equality; ++later) {
                        if (const auto at = condition_operand(code[later])) {
                            const auto condition = condition_at(code[later], *at);
                            equality = condition == Condition::Eq || condition == Condition::Ne;
                            readers.push_back(later);
                        } else if (std::any_of(code[later].uses.begin(), code[later].uses.end(),
                                               [](const Register& use) {
                                                   return use.kind == machine::RegisterKind::Physical &&
                                                          use.id == flags;
                                               })) {
                            equality = false;
                        }
                        if (writes_flags(code[later])) break;
                    }
                    if (equality && !readers.empty()) {
                        for (const auto later : readers) {
                            const auto at = *condition_operand(code[later]);
                            set_condition(code[later], at,
                                          condition_at(code[later], at) == Condition::Ne ? *holds : invert(*holds));
                        }
                        code.erase(code.begin() + static_cast<std::ptrdiff_t>(index));
                        --index;
                        changed = true;
                        continue;
                    }
                }
            }
            if (writes_flags(instruction)) sets.clear();
            const auto opcode = decode_opcode(instruction.opcode);
            if (instruction.kind == machine::InstructionKind::Target &&
                (opcode == Opcode::Cset || opcode == Opcode::Csetm) && instruction.defs.size() == 1 &&
                virtual_register(instruction.defs.front())) {
                sets.insert_or_assign(instruction.defs.front().id, condition_at(instruction, 0));
            }
        }
    }
    return changed;
}

// (1 << n) - 1 is the complement of (-1 << n), including for n == 0.
// Use the inverted register input of the logical operation. Only change
// the constant and shift when no other reader observes either value.
bool fold_low_masks(machine::Function& fn, const Subtarget& subtarget, bool speed,
                    std::span<const unsigned> definitions, std::span<const unsigned> reads) {
    const auto profitable = [&](std::string_view inverted, std::string_view plain) {
        const auto op = find_instruction_cost(subtarget.target(), inverted);
        const auto original = find_instruction_cost(subtarget.target(), plain);
        const auto sub = find_instruction_cost(subtarget.target(), "sub");
        return op && original && sub && subtarget.has_instruction(*op) &&
               (!speed || subtarget.latency(*op) <= subtarget.latency(*original) + subtarget.latency(*sub));
    };
    std::vector<Instruction*> sources(reads.size());
    for (auto& block : fn.blocks) for (auto& i : block.instructions) {
        if (i.defs.size() != 1 || !virtual_register(i.defs[0]) || i.patch || !i.clobbers.empty()) continue;
        const auto id = i.defs[0].id;
        if (definitions[id] == 1 && reads[id] == 1) sources[id] = &i;
    }
    std::vector<bool> inverted(reads.size());
    bool changed = false;
    for (auto& block : fn.blocks) for (auto& i : block.instructions) {
        if (i.uses.size() != 2 || i.operands.size() != 2 || i.patch || i.defs.size() != 1) continue;
        const auto op = decode_opcode(i.opcode);
        if (op != Opcode::And && op != Opcode::Orr && op != Opcode::Eor) continue;
        const auto mode = i.defs[0].mode;
        if (mode.bits != 32 && mode.bits != 64) continue;
        const auto source = [&](Register r) {
            return virtual_register(r) && r.mode == mode ? sources[r.id] : nullptr;
        };
        for (unsigned side : {1U, 0U}) {
            const auto* sub = source(i.uses[side]);
            if (!sub || sub->opcode != Opcode::SubImmediate || sub->uses.size() != 1 ||
                std::get<machine::ImmediateOperand>(sub->operands[1]).value != 1) continue;
            const auto* shift = source(sub->uses[0]);
            if (!shift || shift->opcode != Opcode::Lslv || shift->uses.size() != 2) continue;
            auto* base = source(shift->uses[0]);
            if (!base || base->opcode != Opcode::MovImmediate) continue;
            auto& imm = std::get<machine::ImmediateOperand>(base->operands[0]);
            if (imm.value != 1) continue;
            if (op == Opcode::And && profitable("bic", "and")) i.opcode = machine_opcode(Opcode::Bic);
            else if (op == Opcode::Orr && profitable("orn", "orr")) i.opcode = machine_opcode(Opcode::Orn);
            else if (op == Opcode::Eor && profitable("eon", "eor")) i.opcode = machine_opcode(Opcode::Eon);
            else continue;
            imm.value = mode.bits == 32 ? 0xffffffffU : ~std::uint64_t{0};
            inverted[base->defs[0].id] = inverted[shift->defs[0].id] = inverted[sub->defs[0].id] = true;
            i.uses = {i.uses[1 - side], shift->defs[0]};
            i.operands = {machine::RegisterOperand{i.uses[0]}, machine::RegisterOperand{i.uses[1]}};
            changed = true;
            break;
        }
    }
    if (changed) native::discard_debug_values(fn, inverted);
    return changed;
}

// A truncate or copy can initially hide a negated select arm from MIR
// instruction selection. Also recognize the complement - (x + 1).
bool fold_negations(machine::Function& fn, const Subtarget& subtarget, OptimizationGoal goal) {
    const bool size_goal = goal == OptimizationGoal::Size || goal == OptimizationGoal::MinimumSize;
    bool masks = false;
    std::vector<unsigned> definitions(fn.virtual_registers.size()), reads(definitions.size());
    for (const auto& block : fn.blocks) for (const auto& i : block.instructions) {
        masks |= i.opcode == Opcode::Lslv;
        for (auto r : i.defs) if (virtual_register(r)) ++definitions[r.id];
        for (auto r : i.uses) if (virtual_register(r)) ++reads[r.id];
        for (auto r : i.live_across_call) if (virtual_register(r)) ++reads[r.id];
    }
    bool changed = masks && fold_low_masks(fn, subtarget, goal == OptimizationGoal::Speed, definitions, reads);
    for (auto& block : fn.blocks) {
        std::unordered_map<std::uint32_t, Register> negated;
        std::unordered_map<std::uint32_t, Register> incremented;
        for (auto& i : block.instructions) {
            if (i.kind == machine::InstructionKind::Call || !i.clobbers.empty()) {
                negated.clear();
                incremented.clear();
            }
            for (auto d : i.defs) if (virtual_register(d)) {
                negated.erase(d.id);
                incremented.erase(d.id);
            }
            if (size_goal && i.opcode == Opcode::AddImmediate && !i.patch &&
                virtual_register(i.defs[0]) && virtual_register(i.uses[0]) &&
                reads[i.defs[0].id] == 1 && definitions[i.uses[0].id] == 1 &&
                std::get<machine::ImmediateOperand>(i.operands[1]).value == 1) {
                incremented.emplace(i.defs[0].id, i.uses[0]);
            }
            if (size_goal && i.opcode == Opcode::Neg && !i.patch && virtual_register(i.uses[0])) {
                const auto source = incremented.find(i.uses[0].id);
                if (source != incremented.end() && source->second.mode.bits == i.defs[0].mode.bits) {
                    i.opcode = machine_opcode(Opcode::Mvn);
                    i.uses[0] = source->second;
                    i.operands[0] = machine::RegisterOperand{source->second};
                    changed = true;
                }
            }
            if (i.opcode == Opcode::Neg && virtual_register(i.defs[0]) && virtual_register(i.uses[0]) &&
                definitions[i.uses[0].id] == 1 && reads[i.defs[0].id] == 1) {
                negated.emplace(i.defs[0].id, i.uses[0]);
            } else if (i.opcode == Opcode::Csel) {
                for (unsigned arm : {1U, 0U}) {
                    // The zero register is an operand but is absent from
                    // uses, which also carries the implicit flags dependency.
                    const auto selected = std::get<machine::RegisterOperand>(i.operands[arm]).value;
                    if (!virtual_register(selected)) continue;
                    const auto found = negated.find(selected.id);
                    if (found == negated.end() ||
                        (selected.mode.bits > 32) != (i.defs[0].mode.bits > 32)) continue;
                    const auto other = std::get<machine::RegisterOperand>(i.operands[1 - arm]).value;
                    if (arm == 0) set_condition(i, 2, invert(condition_at(i, 2)));
                    i.opcode = machine_opcode(Opcode::Csneg);
                    i.uses.clear();
                    if (other.kind != machine::RegisterKind::Physical || other.id != zero_register)
                        i.uses.push_back(other);
                    i.uses.push_back(found->second);
                    i.uses.push_back(flags_register());
                    i.operands[0] = machine::RegisterOperand{other};
                    i.operands[1] = machine::RegisterOperand{found->second};
                    changed = true;
                    break;
                }
            }
        }
    }
    return changed;
}

// A choice between zero and a register can use the sign bit directly.
// This leaves the comparison and the mask independent until the final
// select, even when the comparison has to wait for an earlier flag use.
bool mask_sign_choice(Instruction& set, Register input, Condition sign) {
    if (!virtual_register(input) || set.defs.front().mode.bits != input.mode.bits) return false;
    for (unsigned arm : {0U, 1U}) {
        const auto zero = std::get<machine::RegisterOperand>(set.operands[arm]).value;
        if (zero.kind != machine::RegisterKind::Physical || zero.id != zero_register) continue;
        const auto value = std::get<machine::RegisterOperand>(set.operands[1 - arm]).value;
        if (!virtual_register(value) || value.mode.bits != input.mode.bits) return false;
        const bool clear_negative = (arm == 0) == (sign == Condition::Lt);
        set.opcode = machine_opcode(clear_negative ? Opcode::Bic : Opcode::And);
        set.uses = {value, input};
        set.operands = {machine::RegisterOperand{value}, machine::RegisterOperand{input},
                        machine::ImmediateOperand{2, 0, machine::i64, false},
                        machine::ImmediateOperand{input.mode.bits - 1U, 0, machine::i64, false}};
        return true;
    }
    return false;
}

// When a sign predicate is used only outside [0, bound], the signed
// and unsigned conditions of the range comparison supply both tests.
// The signed condition handles overflow even at the signed minimum.
bool share_range_flags(machine::Function& fn, RangeSelect strategy) {
    std::vector<unsigned> reads;
    std::vector<bool> restricted;
    const auto private_result = [&](Register r) {
        if (!virtual_register(r)) return false;
        if (reads.empty()) {
            reads.resize(fn.virtual_registers.size());
            for (const auto& block : fn.blocks) for (const auto& op : block.instructions) {
                for (auto use : op.uses) if (virtual_register(use)) ++reads[use.id];
                for (auto use : op.live_across_call) if (virtual_register(use)) ++reads[use.id];
            }
            restricted.resize(reads.size());
        }
        return reads[r.id] == 1;
    };
    bool changed = false;
    for (auto& block : fn.blocks) {
        auto& code = block.instructions;
        for (std::size_t i = 3; i < code.size(); ++i) {
            const auto& select = code[i];
            if (select.opcode != Opcode::Csel && select.opcode != Opcode::Csneg &&
                select.opcode != Opcode::Csinv && select.opcode != Opcode::Csinc) continue;
            auto& zero = code[i - 3];
            auto& set = code[i - 2];
            auto& range = code[i - 1];
            if (zero.opcode != Opcode::CmpImmediate || range.opcode != Opcode::CmpImmediate ||
                zero.patch || range.patch || set.patch || select.patch ||
                (set.opcode != Opcode::Cset && set.opcode != Opcode::Csetm &&
                 !(strategy != RangeSelect::Separate && set.opcode == Opcode::Csel)) ||
                zero.uses.size() != 1 || zero.uses != range.uses ||
                std::get<machine::ImmediateOperand>(zero.operands[1]).value != 0) continue;
            const auto bits = zero.uses[0].mode.bits;
            const auto bound = std::get<machine::ImmediateOperand>(range.operands[1]).value;
            if ((bits != 32 && bits != 64) || bound >> (bits - 1)) continue;
            const auto outer = condition_at(select, 2);
            const auto sign_index = set.opcode == Opcode::Csel ? 2U : 0U;
            const auto sign = condition_at(set, sign_index);
            if ((outer != Condition::Ls && outer != Condition::Hi) ||
                (sign != Condition::Ge && sign != Condition::Lt)) continue;
            const auto arm = outer == Condition::Hi ? 0U : 1U;
            const auto pred = std::get<machine::RegisterOperand>(select.operands[arm]).value;
            if (pred != set.defs.front() || !private_result(pred)) continue;
            if (strategy == RangeSelect::Mask && set.opcode == Opcode::Csel &&
                mask_sign_choice(set, zero.uses.front(), sign)) {
                auto& mask = zero;
                mask = std::move(set);
                set = std::move(range);
                // Overlap the mask with a preceding independent select
                // before allocation can give it a dying input's register.
                // Its sole reader is the outer select below.
                if (i >= 4 && code[i - 4].opcode == Opcode::Csel && !code[i - 4].patch) {
                    auto& prior = code[i - 4];
                    const auto result = prior.defs.front();
                    if (virtual_register(result) && result.id != pred.id &&
                        result.id != mask.uses[0].id && result.id != mask.uses[1].id)
                        std::swap(prior, mask);
                }
            } else {
                // The new predicate agrees only on the out-of-range arm.
                restricted[pred.id] = true;
                set_condition(set, sign_index, sign == Condition::Ge ? Condition::Gt : Condition::Le);
                zero = std::move(range);
            }
            code.erase(code.begin() + static_cast<std::ptrdiff_t>(i - 1));
            changed = true;
        }
    }
    if (changed) native::discard_debug_values(fn, restricted);
    return changed;
}

// ADDS and SUBS expose the result's N and Z. A signed comparison
// of the wrapped result with zero reads its sign, irrespective of V.
bool fold_arithmetic_flags(machine::Function& fn) {
    std::optional<native::MachineLiveness> live;
    bool changed = false;
    for (auto& block : fn.blocks) {
        auto& code = block.instructions;
        for (std::size_t at = 1; at < code.size(); ++at) {
            const auto& cmp = code[at];
            if (cmp.opcode != Opcode::CmpImmediate && cmp.opcode != Opcode::Cmp) continue;
            auto producer = at - 1;
            if (cmp.opcode == Opcode::CmpImmediate && cmp.uses.size() == 1 && virtual_register(cmp.uses[0]) &&
                std::get<machine::ImmediateOperand>(cmp.operands[1]).value == 0) {
                while (producer && std::ranges::find(code[producer].defs, cmp.uses[0]) == code[producer].defs.end()) {
                    const auto& insn = code[producer];
                    if (writes_flags(insn) || std::ranges::find(insn.uses, flags_register()) != insn.uses.end() ||
                        insn.kind != machine::InstructionKind::Target) break;
                    --producer;
                }
            }
            auto& op = code[producer];
            Opcode sets;
            switch (decode_opcode(op.opcode)) {
            case Opcode::Add: sets = Opcode::Adds; break;
            case Opcode::Sub: sets = Opcode::Subs; break;
            case Opcode::AddImmediate: sets = Opcode::AddsImmediate; break;
            case Opcode::SubImmediate: sets = Opcode::SubsImmediate; break;
            default: continue;
            }
            if (op.defs.size() != 1 || cmp.defs.size() != 1 || cmp.defs[0] != flags_register()) continue;
            const auto width = op.defs[0].mode.bits;
            if (width != 32 && width != 64) continue;
            const bool identical = sets == Opcode::Subs && cmp.opcode == Opcode::Cmp &&
                op.operands.size() == 2 && cmp.operands.size() == 2 && cmp.uses.size() == 2 &&
                cmp.uses == op.uses && cmp.uses[0].mode.bits == width;
            if (!identical) {
                if (cmp.opcode != Opcode::CmpImmediate || cmp.operands.size() != 2 || cmp.uses.size() != 1 ||
                    cmp.uses[0] != op.defs[0] ||
                    std::get<machine::ImmediateOperand>(cmp.operands[1]).value != 0) continue;
                std::vector<std::pair<std::size_t, Condition>> readers;
                bool safe = false;
                for (auto j = at + 1; j < code.size(); ++j) {
                    if (std::ranges::find(code[j].uses, flags_register()) != code[j].uses.end()) {
                        const auto c = condition_operand(code[j]);
                        if (!c) break;
                        auto condition = condition_at(code[j], *c);
                        if (condition == Condition::Lt) condition = Condition::Mi;
                        if (condition == Condition::Ge) condition = Condition::Pl;
                        if (condition != Condition::Eq && condition != Condition::Ne &&
                            condition != Condition::Mi && condition != Condition::Pl) break;
                        readers.emplace_back(j, condition);
                    }
                    if (writes_flags(code[j])) { safe = true; break; }
                    if (j + 1 == code.size()) {
                        if (!live) live = native::unit_liveness(fn, zero_register + 1,
                            [](const Instruction& insn) { return insn.opcode == Opcode::Phi; });
                        safe = !live->blocks[live->index(block.id)].out.contains(flags);
                    }
                }
                if (!safe || readers.empty()) continue;
                for (auto [j, condition] : readers)
                    set_condition(code[j], *condition_operand(code[j]), condition);
            }
            op.opcode = machine_opcode(sets);
            op.defs.push_back(flags_register());
            code.erase(code.begin() + static_cast<std::ptrdiff_t>(at));
            changed = true;
        }
    }
    return changed;
}

// CSET and its sole truth test can choose directly at the original flags.
// Moving CSEL there replaces the live boolean with the selected integer.
// Its arms must already be available, including on the first loop entry.
bool fold_boolean_selects(machine::Function& function) {
    const auto integer_select = [](const Instruction& i) {
        return i.opcode == Opcode::Csel || i.opcode == Opcode::Csneg ||
               i.opcode == Opcode::Csinc || i.opcode == Opcode::Csinv;
    };
    const auto count = function.virtual_registers.size();
    struct Position { unsigned block, index; };
    std::vector<Position> definition(count);
    std::vector<unsigned> defs(count), uses(count);
    bool candidate = false;
    for (unsigned b = 0; b < function.blocks.size(); ++b) {
        const auto& block = function.blocks[b];
        if (block.id.value != b) return false;
        for (unsigned k = 0; k < block.instructions.size(); ++k) {
            const auto& insn = block.instructions[k];
            for (auto r : insn.defs) if (virtual_register(r)) {
                definition[r.id] = {b, k};
                ++defs[r.id];
            }
            for (auto r : insn.uses) if (virtual_register(r)) ++uses[r.id];
            for (auto r : insn.live_across_call) if (virtual_register(r)) ++uses[r.id];
            candidate |= integer_select(insn) && k &&
                         block.instructions[k - 1].opcode == Opcode::TstImmediate;
        }
    }
    if (!candidate) return false;
    const Dominance dom(function.blocks.size(), function.entry.value,
        [&](unsigned b) -> const auto& { return function.blocks[b].successors; },
        [&](unsigned b) -> const auto& { return function.blocks[b].predecessors; });
    const auto before = [&](Position a, Position b) {
        return a.block == b.block ? a.index < b.index : dom.dominates(a.block, b.block);
    };
    const auto flags = flags_register();
    const auto live = native::unit_liveness(function, zero_register + 1,
        [](const Instruction& i) { return i.opcode == Opcode::Phi; });
    std::vector<std::vector<unsigned>> removed(function.blocks.size());
    bool changed = false;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        for (unsigned k = 1; k < code.size(); ++k) {
            auto& select = code[k];
            auto& test = code[k - 1];
            if (!integer_select(select) || select.defs.size() != 1 ||
                !virtual_register(select.defs[0]) || defs[select.defs[0].id] != 1 ||
                test.opcode != Opcode::TstImmediate || test.uses.size() != 1 ||
                !(std::get<machine::ImmediateOperand>(test.operands[1]).value & 1U)) continue;
            const auto pred = test.uses.front();
            if (!virtual_register(pred) || defs[pred.id] != 1 || uses[pred.id] != 1) continue;
            const auto pos = definition[pred.id];
            auto& set = function.blocks[pos.block].instructions[pos.index];
            if (set.opcode != Opcode::Cset || !before(pos, {block.id.value, k - 1})) continue;
            const auto cond = std::get<machine::ImmediateOperand>(select.operands[2]).value;
            const auto original = std::get<machine::ImmediateOperand>(set.operands[0]).value;
            if (cond > 1 || original >= 14) continue;
            const auto available = [&](unsigned i) {
                const auto arm = std::get<machine::RegisterOperand>(select.operands[i]).value;
                return virtual_register(arm) ? defs[arm.id] == 1 && before(definition[arm.id], pos)
                                             : arm.id == zero_register;
            };
            if (!available(0) || !available(1)) continue;
            bool needed = live.blocks[live.index(block.id)].out.contains(flags.id);
            for (auto next = k + 1; next < code.size(); ++next) {
                const auto& later = code[next];
                if (std::ranges::find(later.uses, flags) != later.uses.end()) { needed = true; break; }
                if (writes_flags(later)) { needed = false; break; }
            }
            if (needed) continue;
            std::get<machine::ImmediateOperand>(select.operands[2]).value = original ^ (cond == 0);
            definition[select.defs.front().id] = pos;
            set = std::move(select);
            removed[block.id.value].push_back(k - 1);
            removed[block.id.value].push_back(k);
            changed = true;
        }
    }
    if (changed) for (auto& block : function.blocks) {
        const auto& dead = removed[block.id.value];
        if (dead.empty()) continue;
        unsigned index = 0;
        auto next = dead.begin();
        std::erase_if(block.instructions, [&](const Instruction&) {
            if (next == dead.end() || index++ != *next) return false;
            ++next;
            return true;
        });
    }
    return changed;
}

native::LiveSet memory_bases(const machine::Function& function);

bool hoist_constants(machine::Function& function, const CompilerOptions& options,
                     const Subtarget& subtarget,
                     std::pair<unsigned, unsigned> colors, const native::RegisterFile& file,
                     const native::CallPreservation& own) {
    native::LoopConstantPolicy policy;
    std::optional<native::LiveSet> bases;
    if (options.combine_addresses) {
        policy.is_address = [&](const Instruction& i) {
            if ((i.opcode != Opcode::AddImmediate && i.opcode != Opcode::SubImmediate) ||
                i.defs.front().mode.bits != 64 ||
                std::get<machine::ImmediateOperand>(i.operands[1]).value < 4096) return false;
            if (!bases) bases = memory_bases(function);
            return bases->contains(i.defs.front().id);
        };
    }
    policy.is_constant = [](const Instruction& instruction) {
        switch (decode_opcode(instruction.opcode)) {
        case Opcode::MovImmediate:
        case Opcode::FmovImmediate:
        case Opcode::PageAddress:
        case Opcode::JumpTableAnchor:
        case Opcode::Adrp:
        case Opcode::AdrpGot:
        case Opcode::Adr: return true;
        case Opcode::AbsoluteAddress: {
            const auto* symbol = std::get_if<machine::SymbolOperand>(&instruction.operands.front());
            return symbol && symbol->jump_table.has_value();
        }
        default: return false;
        }
    };
    policy.is_phi = [](const Instruction& instruction) { return instruction.opcode == Opcode::Phi; };
    policy.bank = [&](const Register& value) -> std::optional<unsigned> {
        if (!virtual_register(value) || value.id >= function.virtual_register_classes.size()) {
            return std::nullopt;
        }
        return function.virtual_register_classes[value.id] == machine::VirtualRegisterClass::Floating
                   ? 1U
                   : 0U;
    };
    // Headroom for PHI interference and parallel-copy scratch.
    policy.capacity = {colors.first > 3U ? colors.first - 3U : 0U,
                       colors.second > 2U ? colors.second - 2U : 0U};
    policy.colors = {colors.first, colors.second};
    policy.prioritize_latch = options.optimize_for == OptimizationGoal::Speed;
    if (options.ipa_ra) {
        policy.spare_volatile_colors = [&](std::span<const std::uint32_t> members) {
            native::DenseSet available(file.units.size());
            for (const auto candidate : file.classes[0].order)
                if (file.available(candidate) && !own.preserved_bits[candidate.first])
                    available.insert(candidate.first);
            const auto remove = [&](const auto& registers) {
                for (const auto reg : registers)
                    if (reg.kind == machine::RegisterKind::Physical && available.contains(reg.id))
                        available.erase(reg.id);
            };
            for (const auto block : members) {
                for (const auto& instruction : function.blocks[block].instructions) {
                    remove(instruction.defs);
                    remove(instruction.uses);
                    remove(instruction.clobbers);
                }
            }
            return std::vector<unsigned>{static_cast<unsigned>(available.count())};
        };
        policy.costly_constant = [](const Instruction& instruction) {
            return instruction.opcode == Opcode::MovImmediate &&
                constant_instructions(std::get<machine::ImmediateOperand>(instruction.operands.front()).value,
                                      instruction.defs.front().mode.bits > 32 ? 64U : 32U) > 1;
        };
    }
    policy.price_backedges = options.optimize_for == OptimizationGoal::Speed;
    if (options.optimize_for == OptimizationGoal::Speed && !function.jump_tables.empty()) {
        // Compare the multi-instruction table base with a save and
        // reload. The tiny model already uses a single ADR.
        const auto cost = [&](std::string_view name) -> double {
            const auto op = find_instruction_cost(subtarget.target(), name);
            return op && subtarget.has_instruction(*op) ? subtarget.latency(*op) : 0;
        };
        const auto store = cost("str");
        const auto load = cost("ldr");
        const auto page = cost("adrp") + cost("add");
        const auto absolute = cost("movz") + 3 * cost("movk");
        policy.frequencies = native::estimated_block_frequencies(function, 65536);
        policy.profitable_split = [&policy, store, load, page, absolute](
            const Instruction& instruction, const machine::Block& source,
            const machine::Block& preheader, std::uint64_t calls) {
            if (source.instructions.back().kind != machine::InstructionKind::IndirectBranch ||
                instruction.operands.empty() || load == 0 || store == 0) return false;
            const auto* symbol = std::get_if<machine::SymbolOperand>(&instruction.operands.front());
            if (!symbol || !symbol->jump_table) return false;
            const auto price = instruction.opcode == Opcode::PageAddress ? page :
                               instruction.opcode == Opcode::AbsoluteAddress ? absolute : 0.0;
            const auto before = static_cast<double>(policy.frequencies[preheader.id.value]);
            const auto dispatch = static_cast<double>(policy.frequencies[source.id.value]);
            // The load and target add share the base within one block.
            // Require a saving both for splits around all calls and
            // for a fully spilled base reloaded once per dispatch.
            const auto saving = (dispatch - before) * price;
            return saving > static_cast<double>(calls) * (store + load) &&
                   saving > before * store + dispatch * load;
        };
    }
    if (!native::hoist_loop_constants(function, policy)) return false;
    // Motion can put an immediate or a page adjustment next to one
    // already selected for the initial value in the preheader.
    if (options.machine_cse)
        (void)native::eliminate_redundant_expressions(function, [&](const Instruction& i) {
            return (i.opcode == Opcode::MovImmediate && i.uses.empty() && i.clobbers.empty()) ||
                   (bases && policy.is_address(i) && redundant_candidate(i));
        });
    return true;
}

// Blocks that hold only an unconditional branch, as edges whose PHI copies
// vanished leave them, are bypassed: their predecessors branch to where they
// jump, and the remaining blocks are numbered densely in their order. A
// block that a source-visible label or a block address names stays.
bool thread_jumps(machine::Function& function) {
    const auto count = function.blocks.size();
    std::uint32_t limit = 0;
    for (const auto& block : function.blocks) limit = std::max(limit, block.id.value + 1U);
    std::vector<bool> named(limit);
    for (const auto& label : function.labels) named[label.block.value] = true;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Target) continue;
            for (const auto& operand : instruction.operands) {
                if (const auto* target = std::get_if<machine::BlockOperand>(&operand)) {
                    named[target->target.value] = true;
                }
            }
        }
    }
    std::vector<std::optional<std::uint32_t>> forward(limit);
    bool any = false;
    for (const auto& block : function.blocks) {
        if (block.id == function.entry || block.instructions.size() != 1 ||
            block.instructions.front().kind != machine::InstructionKind::Branch ||
            named[block.id.value]) {
            continue;
        }
        const auto target = std::get<machine::BlockOperand>(block.instructions.front().operands.front()).target;
        if (target == block.id) continue;
        forward[block.id.value] = target.value;
        any = true;
    }
    // The layout passes index blocks by id.
    bool dense = true;
    for (std::size_t index = 0; index < count; ++index) dense = dense && function.blocks[index].id.value == index;
    if (!any && dense) return false;
    // A cycle of jumps keeps its blocks.
    const auto resolve = [&](std::uint32_t id) {
        auto current = id;
        for (std::size_t step = 0; step <= count; ++step) {
            if (current >= limit || !forward[current]) return current;
            current = *forward[current];
        }
        return id;
    };
    std::vector<bool> removed(limit);
    for (std::uint32_t id = 0; id < limit; ++id) {
        removed[id] = forward[id].has_value() && resolve(id) != id;
    }
    std::vector<std::uint32_t> renumbered(limit);
    std::uint32_t next = 0;
    for (const auto& block : function.blocks) {
        if (!removed[block.id.value]) renumbered[block.id.value] = next++;
    }
    const auto rename = [&](machine::BlockId id) { return machine::BlockId{renumbered[resolve(id.value)]}; };
    std::vector<machine::Block> blocks;
    blocks.reserve(next);
    for (auto& block : function.blocks) {
        if (removed[block.id.value]) continue;
        block.id = rename(block.id);
        for (auto& successor : block.successors) successor = rename(successor);
        block.predecessors.clear();
        for (auto& instruction : block.instructions) {
            for (auto& operand : instruction.operands) {
                if (auto* target = std::get_if<machine::BlockOperand>(&operand)) {
                    target->target = rename(target->target);
                }
            }
        }
        blocks.push_back(std::move(block));
    }
    for (const auto& block : blocks) {
        for (const auto successor : block.successors) {
            blocks[successor.value].predecessors.push_back(block.id);
        }
    }
    std::vector<machine::BlockId> layout;
    for (const auto id : function.layout) {
        if (!removed[id.value]) layout.push_back(rename(id));
    }
    for (auto& label : function.labels) label.block = rename(label.block);
    for (auto& table : function.jump_tables) {
        for (auto& entry : table.entries) entry = rename(entry);
        table.fallback = rename(table.fallback);
    }
    function.entry = rename(function.entry);
    if (function.frame.prologue_block) function.frame.prologue_block = rename(*function.frame.prologue_block);
    for (auto& id : function.frame.other_prologues) id = rename(id);
    for (auto& id : function.frame.early_epilogues) id = rename(id);
    function.blocks = std::move(blocks);
    function.layout = std::move(layout);
    return true;
}

bool flag_comparison(const Instruction& instruction) {
    if (instruction.kind != machine::InstructionKind::Target || instruction.defs.size() != 1 ||
        instruction.defs.front().kind != machine::RegisterKind::Physical ||
        instruction.defs.front().id != flags || !instruction.clobbers.empty()) {
        return false;
    }
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::Cmp:
    case Opcode::CmpImmediate:
    case Opcode::Cmn:
    case Opcode::CmnImmediate:
    case Opcode::Tst:
    case Opcode::TstImmediate:
    case Opcode::Fcmp:
    case Opcode::FcmpZero:
    case Opcode::Fcmpe:
    case Opcode::FcmpeZero: return true;
    default: return false;
    }
}

// --- Adjacent accesses and base updates ---

// The register units that instructions name: after allocation, the
// physical register of each value; before it, each virtual register is a
// unit of its own, apart from the physical registers.
class Units {
public:
    Units(const machine::Function& function, bool allocated) : function_(function), allocated_(allocated) {}

    std::optional<std::uint32_t> operator()(const Register& value) const {
        if (value.kind == machine::RegisterKind::Physical) return value.id;
        if (!allocated_) return first_virtual + value.id;
        if (value.id >= function_.virtual_register_assignments.size() ||
            !function_.virtual_register_assignments[value.id]) {
            return std::nullopt;
        }
        return function_.virtual_register_assignments[value.id]->value;
    }

    // Whether `value` is, or is allocated to, a SIMD and floating-point
    // register.
    bool floating(const Register& value) const {
        if (value.kind == machine::RegisterKind::Physical) return vector_register(value.id);
        return function_.virtual_register_classes[value.id] == machine::VirtualRegisterClass::Floating;
    }

    const machine::Function& function() const { return function_; }

private:
    static constexpr std::uint32_t first_virtual = 1U << 16;
    const machine::Function& function_;
    bool allocated_;
};

// How a load or store addresses memory: its first address operand and the
// bytes it moves, for those whose address is a frame slot or a base and an
// offset, possibly with writeback.
struct AccessForm {
    std::size_t first{};
    unsigned bytes{};
    // Each register of a pair moves half of the bytes.
    bool pair{};
};

std::optional<AccessForm> access_form(Opcode opcode) {
    switch (opcode) {
    case Opcode::LoadU8:
    case Opcode::LoadS8: return AccessForm{0, 1};
    case Opcode::LoadU16:
    case Opcode::LoadS16: return AccessForm{0, 2};
    case Opcode::Load32:
    case Opcode::LoadS32: return AccessForm{0, 4};
    case Opcode::Load64: return AccessForm{0, 8};
    case Opcode::Load128: return AccessForm{0, 16};
    case Opcode::Store8: return AccessForm{1, 1};
    case Opcode::Store16: return AccessForm{1, 2};
    case Opcode::Store32: return AccessForm{1, 4};
    case Opcode::Store64: return AccessForm{1, 8};
    case Opcode::Store128:
    case Opcode::VariadicSave128: return AccessForm{1, 16};
    case Opcode::LoadPair32:
    case Opcode::LoadPairS32: return AccessForm{0, 8, true};
    case Opcode::LoadPair64: return AccessForm{0, 16, true};
    case Opcode::LoadPair128: return AccessForm{0, 32, true};
    case Opcode::StorePair32: return AccessForm{2, 8, true};
    case Opcode::StorePair64: return AccessForm{2, 16, true};
    case Opcode::StorePair128: return AccessForm{2, 32, true};
    default: return std::nullopt;
    }
}

native::LiveSet memory_bases(const machine::Function& function) {
    native::LiveSet bases;
    for (const auto& block : function.blocks) {
        for (const auto& i : block.instructions) {
            if (i.kind != machine::InstructionKind::Target) continue;
            const auto form = access_form(decode_opcode(i.opcode));
            if (!form || i.operands.size() != form->first + 2 ||
                !std::holds_alternative<machine::ImmediateOperand>(i.operands.back())) continue;
            const auto base = std::get<machine::RegisterOperand>(i.operands[form->first]).value;
            if (virtual_register(base)) bases.insert(base.id);
        }
    }
    return bases;
}

// The bytes that an access touches at a constant offset: from a register
// unit, from sp once the frame is laid out, or into a frame slot before,
// where slots of one frame color are one slot. A spill home or a callee
// save is a slot that no pointer reaches.
struct Place {
    enum class Space : std::uint8_t { Register, Frame, Slot };
    Space space{Space::Register};
    std::uint32_t base{};
    std::int64_t offset{};
    std::uint64_t bytes{};
    bool private_slot{};
};

std::int64_t signed_immediate(const machine::Operand& operand) {
    return static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(operand).value);
}

Place slot_place(const machine::Function& function, const machine::StackSlotOperand& stack, std::uint64_t bytes) {
    const auto& slot = function.stack_slots[stack.slot.value];
    const bool laid_out = slot.frame_offset.has_value();
    auto base = stack.slot.value;
    if (slot.frame_color) {
        base = static_cast<std::uint32_t>(std::find_if(function.stack_slots.begin(), function.stack_slots.end(),
            [&](const machine::StackSlot& other) { return other.frame_color == slot.frame_color; }) -
            function.stack_slots.begin());
    }
    return Place{laid_out ? Place::Space::Frame : Place::Space::Slot, laid_out ? 0U : base,
                 (laid_out ? *slot.frame_offset : 0) + stack.offset, bytes,
                 slot.kind == machine::StackSlotKind::Spill || slot.kind == machine::StackSlotKind::CalleeSave};
}

// Where a load or store that a frame slot or a base and an offset address
// touches memory; none for other addresses, and for a writeback form,
// whose base changes.
std::optional<Place> place_of(const Units& units, const Instruction& instruction) {
    if (instruction.kind == machine::InstructionKind::Copy) {
        if (!instruction.may_load && !instruction.may_store) return std::nullopt;
        const auto bits = (instruction.may_load ? instruction.defs : instruction.uses).front().mode.bits;
        return slot_place(units.function(), std::get<machine::StackSlotOperand>(instruction.operands.front()),
                          bits <= 8 ? 1U : bits <= 16 ? 2U : bits <= 32 ? 4U : bits <= 64 ? 8U : 16U);
    }
    if (instruction.kind != machine::InstructionKind::Target) return std::nullopt;
    const auto form = access_form(decode_opcode(instruction.opcode));
    if (!form) return std::nullopt;
    const auto& address = instruction.operands[form->first];
    if (const auto* stack = std::get_if<machine::StackSlotOperand>(&address)) {
        return slot_place(units.function(), *stack, form->bytes);
    }
    if (instruction.operands.size() != form->first + 2 ||
        !std::holds_alternative<machine::ImmediateOperand>(instruction.operands[form->first + 1])) {
        return std::nullopt;
    }
    const auto base = units(std::get<machine::RegisterOperand>(address).value);
    if (!base) return std::nullopt;
    return Place{Place::Space::Register, *base, signed_immediate(instruction.operands[form->first + 1]),
                 form->bytes};
}

// Whether two accesses of one point of a block, at `left` and `right`,
// touch no common byte: ranges from one base, distinct slots, a private
// slot and a register, or what MIR's access analysis tells apart.
bool disjoint(const Place& left, const Instruction& first, const std::optional<Place>& right,
              const Instruction& second) {
    if (!right) return left.space != Place::Space::Register && left.private_slot;
    if (left.space == right->space && left.base == right->base) {
        return left.offset + static_cast<std::int64_t>(left.bytes) <= right->offset ||
               right->offset + static_cast<std::int64_t>(right->bytes) <= left.offset;
    }
    if (first.memory && second.memory &&
        first.memory->size == left.bytes && second.memory->size == right->bytes) {
        const auto slot = [](const mir::MemoryAddress& address) {
            return address.origin.value_or(std::pair{address.base, address.id}).second;
        };
        // Selection records only local frame origins and uses the same root
        // for every local sharing one frame color.
        const auto& a = first.memory->address;
        const auto& b = second.memory->address;
        if (slot(a) != slot(b) ||
            (a.base == b.base && a.id == b.id &&
             !mir::may_alias(*first.memory, *second.memory))) return true;
    }
    if (left.space == Place::Space::Slot && right->space == Place::Space::Slot) return true;
    const auto outside = [](const Place& place) {
        return place.space != Place::Space::Register && place.private_slot;
    };
    return outside(left) || outside(*right);
}

// Whether `instruction` reads, writes, or clobbers register `unit`, or
// (with `reads` false) only writes or clobbers it.
bool touches(const Units& units, const Instruction& instruction, std::uint32_t unit, bool reads = true) {
    const auto same = [&](const Register& value) { return units(value) == unit; };
    return std::any_of(instruction.defs.begin(), instruction.defs.end(), same) ||
           std::any_of(instruction.clobbers.begin(), instruction.clobbers.end(), same) ||
           (reads && std::any_of(instruction.uses.begin(), instruction.uses.end(), same));
}

// An instruction that no access moves across: a call or another control
// transfer, and a volatile or atomic access or other instruction with
// side effects. Spill stores keep only their place.
bool barrier(const Instruction& instruction) {
    if (instruction.kind == machine::InstructionKind::Copy) return false;
    return instruction.kind != machine::InstructionKind::Target || instruction.has_side_effects ||
           decode_opcode(instruction.opcode) == Opcode::Phi;
}

// Whether `moved`, a load or store at `place`, may move across `other`:
// neither writes what the other reads or writes, and their memory does not
// overlap where one of them stores.
bool passes(const Units& units, const Instruction& moved, const Place& place, const Instruction& other) {
    if (barrier(other)) return false;
    for (const auto& def : moved.defs) {
        if (const auto unit = units(def); !unit || touches(units, other, *unit)) return false;
    }
    for (const auto& use : moved.uses) {
        if (const auto unit = units(use); !unit || touches(units, other, *unit, false)) return false;
    }
    if (!other.may_load && !other.may_store) return true;
    if (!moved.may_store && !other.may_store) return true;
    return disjoint(place, moved, place_of(units, other), other);
}

// A load or store of one register that a pair may take: an ordinary access
// of 4, 8, or 16 bytes at a frame slot or a base and an offset, and its
// data register (the zero register for a store of zero).
struct PairCandidate {
    bool load{};
    bool sign{};
    bool floating{};
    unsigned bytes{};
    Register data;
    std::uint32_t unit{};
    Place place;
};

std::optional<PairCandidate> pair_candidate(const Units& units, const Instruction& instruction) {
    if (!instruction.clobbers.empty()) return std::nullopt;
    PairCandidate result;
    if (instruction.kind == machine::InstructionKind::Copy) {
        if (!instruction.may_load && !instruction.may_store) return std::nullopt;
        result.load = instruction.may_load;
        result.data = result.load ? instruction.defs.front() : instruction.uses.front();
    } else if (instruction.kind == machine::InstructionKind::Target && !instruction.has_side_effects) {
        const auto opcode = decode_opcode(instruction.opcode);
        const auto form = access_form(opcode);
        if (!form || form->pair || form->bytes < 4) return std::nullopt;
        result.load = form->first == 0;
        result.sign = opcode == Opcode::LoadS32;
        if (result.load && instruction.defs.size() != 1) return std::nullopt;
        result.data = result.load ? instruction.defs.front()
                                  : std::get<machine::RegisterOperand>(instruction.operands.front()).value;
    } else {
        return std::nullopt;
    }
    const auto place = place_of(units, instruction);
    const auto unit = units(result.data);
    if (!place || !unit || place->bytes < 4) return std::nullopt;
    result.floating = units.floating(result.data);
    result.bytes = static_cast<unsigned>(place->bytes);
    result.unit = *unit;
    result.place = *place;
    return result;
}

// Consecutive stores of the low lanes can use one D or Q transfer.
// A three-float run writes D and the remaining scalar, never a fourth lane.
bool store_packed_lanes(machine::Function& function) {
    const Units units(function, false);
    bool changed = false;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        for (std::size_t i = 0; i < code.size(); ++i) {
            if (code[i].opcode != Opcode::Store32 && code[i].opcode != Opcode::Store64) continue;
            const auto low = pair_candidate(units, code[i]);
            if (!low || low->place.space != Place::Space::Register || !low->floating ||
                !encodable_memory_offset(low->place.offset, low->bytes) || low->data.mode.bits < 2 * low->bytes * 8 || !virtual_register(low->data)) continue;
            std::vector<std::size_t> stores{i};
            std::unordered_map<std::uint32_t, unsigned> extracted;
            for (std::size_t j = i + 1; j < code.size() && stores.size() * low->bytes * 8 < low->data.mode.bits; ++j) {
                const auto& insn = code[j];
                if (insn.opcode == Opcode::VectorExtractLane && insn.uses.front() == low->data &&
                    virtual_register(insn.defs.front()) && signed_immediate(insn.operands[2]) == 8 * low->bytes) {
                    extracted[insn.defs.front().id] = static_cast<unsigned>(signed_immediate(insn.operands[1]));
                    continue;
                }
                if (insn.opcode != code[i].opcode) break;
                const auto next = pair_candidate(units, insn);
                if (!next || next->place.space != low->place.space || next->place.base != low->place.base ||
                    next->place.offset != low->place.offset + static_cast<std::int64_t>(stores.size() * low->bytes) ||
                    !virtual_register(next->data) || !extracted.contains(next->data.id) ||
                    extracted.at(next->data.id) != stores.size()) break;
                stores.push_back(j);
            }
            const auto count = std::bit_floor(stores.size());
            const auto bytes = static_cast<unsigned>(count * low->bytes);
            if (count < 2 || !encodable_memory_offset(low->place.offset, bytes)) continue;
            code[i].opcode = machine_opcode(bytes == 16 ? Opcode::Store128 : Opcode::Store64);
            code[i].memory.reset();
            for (auto n = count; --n != 0;) code.erase(code.begin() + static_cast<std::ptrdiff_t>(stores[n]));
            changed = true;
        }
    }
    return changed;
}

// Whether `first` and `second` may form one pair: both loads or both
// stores of one width and register class at adjacent addresses from one
// base, the lower one a multiple of the width that a pair reaches where it
// is known, and two loads into distinct registers.
bool pairable(const PairCandidate& first, const PairCandidate& second) {
    if (second.load != first.load || second.sign != first.sign || second.bytes != first.bytes ||
        second.floating != first.floating || second.place.space != first.place.space ||
        second.place.base != first.place.base || (first.load && second.unit == first.unit)) {
        return false;
    }
    const auto bytes = static_cast<std::int64_t>(first.bytes);
    if (second.place.offset != first.place.offset + bytes && first.place.offset != second.place.offset + bytes) {
        return false;
    }
    const auto low = std::min(first.place.offset, second.place.offset);
    return low % bytes == 0 && (first.place.space == Place::Space::Slot || (low / bytes >= -64 && low / bytes <= 63));
}

// The address operands of a single access, as a pair takes them.
std::vector<machine::Operand> address_operands(const Instruction& instruction) {
    if (instruction.kind == machine::InstructionKind::Copy) return instruction.operands;
    const auto first = access_form(decode_opcode(instruction.opcode))->first;
    return {instruction.operands.begin() + static_cast<std::ptrdiff_t>(first), instruction.operands.end()};
}

// One ldp, ldpsw, or stp of two candidates at adjacent addresses, the
// lower one `low` of instruction `addressed`, at the place of `located`.
Instruction paired(const PairCandidate& low, const PairCandidate& high, const Instruction& addressed,
                   const Instruction& located) {
    Instruction result;
    result.kind = machine::InstructionKind::Target;
    result.location = located.location;
    result.inline_site = located.inline_site;
    if (low.load) {
        result.opcode = machine_opcode(low.bytes == 4   ? (low.sign ? Opcode::LoadPairS32 : Opcode::LoadPair32)
                                       : low.bytes == 8 ? Opcode::LoadPair64
                                                        : Opcode::LoadPair128);
        result.defs = {low.data, high.data};
        result.may_load = true;
    } else {
        result.opcode = machine_opcode(low.bytes == 4   ? Opcode::StorePair32
                                       : low.bytes == 8 ? Opcode::StorePair64
                                                        : Opcode::StorePair128);
        result.operands = {machine::RegisterOperand{low.data}, machine::RegisterOperand{high.data}};
        for (const auto& data : {low.data, high.data}) {
            if (!(data.kind == machine::RegisterKind::Physical && data.id == zero_register)) {
                result.uses.push_back(data);
            }
        }
        result.may_store = true;
    }
    const auto address = address_operands(addressed);
    result.operands.insert(result.operands.end(), address.begin(), address.end());
    if (const auto* base = std::get_if<machine::RegisterOperand>(&address.front())) {
        result.uses.push_back(base->value);
    }
    return result;
}

// For each candidate access of a block, the first later one within
// `window` instructions that may join it in a pair, where no barrier or
// write of the base intervenes: `act` takes the block's instructions, the
// two indices, and the candidates, and says whether it changed them; it
// may step `index` back to revisit an instruction that moved into it.
template <typename Act>
bool for_each_partner(machine::Function& function, const Units& units, std::size_t window, Act act) {
    bool changed = false;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        for (std::size_t index = 0; index < code.size(); ++index) {
            const auto first = pair_candidate(units, code[index]);
            if (!first) continue;
            // A load that writes its base leaves later accesses another one.
            if (first->load && first->place.space == Place::Space::Register && first->place.base == first->unit) {
                continue;
            }
            for (auto at = index + 1; at < code.size() && at <= index + window; ++at) {
                if (const auto second = pair_candidate(units, code[at]); second && pairable(*first, *second)) {
                    if (act(code, index, at, *first, *second)) changed = true;
                    break;
                }
                if (barrier(code[at])) break;
                if (first->place.space == Place::Space::Register &&
                    touches(units, code[at], first->place.base, false)) {
                    break;
                }
            }
        }
    }
    return changed;
}

// Whether the access of `at` may move to `to` across the instructions
// between.
bool movable(const Units& units, const std::vector<Instruction>& code, std::size_t at, const Place& place,
             std::size_t from, std::size_t to) {
    for (auto middle = from; middle < to; ++middle) {
        if (!passes(units, code[at], place, code[middle])) return false;
    }
    return true;
}

// Before allocation, a load moves up next to an earlier load, or a store
// down next to a later store, that pair_accesses may join it with
// (-fschedule-insns), so that allocation gives two loads distinct
// registers instead of reusing one between them. The later access moves
// up together with the one after it that it may join; otherwise an access
// next to one that it may join stays. No access moves between two such, so
// every move joins two more neighbors and separates none.
bool cluster_accesses(machine::Function& function, bool speed) {
    const Units units(function, false);
    constexpr std::size_t window = 12;
    return for_each_partner(function, units, window,
                            [&](std::vector<Instruction>& code, std::size_t& index, std::size_t at,
                                const PairCandidate& first, const PairCandidate& second) {
        if (at == index + 1) return false;
        // Whether the access of `position` may join the one of `neighbor`.
        const auto beside = [&](std::size_t position, std::size_t neighbor) {
            if (neighbor >= code.size()) return false;
            const auto mine = pair_candidate(units, code[position]);
            const auto theirs = pair_candidate(units, code[neighbor]);
            return mine && theirs && pairable(*mine, *theirs);
        };
        const bool joined = beside(at, at - 1);
        const auto third = beside(at, at + 1) ? pair_candidate(units, code[at + 1]) : std::nullopt;
        const bool earlier_pair = beside(index, index - 1);
        // Keep successive forward pairs in a run of reads. Pulling an
        // isolated third load up can put it beyond reach of the fourth.
        // A later pair that is already adjacent can still move together.
        const auto keep_earlier_pair = [&] {
            if (third || !speed || !first.load || !earlier_pair ||
                first.place.space != Place::Space::Register) return false;
            const auto prior = pair_candidate(units, code[index - 1]);
            if (prior->place.offset >= first.place.offset || first.place.offset >= second.place.offset)
                return false;
            for (auto i = index + 1; i < code.size() && i <= at + window; ++i) {
                const auto& instruction = code[i];
                if (barrier(instruction) ||
                    (instruction.may_store && !disjoint(second.place, code[at],
                                                       place_of(units, instruction), instruction)) ||
                    touches(units, instruction, first.place.base, false)) break;
                if (i <= at) continue;
                const auto next = pair_candidate(units, instruction);
                if (next && second.place.offset < next->place.offset && pairable(second, *next))
                    return movable(units, code, i, next->place, at + 1, i) ||
                           movable(units, code, at, second.place, at + 1, i);
            }
            return false;
        };
        const bool up = !joined && !keep_earlier_pair() &&
                        (!third || !beside(at + 1, at + 2)) &&
                        movable(units, code, at, second.place, index + 1, at) &&
                        (!third || movable(units, code, at + 1, third->place, index + 1, at));
        const bool down = !joined && !earlier_pair &&
                          movable(units, code, index, first.place, index + 1, at);
        if (up && (first.load || !down)) {
            std::rotate(code.begin() + static_cast<std::ptrdiff_t>(index + 1),
                        code.begin() + static_cast<std::ptrdiff_t>(at),
                        code.begin() + static_cast<std::ptrdiff_t>(at + (third ? 2U : 1U)));
            return true;
        }
        if (down) {
            std::rotate(code.begin() + static_cast<std::ptrdiff_t>(index),
                        code.begin() + static_cast<std::ptrdiff_t>(index + 1),
                        code.begin() + static_cast<std::ptrdiff_t>(at));
            --index;
            return true;
        }
        return false;
    });
}

// Whether an access of `bytes` reaches `offset` from its base: scaled and
// unsigned, or unscaled from -256 to 255.
bool reaches(std::int64_t offset, unsigned bytes) {
    return (offset >= -256 && offset <= 255) ||
           (offset >= 0 && offset % bytes == 0 && offset / static_cast<std::int64_t>(bytes) <= 4095);
}

// A field-only pointer induction can start at the field itself. Translate
// both sides of its equality test by the same displacement so the memory
// operation at offset zero can absorb the backedge increment.
bool bias_field_cursors(machine::Function& fn) {
    struct Site { machine::Block* block{}; Instruction* insn{}; };
    struct Value {
        Site definition, access;
        unsigned defs{}, uses{};
        bool call_input{};
    };
    std::vector<Value> values(fn.virtual_registers.size());
    std::vector<bool> biased(values.size());
    for (auto& block : fn.blocks) for (auto& i : block.instructions) {
        for (auto r : i.defs) if (virtual_register(r)) {
            ++values[r.id].defs;
            values[r.id].definition = {&block, &i};
        }
        for (auto r : i.uses) if (virtual_register(r)) ++values[r.id].uses;
        for (auto r : i.live_across_call) if (virtual_register(r)) values[r.id].call_input = true;
        const auto form = access_form(decode_opcode(i.opcode));
        if (!form || form->pair || i.operands.size() != form->first + 2) continue;
        const auto* base = std::get_if<machine::RegisterOperand>(&i.operands[form->first]);
        if (base && virtual_register(base->value)) values[base->value.id].access = {&block, &i};
    }
    const auto private_word = [&](Register r, unsigned uses) {
        return virtual_register(r) && r.id < values.size() && r.mode.bits == 64 &&
               !values[r.id].call_input && values[r.id].defs == 1 && values[r.id].uses == uses;
    };
    const auto amount = [](const Instruction& i) -> std::optional<std::int64_t> {
        if ((i.opcode != Opcode::AddImmediate && i.opcode != Opcode::SubImmediate) || i.uses.size() != 1 ||
            i.defs.size() != 1 || i.operands.size() != 2) return std::nullopt;
        const auto value = signed_immediate(i.operands[1]);
        return i.opcode == Opcode::AddImmediate ? value : -value;
    };
    const auto set_amount = [](Instruction& i, std::int64_t value) {
        i.opcode = machine_opcode(value >= 0 ? Opcode::AddImmediate : Opcode::SubImmediate);
        std::get<machine::ImmediateOperand>(i.operands[1]).value = static_cast<std::uint64_t>(std::abs(value));
    };
    std::optional<native::MachineLiveness> live;
    std::vector<std::pair<machine::Block*, Instruction>> setup;
    for (auto& tested : fn.blocks) {
        auto& code = tested.instructions;
        if (code.size() < 2 || code.back().kind != machine::InstructionKind::ConditionalBranch ||
            !code.back().condition_predicate.empty() || code.back().operands.empty() ||
            !std::holds_alternative<machine::ImmediateOperand>(code.back().operands[0]) ||
            condition_at(code.back(), 0) > Condition::Ne) continue;
        auto& cmp = code[code.size() - 2];
        if (cmp.opcode != Opcode::Cmp || cmp.operands.size() != 2 || cmp.uses.size() != 2) continue;
        for (unsigned side = 0; side < 2; ++side) {
            const auto compared = cmp.uses[side], bound = cmp.uses[1 - side];
            if (!private_word(bound, 1) || !virtual_register(compared) || values[compared.id].defs != 1)
                continue;
            auto* limit = values[bound.id].definition.insn;
            const auto extent = amount(*limit);
            if (!extent) continue;
            const auto& producer = *values[compared.id].definition.insn;
            const bool top = producer.opcode == Opcode::Phi;
            if (!top && !amount(producer)) continue;
            const auto cursor = top ? compared : producer.uses[0];
            if (!private_word(cursor, top ? 3 : 2)) continue;
            auto [home, phi] = values[cursor.id].definition;
            if (phi->opcode != Opcode::Phi || phi->uses.size() != 2 || home->predecessors.size() != 2) continue;
            const auto initial = limit->uses[0];
            const auto incoming = std::ranges::find(phi->uses, initial);
            if (incoming == phi->uses.end() || !virtual_register(initial) || values[initial.id].defs != 1) continue;
            const auto first = static_cast<unsigned>(incoming - phi->uses.begin());
            const auto entry_id = std::get<machine::BlockOperand>(phi->operands[2 * first]).target;
            const auto entry = std::ranges::find(fn.blocks, entry_id, &machine::Block::id);
            if (entry == fn.blocks.end() || entry->successors.size() != 1 ||
                entry->successors[0] != home->id || entry->instructions.empty() ||
                entry->instructions.back().kind != machine::InstructionKind::Branch) continue;
            const auto next = phi->uses[1 - first];
            if (!private_word(next, top ? 1 : 2)) continue;
            auto [latch, step] = values[next.id].definition;
            if (top ? home != &tested : (next != compared || latch != &tested)) continue;
            const auto stride = amount(*step);
            if (!stride || !*stride || *stride < -256 || *stride > 255 || step->uses[0] != cursor ||
                latch->id != std::get<machine::BlockOperand>(phi->operands[2 * (1 - first)]).target ||
                *extent % *stride || *extent / *stride < 2) continue;
            const auto use = values[cursor.id].access;
            if (!use.insn) continue;
            auto& access = *use.insn;
            const auto form = *access_form(decode_opcode(access.opcode));
            auto* offset = std::get_if<machine::ImmediateOperand>(&access.operands[form.first + 1]);
            if (!offset) continue;
            const auto field = std::bit_cast<std::int64_t>(offset->value);
            if (!field || field == *stride || field < -4095 || field > 4095 ||
                !arithmetic_immediate(static_cast<std::uint64_t>(std::abs(*extent + field)))) continue;
            // The existing post-index combiner reaches through a single
            // fallthrough predecessor of the latch.
            if (use.block == latch) {
                if (&access >= step) continue;
            } else if (latch->predecessors.size() != 1 || latch->predecessors[0] != use.block->id ||
                       use.block->successors.size() != 1 || use.block->successors[0] != latch->id) continue;
            if (!live) live = native::unit_liveness(fn, zero_register + 1U,
                [](const Instruction& i) { return i.opcode == Opcode::Phi; });
            if (live->blocks[live->index(tested.id)].out.contains(flags)) continue;
            const machine::VirtualRegisterId id{static_cast<std::uint32_t>(fn.virtual_registers.size())};
            const auto start = Register::virtual_register(id, machine::i64);
            fn.virtual_registers.push_back(machine::i64);
            fn.virtual_register_classes.push_back(machine::VirtualRegisterClass::Integer);
            fn.virtual_register_assignments.push_back(std::nullopt);
            fn.rematerialized_immediates.push_back(std::nullopt);
            Instruction bias;
            bias.location = limit->location;
            bias.inline_site = limit->inline_site;
            bias.defs = {start};
            bias.uses = {initial};
            bias.operands = limit->operands;
            set_amount(bias, field);
            setup.emplace_back(&*entry, std::move(bias));
            set_amount(*limit, *extent + field);
            biased[bound.id] = biased[cursor.id] = biased[next.id] = true;
            phi->uses[first] = start;
            phi->operands[2 * first + 1] = machine::RegisterOperand{start};
            offset->value = 0;
            break;
        }
    }
    if (!setup.empty()) native::discard_debug_values(fn, biased);
    for (auto& [block, i] : setup) block->instructions.insert(block->instructions.end() - 1, std::move(i));
    return !setup.empty();
}

// Before allocation, a loop's pointer update, an add of an immediate to a
// base that a PHI defines and takes the sum from, where the block leaves
// the base dead and every reader after the add is a load or store that
// addresses memory from the base, makes those accesses address it from the
// sum instead (-fpeephole2), when one of them then reads the sum at an
// offset of zero or of minus the amount: the base then dies at the add,
// allocation gives the PHI, the base, and the sum one register, and
// index_updates make the add that access's writeback, as GCC's
// auto-inc-dec does.
bool rebase_updates(machine::Function& function) {
    const auto live = native::virtual_liveness(
        function, [](const Instruction& instruction) { return instruction.opcode == Opcode::Phi; });
    std::unordered_set<std::uint64_t> updates;
    const auto update = [](const Register& phi, const Register& incoming) {
        return (std::uint64_t{phi.id} << 32U) | incoming.id;
    };
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode != Opcode::Phi || !virtual_register(instruction.defs.front())) continue;
            for (const auto& incoming : instruction.uses) {
                if (virtual_register(incoming)) updates.insert(update(instruction.defs.front(), incoming));
            }
        }
    }
    bool changed = false;
    for (auto& block : function.blocks) {
        const auto& out = live.blocks[live.index(block.id)].out;
        auto& code = block.instructions;
        for (std::size_t index = 0; index < code.size(); ++index) {
            const auto& add = code[index];
            const auto opcode = decode_opcode(add.opcode);
            if (add.kind != machine::InstructionKind::Target ||
                (opcode != Opcode::AddImmediate && opcode != Opcode::SubImmediate) || add.defs.size() != 1 ||
                add.uses.size() != 1 || add.defs.front().mode.bits != 64 || !virtual_register(add.defs.front()) ||
                !virtual_register(add.uses.front()) || out.contains(add.uses.front().id) ||
                !updates.contains(update(add.uses.front(), add.defs.front()))) {
                continue;
            }
            const auto base = add.uses.front();
            const auto sum = add.defs.front();
            const auto magnitude = static_cast<std::int64_t>(std::get<machine::ImmediateOperand>(add.operands[1]).value);
            const auto amount = opcode == Opcode::AddImmediate ? magnitude : -magnitude;
            // The accesses after the add and their offsets from the sum.
            std::vector<std::pair<std::size_t, std::int64_t>> rebased;
            bool valid = true;
            bool indexes = false;
            for (auto at = index + 1; valid && at < code.size(); ++at) {
                const auto& instruction = code[at];
                if (std::none_of(instruction.uses.begin(), instruction.uses.end(),
                                 [&](const Register& use) { return use == base; }) &&
                    std::none_of(instruction.live_across_call.begin(), instruction.live_across_call.end(),
                                 [&](const Register& use) { return use == base; })) {
                    continue;
                }
                const auto form = instruction.kind == machine::InstructionKind::Target
                                      ? access_form(decode_opcode(instruction.opcode))
                                      : std::nullopt;
                const auto* address = form && instruction.operands.size() == form->first + 2
                                          ? std::get_if<machine::RegisterOperand>(&instruction.operands[form->first])
                                          : nullptr;
                const auto data_is_base = form && form->first == 1 &&
                                          std::get<machine::RegisterOperand>(instruction.operands[0]).value == base;
                if (!address || address->value != base || data_is_base || form->pair ||
                    !std::holds_alternative<machine::ImmediateOperand>(instruction.operands[form->first + 1])) {
                    valid = false;
                    break;
                }
                const auto offset = signed_immediate(instruction.operands[form->first + 1]) - amount;
                valid = reaches(offset, form->bytes);
                indexes = indexes || offset == 0 || offset == -amount;
                rebased.emplace_back(at, offset);
            }
            if (!valid || !indexes) continue;
            for (const auto& [at, offset] : rebased) {
                auto& access = code[at];
                const auto first = access_form(decode_opcode(access.opcode))->first;
                access.operands[first] = machine::RegisterOperand{sum};
                access.operands[first + 1] =
                    machine::ImmediateOperand{static_cast<std::uint64_t>(offset), 0, machine::i64, true};
                std::replace(access.uses.begin(), access.uses.end(), base, sum);
            }
            changed = true;
        }
    }
    return changed;
}

// After allocation, two loads or two stores that may form a pair
// (pairable) become one ldp, ldpsw, or stp (-fpeephole2): the later access
// moves up to the earlier one, or the earlier one down to the later, where
// it passes every instruction between; a load first moves up, a store
// down. Frame slots have their offsets from sp by now.
bool pair_accesses(machine::Function& function) {
    const Units units(function, true);
    return for_each_partner(function, units, 16,
                            [&](std::vector<Instruction>& code, std::size_t& index, std::size_t at,
                                const PairCandidate& first, const PairCandidate& second) {
        const auto low = std::min(first.place.offset, second.place.offset);
        const auto scaled = low / static_cast<std::int64_t>(first.bytes);
        if (scaled < -64 || scaled > 63) return false;
        const bool up = movable(units, code, at, second.place, index + 1, at);
        const bool down = movable(units, code, index, first.place, index + 1, at);
        if (!up && !down) return false;
        const bool ascending = second.place.offset > first.place.offset;
        auto merged = ascending ? paired(first, second, code[index], code[index])
                                : paired(second, first, code[at], code[index]);
        if (!first.load && !function.debug_states.empty()) {
            const auto address = address_operands(code[ascending ? at : index]);
            if (const auto* stack = std::get_if<machine::StackSlotOperand>(&address.front()))
                merged.debug_paired_store = stack->slot;
        }
        const bool hoist = up && (first.load || !down);
        code[hoist ? index : at] = std::move(merged);
        code.erase(code.begin() + static_cast<std::ptrdiff_t>(hoist ? at : index));
        if (!hoist) --index;
        return true;
    });
}

// Fold an immediate pointer update into a nearby access (-fpeephole2).
// An access at offset zero can post-index, and one at the update amount
// can pre-index. The backward search can move writeback across accesses
// that still reach their addresses from the updated base, including an
// access with writeback whose amount becomes part of the new update.
bool index_updates(machine::Function& function) {
    const Units units(function, true);
    std::unordered_map<unsigned, machine::Block*> by_id;
    for (auto& block : function.blocks) by_id.emplace(block.id.value, &block);
    std::optional<Dominance> dominance;
    // A writeback before a fork can replace the update at its join when
    // all intervening paths leave the register untouched and reconverge.
    const auto fork_before = [&](const machine::Block& join, unsigned base) -> machine::Block* {
        if (join.predecessors.size() < 2 || !function.labels.empty() || join.id == function.entry) return nullptr;
        if (!dominance) {
            for (unsigned i = 0; i < function.blocks.size(); ++i)
                if (function.blocks[i].id.value != i) return nullptr;
            dominance.emplace(function.blocks.size(), function.entry.value,
                [&](unsigned i) -> const auto& { return function.blocks[i].successors; },
                [&](unsigned i) -> const auto& { return function.blocks[i].predecessors; });
        }
        const auto root = dominance->immediate_dominator(join.id.value);
        if (!root) return nullptr;
        auto& fork = function.blocks[*root];
        if (fork.successors.size() < 2 || !fork.edge_programs.empty()) return nullptr;
        std::vector<machine::BlockId> pending = join.predecessors;
        std::unordered_set<unsigned> region;
        while (!pending.empty()) {
            const auto id = pending.back();
            pending.pop_back();
            if (id == fork.id || !region.insert(id.value).second) continue;
            if (id == join.id || !dominance->dominates(*root, id.value)) return nullptr;
            const auto& arm = function.blocks[id.value];
            if (!arm.edge_programs.empty() || std::ranges::any_of(arm.instructions, [&](const Instruction& i) {
                return i.kind == machine::InstructionKind::Call || touches(units, i, base);
            })) return nullptr;
            pending.insert(pending.end(), arm.predecessors.begin(), arm.predecessors.end());
        }
        const auto stays = [&](machine::BlockId id) { return id == join.id || region.contains(id.value); };
        if (!std::ranges::all_of(fork.successors, stays)) return nullptr;
        for (auto id : region)
            if (!std::ranges::all_of(function.blocks[id].successors, stays)) return nullptr;
        return &fork;
    };
    bool changed = false;
    for (auto& block : function.blocks) {
        // Continue a backward search across an unconditional, single-entry
        // edge, as between the accesses in a loop and its latch updates.
        machine::Block* previous = nullptr;
        if (block.predecessors.size() == 1 && block.id != function.entry &&
            std::ranges::none_of(function.labels, [&](const auto& label) { return label.block == block.id; })) {
            const auto pred = by_id.find(block.predecessors.front().value);
            if (pred != by_id.end() && pred->second != &block && pred->second->successors.size() == 1 &&
                pred->second->successors.front() == block.id && pred->second->edge_programs.empty() &&
                !pred->second->instructions.empty() &&
                pred->second->instructions.back().kind == machine::InstructionKind::Branch)
                previous = pred->second;
        }
        auto& code = block.instructions;
        for (std::size_t index = 0; index < code.size(); ++index) {
            const auto& add = code[index];
            const auto opcode = decode_opcode(add.opcode);
            if (add.kind != machine::InstructionKind::Target ||
                (opcode != Opcode::AddImmediate && opcode != Opcode::SubImmediate) || add.defs.size() != 1 ||
                add.uses.size() != 1 || add.defs.front().mode.bits != 64) {
                continue;
            }
            const auto magnitude = std::get<machine::ImmediateOperand>(add.operands[1]).value;
            const auto amount = opcode == Opcode::AddImmediate ? static_cast<std::int64_t>(magnitude)
                                                               : -static_cast<std::int64_t>(magnitude);
            const auto base = units(add.uses.front());
            if (!base || units(add.defs.front()) != base) continue;
            const auto writes_base = [](const Instruction& access, AccessForm form) {
                return access.operands.size() == form.first + 3;
            };
            const auto uses_base = [&](const Instruction& access) -> std::optional<AccessForm> {
                if (access.kind != machine::InstructionKind::Target || access.has_side_effects ||
                    !access.clobbers.empty()) {
                    return std::nullopt;
                }
                const auto form = access_form(decode_opcode(access.opcode));
                if (!form || (access.operands.size() != form->first + 2 &&
                              access.operands.size() != form->first + 3)) {
                    return std::nullopt;
                }
                const auto* address = std::get_if<machine::RegisterOperand>(&access.operands[form->first]);
                if (!address || !std::holds_alternative<machine::ImmediateOperand>(access.operands[form->first + 1]) ||
                    units(address->value) != base) {
                    return std::nullopt;
                }
                // Every data register differs from the base.
                const auto loads = form->first == 0;
                for (std::size_t item = 0; item < (form->pair ? 2U : 1U); ++item) {
                    const auto& data = loads ? access.defs[item]
                                             : std::get<machine::RegisterOperand>(access.operands[item]).value;
                    if (units(data) == base) return std::nullopt;
                }
                if (writes_base(access, *form) &&
                    (!std::holds_alternative<machine::ImmediateOperand>(access.operands.back()) ||
                     access.defs.empty() || units(access.defs.back()) != base)) {
                    return std::nullopt;
                }
                return form;
            };
            const auto fits_pair = [](std::int64_t offset, unsigned bytes) {
                const auto scale = static_cast<std::int64_t>(bytes / 2U);
                return offset % scale == 0 && offset / scale >= -64 && offset / scale <= 63;
            };
            const auto set_base = [](Instruction& access, AccessForm form, Register value) {
                auto& address = std::get<machine::RegisterOperand>(access.operands[form.first]).value;
                std::replace(access.uses.begin(), access.uses.end(), address, value);
                address = value;
            };
            // Both the offset and the update are relative to the base on entry.
            const auto merge = [&](Instruction& access, AccessForm form,
                                   std::int64_t offset, std::int64_t advance) {
                const bool fits = form.pair ? fits_pair(advance, form.bytes)
                                            : advance >= -256 && advance <= 255;
                if (!fits || (offset != 0 && offset != advance)) return false;
                access.operands[form.first + 1] =
                    machine::ImmediateOperand{static_cast<std::uint64_t>(offset), 0, machine::i64, true};
                const auto update =
                    machine::ImmediateOperand{static_cast<std::uint64_t>(advance), 0, machine::i64, true};
                if (writes_base(access, form)) {
                    access.operands.back() = update;
                    access.defs.back() = add.defs.front();
                } else {
                    access.operands.push_back(update);
                    access.defs.push_back(add.defs.front());
                }
                return true;
            };
            struct RebasedAccess {
                Instruction* instruction;
                AccessForm form;
                std::int64_t offset;
            };
            bool found = false;
            std::int64_t advance = amount;
            std::vector<RebasedAccess> rebased;
            const auto search_back = [&](auto& instructions, std::size_t end) {
                while (end > 0) {
                    auto& access = instructions[--end];
                    if (access.kind == machine::InstructionKind::Call) return false;
                    if (!touches(units, access, *base)) continue;
                    const auto form = uses_base(access);
                    if (!form) return false;
                    if (writes_base(access, *form)) advance += signed_immediate(access.operands.back());
                    const auto offset = signed_immediate(access.operands[form->first + 1]);
                    if ((found = merge(access, *form, offset, advance))) return false;
                    const auto displacement = offset - advance;
                    if (!(form->pair ? fits_pair(displacement, form->bytes)
                                     : reaches(displacement, form->bytes))) {
                        return false;
                    }
                    rebased.push_back({&access, *form, displacement});
                }
                return true;
            };
            if (search_back(code, index)) {
                auto* start = previous ? previous : fork_before(block, static_cast<unsigned>(*base));
                if (start) search_back(start->instructions, start->instructions.size());
            }
            if (found) {
                for (const auto& [access, form, offset] : rebased) {
                    set_base(*access, form, add.defs.front());
                    std::get<machine::ImmediateOperand>(access->operands[form.first + 1]).value =
                        static_cast<std::uint64_t>(offset);
                    if (writes_base(*access, form)) {
                        access->operands.pop_back();
                        access->defs.pop_back();
                    }
                }
            }
            for (auto at = index + 1; !found && at < code.size(); ++at) {
                auto& access = code[at];
                if (access.kind == machine::InstructionKind::Call) break;
                if (!touches(units, access, *base)) continue;
                if (const auto form = uses_base(access); form && !writes_base(access, *form)) {
                    const auto offset = signed_immediate(access.operands[form->first + 1]) + amount;
                    if ((found = merge(access, *form, offset, amount))) {
                        // It now reads the base before the add.
                        set_base(access, *form, add.uses.front());
                    }
                }
                break;
            }
            if (!found) continue;
            code.erase(code.begin() + static_cast<std::ptrdiff_t>(index));
            --index;
            changed = true;
        }
    }
    return changed;
}

enum class TestPlacement { Fallthrough, NestedEntry };

void copy_branch_test(machine::Function& function, machine::Block& from,
                      const machine::Block& tested) {
    from.instructions.pop_back();
    from.instructions.insert(from.instructions.end(),
                             tested.instructions.begin(), tested.instructions.end());
    from.successors = tested.successors;
    auto& predecessors = function.blocks[tested.id.value].predecessors;
    if (const auto found = std::ranges::find(predecessors, from.id);
        found != predecessors.end()) predecessors.erase(found);
    for (const auto target : from.successors)
        function.blocks[target.value].predecessors.push_back(from.id);
}

// A jump to a block that only compares and branches takes a copy of that
// test where the copy can fall through to one of its targets, as the jump
// into a loop whose test the layout put at its bottom: the copy is one
// instruction longer and runs one fewer.
bool duplicate_tests(machine::Function& function, TestPlacement placement) {
    const bool nested_entry = placement == TestPlacement::NestedEntry;
    std::vector<std::optional<machine::BlockId>> following;
    if (nested_entry) {
        following.resize(function.blocks.size());
        for (std::size_t i = 1; i < function.layout.size(); ++i)
            following[function.layout[i - 1].value] = function.layout[i];
    }
    std::vector<unsigned> depths;
    bool changed = false;
    for (std::size_t index = 0; index + 1 < function.layout.size(); ++index) {
        auto& from = function.blocks[function.layout[index].value];
        if (from.instructions.empty() || from.instructions.back().kind != machine::InstructionKind::Branch) {
            continue;
        }
        const auto tested_id = std::get<machine::BlockOperand>(from.instructions.back().operands.front()).target;
        const auto& tested = function.blocks[tested_id.value];
        if (tested_id == from.id || tested.instructions.empty() || tested.instructions.size() > 2 ||
            tested.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
            !std::all_of(tested.instructions.begin(), tested.instructions.end() - 1, flag_comparison)) {
            continue;
        }
        const auto next = function.layout[index + 1];
        const auto& targets = tested.successors;
        if (targets.size() != 2 || targets[0] == targets[1] || next == tested_id ||
            std::find(targets.begin(), targets.end(), tested_id) != targets.end()) {
            continue;
        }
        const bool separate = std::ranges::find(targets, next) == targets.end();
        if (separate != nested_entry) continue;
        if (nested_entry) {
            const auto direct = following[tested_id.value];
            if (tested.instructions.size() != 1 || !direct ||
                std::ranges::find(targets, *direct) == targets.end()) continue;
            // Reserve the extra word for repeated entries to a deeper loop.
            if (depths.empty()) depths = native::loop_depths(function);
            if (!depths[from.id.value] || depths[tested_id.value] <= depths[from.id.value]) continue;
        }
        copy_branch_test(function, from, tested);
        // Without a fallthrough the clone costs at most the old B plus
        // the test. Branch directly to the original layout's fallthrough.
        if (nested_entry) {
            auto& ops = from.instructions.back().operands;
            if (std::get<machine::BlockOperand>(ops.back()).target == following[tested_id.value]) {
                std::get<machine::ImmediateOperand>(ops[ops.size() - 3]).value ^= 1U;
                std::swap(ops[ops.size() - 2], ops.back());
                std::swap(from.successors[0], from.successors[1]);
            }
        }
        changed = true;
    }
    return changed;
}

using Stage = native::MachineStage;
constexpr native::MachinePassInfo pass_infos[] = {
    {Pass::PropagateCopies, Stage::Canonicalization, "propagate-copies"},
    {Pass::EliminateRedundantExtensions, Stage::InstructionCombining, "eliminate-redundant-extensions"},
    {Pass::EliminateRedundantExpressions, Stage::Canonicalization, "eliminate-redundant-expressions"},
    {Pass::EliminateRedundantLoads, Stage::Canonicalization, "eliminate-redundant-loads"},
    {Pass::ReuseComparisonFlags, Stage::InstructionCombining, "reuse-comparison-flags"},
    {Pass::EliminateDeadDefinitions, Stage::Canonicalization, "eliminate-dead-machine-values"},
    {Pass::FormJumpTables, Stage::ControlFlow, "form-jump-tables"},
    {Pass::HoistLoopConstants, Stage::InstructionCombining, "hoist-loop-constants"},
    {Pass::CopyRotatingPhis, Stage::Scheduling, "copy-rotating-phis"},
    {Pass::RebaseUpdates, Stage::InstructionCombining, "rebase-updates"},
    {Pass::ClusterAccesses, Stage::Scheduling, "cluster-accesses"},
    {Pass::FormCopiedConstants, Stage::InstructionCombining, "form-copied-constants"},
    {Pass::FoldExtendedRegisters, Stage::InstructionCombining, "fold-extended-registers"},
    {Pass::ShortenCallArguments, Stage::Scheduling, "shorten-call-arguments"},
    {Pass::ScheduleValues, Stage::Scheduling, "schedule-values"},
};

Register clone_register(machine::Function& function, const Register& like) {
    const machine::VirtualRegisterId id{static_cast<std::uint32_t>(function.virtual_registers.size())};
    function.virtual_registers.push_back(like.mode);
    function.virtual_register_classes.push_back(function.virtual_register_classes[like.id]);
    function.virtual_register_assignments.push_back(std::nullopt);
    function.rematerialized_immediates.push_back(std::nullopt);
    return Register::virtual_register(id, like.mode);
}

// A constant that one instruction forms costs no more than a copy of it.
// Form it where a copy or the edge of a PHI reads it, so that it need not
// live from another block or across a call for that.
bool form_copied_constants(machine::Function& function) {
    const auto constant = [](const Instruction& instruction) {
        if (instruction.opcode != Opcode::MovImmediate || instruction.patch ||
            instruction.defs.size() != 1 || !virtual_register(instruction.defs.front())) return false;
        return constant_instructions(std::get<machine::ImmediateOperand>(instruction.operands.front()).value,
                                     instruction.defs.front().mode.bits > 32 ? 64 : 32) == 1;
    };
    struct Definition {
        unsigned count{};
        std::optional<machine::Operand> value;
    };
    std::vector<Definition> definitions(function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& def : instruction.defs)
                if (virtual_register(def)) ++definitions[def.id].count;
            if (constant(instruction)) definitions[instruction.defs.front().id].value = instruction.operands.front();
        }
    }
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& copy : block.instructions) {
            if (!plain_copy(copy) || copy.patch || !virtual_register(copy.uses.front())) continue;
            const auto& source = definitions[copy.uses.front().id];
            const auto to = copy.defs.front();
            if (source.count != 1 || !source.value || to.mode != copy.uses.front().mode ||
                to.mode != function.virtual_registers[copy.uses.front().id] ||
                (virtual_register(to) ? function.virtual_register_classes[to.id] !=
                     function.virtual_register_classes[copy.uses.front().id] : to.id >= stack_pointer)) continue;
            copy.kind = machine::InstructionKind::Target;
            copy.opcode = machine_opcode(Opcode::MovImmediate);
            copy.operands = {*source.value};
            copy.uses.clear();
            changed = true;
        }
    }
    native::PhiConstantPolicy policy;
    policy.is_constant = constant;
    policy.is_phi = [](const Instruction& instruction) { return instruction.opcode == Opcode::Phi; };
    policy.clone_register = clone_register;
    changed |= native::rematerialize_phi_constants(function, policy);
    if (changed) (void)eliminate_dead_definitions(function);
    return changed;
}

// Move one independent register operation to the entry's call setup if
// it frees a live input to use its incoming ABI register. The result
// takes that input's place across calls on every path to the return.
bool shorten_call_arguments(machine::Function& function) {
    if (!function.labels.empty()) return false;
    using Kind = machine::InstructionKind;
    auto& entry = function.blocks[function.entry.value];
    auto& code = entry.instructions;
    const auto call = std::ranges::find(code, Kind::Call, &Instruction::kind);
    if (call == code.end() || !call->direct_callee || call->patch || call->tail_transfer) return false;
    auto setup = call;
    while (setup != code.begin()) {
        const auto copy = std::prev(setup);
        if (!plain_copy(*copy) || copy->patch || copy->frame_effect ||
            !copy->clobbers.empty() || virtual_register(copy->defs.front())) break;
        setup = copy;
    }
    if (setup == call) return false;

    struct ValueUses {
        std::optional<Register> incoming;
        unsigned definitions{};
        std::ptrdiff_t after_setup{};
    };
    std::vector<ValueUses> values(function.virtual_registers.size());
    const auto count_reads = [&](const Instruction& i, int delta) {
        for (const auto* regs : {&i.uses, &i.live_across_call})
            for (const auto r : *regs)
                if (virtual_register(r)) values[r.id].after_setup += delta;
    };
    machine::for_each_instruction(function, [&](const Instruction& i) {
        for (const auto r : i.defs)
            if (virtual_register(r)) ++values[r.id].definitions;
        count_reads(i, 1);
    });
    for (auto i = code.begin(); i != call; ++i) {
        count_reads(*i, -1);
        if (i < setup && plain_copy(*i) && virtual_register(i->defs.front()) &&
            i->uses.front().kind == machine::RegisterKind::Physical) {
            values[i->defs.front().id].incoming = i->uses.front();
        }
    }
    const auto frees_argument = [&](Register value) {
        const auto incoming = *values[value.id].incoming;
        return values[value.id].after_setup == 1 &&
               std::any_of(setup, call, [&](const Instruction& i) {
                   return i.defs.front() == incoming && i.uses.front() == value;
               }) && std::ranges::find(call->uses, incoming) != call->uses.end() &&
               std::ranges::any_of(call->clobbers, [&](Register r) { return r.id == incoming.id; });
    };

    // A straight-line continuation or the arms of a branch can reach
    // a common return. Require each arm to reach it in one step.
    for (auto& tail : function.blocks) {
        if (tail.instructions.empty() || tail.instructions.back().kind != Kind::Return) continue;
        if (tail.id != entry.id && (entry.successors.empty() ||
            !std::ranges::all_of(entry.successors, [&](machine::BlockId id) {
                if (id == tail.id) return true;
                if (id == entry.id) return false;
                const auto& arm = function.blocks[id.value];
                return arm.successors.size() == 1 && arm.successors.front() == tail.id &&
                       !arm.instructions.empty() && arm.instructions.back().kind == Kind::Branch;
            }))) continue;
        if (tail.id != entry.id && (code.back().kind != Kind::Branch &&
                                    code.back().kind != Kind::ConditionalBranch)) continue;

        auto& rest = tail.instructions;
        const auto first = tail.id == entry.id ? std::next(call) : rest.begin();
        for (auto op = first; op != rest.end(); ++op) {
            if (op->kind != Kind::Target || op->defs.size() != 1 || op->uses.size() != 2 ||
                op->patch || op->local_program || op->has_side_effects || op->may_trap ||
                !op->clobbers.empty() || !virtual_register(op->defs.front()) ||
                !std::ranges::all_of(op->uses, virtual_register)) continue;
            switch (decode_opcode(op->opcode)) {
            case Opcode::Add: case Opcode::Sub: case Opcode::And:
            case Opcode::Orr: case Opcode::Eor: break;
            default: continue;
            }
            const auto available = [&](Register value) {
                const auto& usage = values[value.id];
                return usage.definitions == 1 && usage.incoming;
            };
            if (values[op->defs.front().id].definitions != 1 ||
                !std::ranges::all_of(op->uses, available) ||
                !std::ranges::any_of(op->uses, frees_argument)) continue;
            auto moved = std::move(*op);
            moved.debug_state = setup->debug_state;
            if (tail.id == entry.id) {
                *op = std::move(moved);
                std::rotate(setup, op, std::next(op));
            } else {
                rest.erase(op);
                code.insert(setup, std::move(moved));
            }
            return true;
        }
    }
    return false;
}

} // namespace

bool clustered_load(const machine::Function& function, const machine::Block& block, std::size_t index) {
    const Units units(function, false);
    const auto& code = block.instructions;
    const auto load = pair_candidate(units, code[index]);
    if (!load) return false;
    const auto joined = [&](std::size_t other) {
        const auto neighbor = pair_candidate(units, code[other]);
        return neighbor && pairable(*load, *neighbor);
    };
    return (index && joined(index - 1)) || (index + 1 < code.size() && joined(index + 1));
}

std::span<const native::MachinePassInfo> selected_passes() { return pass_infos; }

// If a loop returns its next state in the same fixed register as an
// argument, finish the other reads of the old state before computing that
// argument. The old state, the argument and the result can then share it.
void prefer_call_recurrences(machine::Function& function,
                             std::unordered_map<std::uint32_t, std::vector<native::RankedEndpoint>>& endpoints) {
    if (!function.labels.empty()) return;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        if (code.empty() || code.front().opcode != Opcode::Phi) continue;
        for (auto call = code.begin(); call != code.end(); ++call) {
            if (call->kind != machine::InstructionKind::Call || !call->direct_callee ||
                call->patch || call->defs.size() != 1 || std::next(call) == code.end()) continue;
            const auto abi_reg = call->defs.front();
            if (virtual_register(abi_reg) || abi_reg.id >= stack_pointer || abi_reg.mode.bits != 32 ||
                std::ranges::find(call->uses, abi_reg) == call->uses.end()) continue;
            const auto& capture = *std::next(call);
            if (!plain_copy(capture) || capture.patch || capture.frame_effect ||
                !capture.clobbers.empty() || capture.uses.front() != abi_reg ||
                !virtual_register(capture.defs.front()) || capture.defs.front().mode != abi_reg.mode) continue;
            const auto result = capture.defs.front();
            const auto phi = std::find_if(code.begin(), call, [&](const Instruction& i) {
                return i.opcode == Opcode::Phi && i.defs.front().mode == result.mode &&
                       std::ranges::find(i.uses, result) != i.uses.end();
            });
            if (phi == call) continue;
            const auto state = phi->defs.front();

            auto first = call;
            auto argument = call;
            while (first != code.begin()) {
                const auto copy = std::prev(first);
                if (!plain_copy(*copy) || copy->patch || copy->frame_effect ||
                    !copy->clobbers.empty() || virtual_register(copy->defs.front())) break;
                first = copy;
                if (first->defs.front() == abi_reg) argument = first;
            }
            if (argument == call || !virtual_register(argument->uses.front())) continue;
            const auto value = argument->uses.front();
            const auto producer = std::find_if(std::next(phi), first, [&](const Instruction& i) {
                return i.defs.size() == 1 && i.defs.front() == value;
            });
            if (producer == first || producer->kind != machine::InstructionKind::Target ||
                !(reads_word_operands(*producer) || producer->opcode == Opcode::Ubfx ||
                  producer->opcode == Opcode::Sbfx || producer->opcode == Opcode::LsrImmediate) ||
                producer->uses.size() != 1 || producer->uses.front() != state || producer->patch ||
                producer->has_side_effects || producer->may_trap || !producer->clobbers.empty()) continue;
            const auto reads = [](const Instruction& i, Register r) {
                return std::ranges::find(i.uses, r) != i.uses.end();
            };
            if (std::any_of(std::next(producer), first, [&](const Instruction& i) {
                    return reads(i, value) || i.patch || i.local_program ||
                           i.has_side_effects || i.kind == machine::InstructionKind::Call;
                }) || !std::any_of(std::next(producer), first, [&](const Instruction& i) {
                    return reads(i, state);
                })) continue;

            std::rotate(producer, std::next(producer), first);
            const native::RankedEndpoint endpoint{static_cast<std::uint16_t>(abi_reg.id), 3, true};
            endpoints[state.id].push_back(endpoint);
            endpoints[result.id].push_back(endpoint);
        }
    }
}

unsigned optimize_selected(machine::Function& function, const hir::Module& module,
                       const Subtarget& subtarget, const CompilerOptions& options,
                       const native::RegisterFile& file, const native::CallPreservation& own,
                       const native::MachinePassObserver& observer, const ResultWidth& callee_width) {
    const auto count_colors = [&](std::size_t index) {
        return static_cast<unsigned>(std::ranges::count_if(file.classes[index].order,
            [&](const auto& candidate) { return !file.reserved.contains(candidate.first); }));
    };
    const std::pair colors{count_colors(0), count_colors(1)};
    unsigned result_width = 64;
    native::MachineFunctionPassManager passes;
    passes.add(pass_infos[0], [&](machine::Function& target) {
        return options.cprop_registers && propagate_copies(target);
    });
    passes.add(pass_infos[1], [&](machine::Function& target) {
        if (!options.machine_combine) return false;
        const auto* division_tune = options.div_by_constant && options.register_allocation &&
            options.optimize_for == OptimizationGoal::Speed ? &subtarget : nullptr;
        const bool known = eliminate_redundant_extensions(target, callee_width, result_width, division_tune);
        bool narrowed_extract = false;
        const bool unused = discard_unused_extensions(target, narrowed_extract);
        if (narrowed_extract) {
            (void)eliminate_redundant_extensions(target, callee_width, result_width, nullptr);
        }
        if (!known && !unused && !narrowed_extract) return false;
        // An extension that became a copy of its own width propagates.
        if (options.cprop_registers) (void)propagate_copies(target);
        return true;
    });
    passes.add(pass_infos[2], [&](machine::Function& target) {
        if (!options.machine_cse) return false;
        // Merged operands make their users equal in turn.
        bool changed = false;
        for (int round = 0; round < 4; ++round) {
            if (!native::eliminate_redundant_expressions(target, redundant_candidate)) break;
            changed = true;
        }
        return changed;
    });
    passes.add(pass_infos[3], [&](machine::Function& target) {
        return options.machine_load_cse && native::eliminate_redundant_loads(target, plain_load);
    });
    passes.add(pass_infos[4], [&](machine::Function& target) {
        return options.machine_combine && reuse_comparison_flags(target);
    });
    passes.add(pass_infos[5], [&](machine::Function& target) {
        if (!options.machine_dce) return false;
        const bool fields = options.machine_combine && fold_shifted_fields(target);
        const bool products = options.machine_combine && reuse_shifted_products(target);
        const bool size_goal = options.optimize_for == OptimizationGoal::Size ||
                               options.optimize_for == OptimizationGoal::MinimumSize;
        const bool negations = options.machine_combine && fold_negations(target, subtarget, options.optimize_for);
        const bool dead = eliminate_dead_definitions(target);
        const auto strategy = options.optimize_for == OptimizationGoal::Speed &&
            options.schedule_insns && options.schedule_insns2 ? range_select(subtarget) : RangeSelect::Separate;
        const bool shared = options.machine_combine && share_range_flags(target, strategy);
        const bool flags_folded = options.machine_combine && fold_arithmetic_flags(target);
        const auto strict = resolved_bool(options, "m.strict-align");
        const bool packed = options.tree_slp_vectorize && options.machine_combine &&
            (options.optimize_for == OptimizationGoal::Speed || (size_goal && !strict)) &&
            subtarget.has_feature("simd") &&
            options.floating_environment.behavior == floating::ExceptionBehavior::Ignore &&
            pack_lanes(target, {subtarget, colors.second, strict, size_goal});
        if ((options.machine_combine && !strict && store_packed_lanes(target)) || packed) {
            (void)eliminate_dead_definitions(target);
            return true;
        }
        return dead || shared || flags_folded || negations || products || fields;
    });
    // After dead values leave the ladder's blocks holding only their tests.
    passes.add(pass_infos[6], [&](machine::Function& target) {
        return form_jump_tables(target, module, subtarget, options);
    });
    passes.add(pass_infos[7], [&](machine::Function& target) {
        if (!options.move_loop_invariants || !options.register_allocation) return false;
        const bool hoisted = hoist_constants(target, options, subtarget, colors, file, own);
        return (options.machine_combine && fold_boolean_selects(target)) || hoisted;
    });
    passes.add(pass_infos[8], [&](machine::Function& target) {
        if (!options.schedule_insns || !options.register_allocation) return false;
        return native::copy_rotating_phis(
            target, [](const Instruction& instruction) { return instruction.opcode == Opcode::Phi; }, clone_register);
    });
    passes.add(pass_infos[9], [&](machine::Function& target) {
        if (!options.peephole2 || !options.register_allocation) return false;
        const bool biased = options.optimize_for == OptimizationGoal::Speed && bias_field_cursors(target);
        return rebase_updates(target) || biased;
    });
    passes.add(pass_infos[10], [&](machine::Function& target) {
        return options.schedule_insns && options.peephole2 && options.register_allocation &&
               cluster_accesses(target, options.optimize_for == OptimizationGoal::Speed);
    });
    passes.add(pass_infos[11], [&](machine::Function& target) {
        return options.rematerialize && options.register_allocation && form_copied_constants(target);
    });
    passes.add(pass_infos[12], [&](machine::Function& target) {
        return options.machine_combine && fold_register_operands(target);
    });
    passes.add(pass_infos[13], [&](machine::Function& target) {
        return options.optimize_for == OptimizationGoal::Speed && options.schedule_insns &&
               options.register_allocation && options.cprop_registers &&
               shorten_call_arguments(target);
    });
    passes.add(pass_infos[14], [&](machine::Function& target) {
        return options.optimize_for == OptimizationGoal::Speed && options.schedule_insns &&
               options.register_allocation && schedule_values(target, subtarget, file, own);
    });
    (void)passes.run(function, observer);
    return result_width;
}

// The base of a three-lane transfer can be advanced in place if its
// physical register dies here. Require a local write as well, so private
// clobber summaries and fully custom calling conventions remain valid.
static void select_lane_writeback(machine::Function& function) {
    std::optional<native::MachineLiveness> live;
    const Units units(function, true);
    const auto phi = [](const Instruction& i) { return i.opcode == Opcode::Phi; };
    for (auto& block : function.blocks) {
        if (std::ranges::none_of(block.instructions, [](const Instruction& i) {
            return i.opcode == Opcode::VectorLoadThree;
        })) continue;
        if (!live) live = native::unit_liveness(function, zero_register + 1, phi, true);
        native::walk_liveness(block, live->blocks[live->index(block.id)], units, phi,
            [&](std::size_t at, const native::LiveSet&, const native::LiveSet& after) {
                auto& insn = block.instructions[at];
                if (insn.opcode != Opcode::VectorLoadThree) return;
                const auto base = insn.uses[0];
                const auto unit = units(base);
                if (!unit || after.contains(*unit)) return;
                for (auto j = at; j-- != 0;) {
                    const auto& prev = block.instructions[j];
                    const auto writes = [&](Register r) { return units(r) == unit; };
                    if (std::ranges::any_of(prev.clobbers, writes)) break;
                    if (!std::ranges::any_of(prev.defs, writes)) continue;
                    if (prev.kind == machine::InstructionKind::Target && !phi(prev) &&
                        std::ranges::find(prev.defs, base) != prev.defs.end())
                        insn.defs[1] = base;
                    break;
                }
            });
    }
}

// A conditional transfer needs one word if either edge falls through, and
// two otherwise. Moving a block changes three adjacencies. Preserve every
// existing fallthrough (a conditional may use its other arm) and gain one.
static void improve_fallthroughs(machine::Function& function, bool speed) {
    if (function.layout.size() < 3 || !function.labels.empty()) return;
    using Order = std::list<machine::BlockId>;
    Order order(function.layout.begin(), function.layout.end());
    std::vector<Order::iterator> positions(function.blocks.size(), order.end());
    for (auto it = order.begin(); it != order.end(); ++it) positions[it->value] = it;
    const auto successor = [&](Order::iterator from, Order::iterator to) {
        if (from == order.end() || to == order.end()) return false;
        const auto& edges = function.blocks[from->value].successors;
        return std::ranges::find(edges, *to) != edges.end();
    };
    const auto explicit_exit = [&](Order::iterator it) {
        const auto& block = function.blocks[it->value];
        if (block.instructions.empty()) return false;
        const auto kind = block.instructions.back().kind;
        return kind == machine::InstructionKind::Branch || kind == machine::InstructionKind::ConditionalBranch ||
               block.successors.empty();
    };
    const auto move_before = [&](Order::iterator item, Order::iterator dest) {
        if (item == order.begin() || dest == order.begin() || item == dest || std::next(item) == dest) return false;
        const auto before_item = std::prev(item);
        const auto after_item = std::next(item);
        const auto before_dest = std::prev(dest);
        if (!explicit_exit(before_item) || !explicit_exit(item) || !explicit_exit(before_dest)) return false;
        if ((successor(before_item, item) && !successor(before_item, after_item)) ||
            (successor(item, after_item) && !successor(item, dest)) ||
            (successor(before_dest, dest) && !successor(before_dest, item))) return false;
        order.splice(dest, order, item);
        return true;
    };
    for (const auto& block : function.blocks) {
        const auto at = positions[block.id.value];
        if (at == order.end() || !explicit_exit(at) || successor(at, std::next(at))) continue;
        for (const auto id : block.successors) {
            const auto target = positions[id.value];
            if (target != order.end() && at != target && (move_before(at, target) || move_before(target, std::next(at)))) break;
        }
    }

    // Give a detached two-block loop a falling-through entry. Its test
    // stays at the latch and a copy guards the new entry. A group test that
    // fits in one or two words repays the one saved jump on every entry.
    if (speed) for (auto& incoming : function.blocks) {
        const auto entry = positions[incoming.id.value];
        if (entry == order.end() || incoming.successors.size() != 1 ||
            incoming.instructions.empty() ||
            incoming.instructions.back().kind != machine::InstructionKind::Branch ||
            incoming.instructions.back().patch) continue;
        const auto header = positions[incoming.successors.front().value];
        if (header == order.end() || header == order.begin() || header == entry) continue;
        const auto body = std::prev(header);
        const auto next = std::next(entry);
        if (body == order.begin() || body == entry || next == body ||
            !explicit_exit(std::prev(body)) || successor(std::prev(body), body)) continue;
        const auto& work = function.blocks[body->value];
        const auto& test = function.blocks[header->value];
        if (test.predecessors.size() != 2 || work.predecessors.size() != 1 ||
            work.predecessors.front() != *header || work.successors.size() != 1 ||
            work.successors.front() != *header || test.successors.size() != 2 ||
            !successor(header, body) || successor(header, header) || successor(header, entry) ||
            test.instructions.empty() || test.instructions.size() > 2 ||
            test.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
            test.instructions.back().patch ||
            !std::all_of(test.instructions.begin(), test.instructions.end() - 1,
                [](const Instruction& i) { return !i.patch && flag_comparison(i); }) ||
            test.cold != incoming.cold || work.cold != incoming.cold) continue;
        const auto after = std::next(header);
        if (successor(header, after) && !successor(header, next)) continue;
        order.splice(next, order, body, after);
        copy_branch_test(function, incoming, test);
    }

    // A stranded conditional exit can fall through into the next loop
    // if the loop's entry test precedes its body. Copy the test onto the
    // back edge so both entry and iteration keep one conditional transfer.
    if (speed) for (const auto& incoming : function.blocks) {
        const auto entry = positions[incoming.id.value];
        if (entry == order.end() || incoming.instructions.empty() ||
            incoming.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
            incoming.instructions.back().patch || !incoming.edge_programs.empty()) continue;
        const auto next = std::next(entry);
        if (successor(entry, next)) continue;
        for (const auto id : incoming.successors) {
            const auto header = positions[id.value];
            if (header == order.end() || header == order.begin()) continue;
            const auto exit = std::next(header);
            const auto& test = function.blocks[id.value];
            if (test.successors.size() != 2 || !successor(header, exit) ||
                !test.edge_programs.empty() || test.instructions.empty() || test.instructions.size() > 2 ||
                test.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
                std::ranges::any_of(test.instructions, [](const Instruction& i) {
                    return i.patch || i.local_program;
                }) || !std::all_of(test.instructions.begin(), test.instructions.end() - 1,
                    [](const Instruction& i) { return flag_comparison(i) && !i.may_trap; })) continue;
            const auto start = test.successors.front() == *exit ? test.successors.back() : test.successors.front();
            const auto body = positions[start.value];
            if (body == order.end() || body == order.begin() ||
                !explicit_exit(std::prev(body)) || successor(std::prev(body), body)) continue;
            auto at = body;
            auto pred = id;
            while (at != header && at != order.end()) {
                const auto& block = function.blocks[at->value];
                const auto following = std::next(at);
                if (block.predecessors.size() != 1 || block.predecessors.front() != pred ||
                    block.successors.size() != 1 || !successor(at, following) ||
                    !block.edge_programs.empty() || block.instructions.empty() ||
                    block.instructions.back().kind != machine::InstructionKind::Branch ||
                    block.instructions.back().patch) break;
                pred = *at;
                at = following;
            }
            if (at != header || pred == id) continue;
            auto end = std::next(exit);
            while (successor(std::prev(end), end)) ++end;
            if (!explicit_exit(std::prev(end)) || std::any_of(body, end, [&](machine::BlockId bb) {
                    return bb == incoming.id || (next != order.end() && bb == *next) ||
                           function.blocks[bb.value].cold != incoming.cold;
                })) continue;
            order.splice(exit, order, body, header);
            order.splice(next, order, header, end);
            copy_branch_test(function, function.blocks[pred.value], test);
            break;
        }
    }

    // A two-exit loop can lay out its entry, header, body, latch, and exit
    // in that order if the latch takes a copy of a single-instruction
    // header test. That test replaces the entry's jump and leaves each
    // iteration's path length unchanged. Carry along the exit's existing
    // fallthroughs so the rotation never creates a jump outside the loop.
    if (speed) for (auto& latch : function.blocks) {
        const auto at = positions[latch.id.value];
        if (at == order.end() || at == order.begin() || latch.predecessors.size() != 1 ||
            latch.successors.size() != 1 || latch.instructions.empty() ||
            latch.instructions.back().kind != machine::InstructionKind::Branch) continue;
        const auto header = positions[latch.successors.front().value];
        if (header == order.end() || std::next(at) != header) continue;
        const auto body = std::next(header);
        if (body == order.end() || *body != latch.predecessors.front()) continue;
        const auto exit = std::next(body);
        if (exit == order.end()) continue;
        const auto& test = function.blocks[header->value];
        const auto& work = function.blocks[body->value];
        if (test.predecessors.size() != 2 || test.successors.size() != 2 ||
            test.instructions.size() != 1 ||
            test.instructions.front().kind != machine::InstructionKind::ConditionalBranch ||
            !successor(header, body) || !successor(header, exit) ||
            work.predecessors.size() != 1 || work.predecessors.front() != *header ||
            work.successors.size() != 2 ||
            work.instructions.empty() ||
            work.instructions.back().kind != machine::InstructionKind::ConditionalBranch ||
            !successor(body, at) || !successor(body, exit)) continue;
        const auto entry_id = test.predecessors.front() == latch.id
            ? test.predecessors.back() : test.predecessors.front();
        const auto entry = positions[entry_id.value];
        const auto& incoming = function.blocks[entry_id.value];
        if (entry == order.end() || incoming.successors.size() != 1 ||
            incoming.instructions.empty() ||
            incoming.instructions.back().kind != machine::InstructionKind::Branch ||
            entry == exit) continue;
        auto end = std::next(exit);
        while (successor(std::prev(end), end)) ++end;
        if (std::any_of(at, end, [&](machine::BlockId id) {
                return function.blocks[id.value].cold != incoming.cold;
            })) continue;
        // The entry can itself end the run when this loop is nested.
        // Detach it if its predecessor can fall through to its other arm.
        if (std::next(entry) == end) {
            const auto prior = std::prev(entry);
            const auto& code = function.blocks[prior->value].instructions;
            if (!successor(prior, end) || function.blocks[end->value].cold != incoming.cold ||
                code.empty() || code.back().kind != machine::InstructionKind::ConditionalBranch) continue;
            order.splice(header, order, entry);
        }
        order.splice(exit, order, at);
        if (const auto next = std::next(entry); next != header)
            order.splice(next, order, header, end);
        copy_branch_test(function, latch, test);
    }
    function.layout.assign(order.begin(), order.end());
}

void reuse_integer_flags(machine::Function& fn) {
    using Effect = native::FlagEffect;
    const auto effect = [](const Instruction& i) {
        const auto op = decode_opcode(i.opcode);
        if (i.kind == machine::InstructionKind::Return) return Effect::Preserve;
        if (i.kind == machine::InstructionKind::Branch ||
            i.kind == machine::InstructionKind::ConditionalBranch ||
            op == Opcode::BCond || op == Opcode::Cbz || op == Opcode::Cbnz ||
            op == Opcode::Tbz || op == Opcode::Tbnz || op == Opcode::B)
            return i.defs.empty() && i.clobbers.empty() && i.kind != machine::InstructionKind::Call
                ? Effect::Transfer : Effect::Barrier;
        if (i.kind != machine::InstructionKind::Target || op == Opcode::LocalLabel) return Effect::Barrier;
        if (flag_comparison(i)) {
            switch (op) {
            case Opcode::Cmp: case Opcode::CmpImmediate: return Effect::Compare;
            case Opcode::Cmn: case Opcode::CmnImmediate:
            case Opcode::Tst: case Opcode::TstImmediate: return Effect::Test;
            default: return Effect::Barrier;
            }
        }
        return writes_flags(i) ? Effect::Barrier : Effect::Preserve;
    };
    const auto rewrite = [](Instruction& i, native::FlagRelation) {
        const auto index = i.opcode == Opcode::BCond ? std::optional<std::size_t>{0} : condition_operand(i);
        if (!index) return false;
        const auto c = condition_at(i, *index);
        if (c == Condition::Mi || c == Condition::Pl || c == Condition::Vs || c == Condition::Vc)
            return false;
        set_condition(i, *index, swapped(c));
        return true;
    };
    native::reuse_flags(fn, {flags_register(), Opcode::DebugAnchor, effect, rewrite});
}

// Track equality of the low words until a fixed call can prove a
// redundant copy's upper-half clearing write dead.
static void elide_word_call_copies(machine::Block& block) {
    std::array<unsigned, stack_pointer> values;
    std::array<Instruction*, stack_pointer> clearing{};
    unsigned next_value = stack_pointer;
    std::iota(values.begin(), values.end(), 0U);
    const auto forget = [&](Register r) {
        if (r.id >= stack_pointer) return;
        values[r.id] = next_value++;
        clearing[r.id] = nullptr;
    };
    for (auto& instruction : block.instructions) {
        if (instruction.patch || instruction.frame_effect || instruction.local_program ||
            instruction.opcode == Opcode::LocalLabel) {
            std::iota(values.begin(), values.end(), next_value);
            next_value += stack_pointer;
            clearing.fill(nullptr);
            continue;
        }
        if (plain_copy(instruction) && instruction.clobbers.empty()) {
            const auto to = instruction.defs.front();
            const auto from = instruction.uses.front();
            if (to.id < stack_pointer && from.id < stack_pointer &&
                to.mode.bits <= 32 && from.mode.bits <= 32) {
                if (to.id == from.id) continue;
                if (values[to.id] == values[from.id]) {
                    if (!clearing[to.id]) clearing[to.id] = &instruction;
                    else instruction.uses.front() = to;
                }
                values[to.id] = values[from.id];
                continue;
            }
        }
        const bool direct_call = instruction.kind == machine::InstructionKind::Call && instruction.direct_callee;
        const bool word_reads = direct_call || reads_word_operands(instruction);
        for (const auto use : instruction.uses) {
            if (use.id < stack_pointer && (!word_reads || use.mode.bits > 32)) clearing[use.id] = nullptr;
        }
        if (direct_call) {
            for (const auto clobber : instruction.clobbers) {
                if (clobber.id >= stack_pointer || clobber.mode.bits != 64) continue;
                auto* copy = clearing[clobber.id];
                const bool live_across = std::ranges::any_of(instruction.live_across_call,
                    [&](Register r) { return r.id == clobber.id; });
                if (copy && !live_across) copy->uses.front() = copy->defs.front();
            }
        }
        for (const auto def : instruction.defs) forget(def);
        for (const auto clobber : instruction.clobbers) forget(clobber);
    }
}

void elide_redundant_copies(machine::Function& function) {
    for (auto& block : function.blocks) elide_word_call_copies(block);
    // W and X share an id. A W write invalidates the X value, but a
    // same-register copy already emits nothing, whatever its width.
    const auto full_copy = [](const Instruction& i) {
        if (!plain_copy(i) || !i.clobbers.empty()) return false;
        const auto to = i.defs.front();
        const auto from = i.uses.front();
        return to.id == from.id || (to.id < stack_pointer && from.id < stack_pointer &&
                                    to.mode == machine::i64 && from.mode == machine::i64);
    };
    const auto barrier = [](const Instruction& i) {
        return i.kind == machine::InstructionKind::Call || i.opcode == Opcode::Builtin ||
               i.opcode == Opcode::LocalLabel;
    };
    native::elide_redundant_physical_copies(function, stack_pointer, full_copy, barrier);
}

// A word ALU operation can read the source of a preceding copy directly
// when it overwrites the copy or the copied value dies here. For a scaled
// address, both the copy and the consumer must read the full X register.
static void bypass_word_copies(machine::Function& fn, const Units& units, bool speed) {
    std::optional<native::MachineLiveness> live;
    for (auto& block : fn.blocks) {
        auto& code = block.instructions;
        for (std::size_t at = 1; at < code.size(); ++at) {
            const auto& copy = code[at - 1];
            auto& op = code[at];
            if (!plain_copy(copy) || op.patch || copy.patch || copy.frame_effect || !copy.clobbers.empty())
                continue;
            const bool address = speed && op.opcode == Opcode::AddShifted && op.defs.size() == 1 &&
                op.defs[0].mode.bits == 64 && copy.defs[0].mode.bits == 64;
            if (!address && !reads_word_operands(op)) continue;
            const auto dest = units(copy.defs[0]), source = units(copy.uses[0]);
            if (!dest || !source || *dest >= stack_pointer || *source >= stack_pointer ||
                dest == source) continue;
            if (units(op.defs[0]) != dest) {
                const auto reads_dest = [&](const Register& reg) { return units(reg) == dest; };
                if (!std::ranges::any_of(op.uses, reads_dest)) continue;
                const auto end = code.end();
                const auto next = std::find_if(code.begin() + static_cast<std::ptrdiff_t>(at + 1),
                    end, [&](const Instruction& later) {
                        return std::ranges::any_of(later.uses, reads_dest) ||
                               std::ranges::any_of(later.defs, reads_dest) ||
                               std::ranges::any_of(later.clobbers, reads_dest);
                    });
                if (next != end) {
                    if (std::ranges::any_of(next->uses, reads_dest)) continue;
                } else {
                    if (!live) live = native::unit_liveness(fn, zero_register + 1,
                        [](const Instruction&) { return false; }, true);
                    if (live->blocks[live->index(block.id)].out.contains(*dest)) continue;
                }
            }
            for (auto& use : op.uses)
                if (units(use) == dest) use = copy.uses[0];
            for (auto& operand : op.operands)
                if (auto* reg = std::get_if<machine::RegisterOperand>(&operand); reg && units(reg->value) == dest)
                    reg->value = copy.uses[0];
            code.erase(code.begin() + static_cast<std::ptrdiff_t>(at - 1));
            --at;
        }
    }
}

// Use the equality known on a CMP edge in its register transfers. A SUB
// at a successor entry can also use the compare itself as its producer.
static void fold_compare_edges(machine::Function& fn, const Units& units, const CompilerOptions& options) {
    if (!fn.labels.empty()) return;
    std::unordered_map<unsigned, machine::Block*> blocks;
    for (auto& block : fn.blocks) blocks.emplace(block.id.value, &block);
    std::optional<native::MachineLiveness> live;
    for (auto& block : fn.blocks) {
        auto& code = block.instructions;
        if (code.size() < 2 || block.successors.size() != 2 || block.successors[0] == block.successors[1] || !block.edge_programs.empty()) continue;
        auto& cmp = code[code.size() - 2];
        auto& branch = code.back();
        if (cmp.opcode != Opcode::Cmp || cmp.patch || cmp.operands.size() != 2 || cmp.uses.size() != 2 ||
            branch.kind != machine::InstructionKind::ConditionalBranch || !condition_operand(branch)) continue;
        const auto a = units(cmp.uses[0]), b = units(cmp.uses[1]);
        if (!a || !b || *a >= stack_pointer || *b >= stack_pointer || a == b) continue;
        const auto width = cmp.uses[0].mode.bits;
        const auto condition = condition_at(branch, 0);
        for (std::size_t edge = 0; edge < 2; ++edge) {
            const auto id = std::get<machine::BlockOperand>(branch.operands[edge + 1]).target;
            auto& next = *blocks.at(id.value);
            if (next.predecessors.size() != 1 || next.instructions.empty() || id == fn.entry || id == block.id)
                continue;
            const auto& first = next.instructions.front();
            // Orient an equality test so a subsequent ordering test of
            // the same pair can use its flags across the unequal edge.
            if (options.machine_combine && options.optimize_for == OptimizationGoal::Speed &&
                (edge ? invert(condition) : condition) == Condition::Ne &&
                first.opcode == Opcode::Cmp && !first.patch && first.uses.size() == 2 &&
                first.uses[0] == cmp.uses[1] && first.uses[1] == cmp.uses[0] &&
                first.operands.size() == 2 && first.operands[0] == cmp.operands[1] &&
                first.operands[1] == cmp.operands[0]) {
                if (!live) live = native::unit_liveness(fn, zero_register + 1,
                    [](const Instruction&) { return false; }, true);
                if (!live->blocks[live->index(block.id)].out.contains(flags)) {
                    std::swap(cmp.uses[0], cmp.uses[1]);
                    std::swap(cmp.operands[0], cmp.operands[1]);
                    break;
                }
            }
            if (options.cprop_registers && width == 64 && (edge ? invert(condition) : condition) == Condition::Eq &&
                plain_copy(first) && !first.patch && !first.frame_effect && first.clobbers.empty() &&
                first.defs[0].mode.bits == 64 && first.uses[0].mode.bits == 64) {
                const auto dest = units(first.defs[0]), src = units(first.uses[0]);
                if ((dest == a && src == b) || (dest == b && src == a)) {
                    next.instructions.erase(next.instructions.begin());
                    live.reset();
                }
                continue;
            }
            if (!options.machine_combine || first.opcode != Opcode::Sub || first.patch || first.operands.size() != 2 ||
                first.uses.size() != 2 || first.defs.size() != 1 || first.defs[0].mode.bits != width ||
                (width != 32 && width != 64)) continue;
            const auto dest = units(first.defs[0]);
            if (!dest || *dest >= stack_pointer) continue;
            const auto x = units(first.uses[0]), y = units(first.uses[1]);
            const bool reversed = x == b && y == a;
            if ((!reversed && (x != a || y != b)) || (reversed &&
                (condition == Condition::Mi || condition == Condition::Pl ||
                 condition == Condition::Vs || condition == Condition::Vc))) continue;
            if (!live) live = native::unit_liveness(fn, zero_register + 1,
                [](const Instruction&) { return false; }, true);
            const auto other = std::get<machine::BlockOperand>(branch.operands[2 - edge]).target;
            if (live->blocks[live->index(other)].in.contains(*dest) ||
                (reversed && live->blocks[live->index(block.id)].out.contains(flags))) continue;
            if (reversed) set_condition(branch, 0, swapped(condition));
            cmp.opcode = machine_opcode(Opcode::Subs);
            cmp.uses = first.uses;
            cmp.operands = first.operands;
            cmp.defs.insert(cmp.defs.begin(), first.defs.front());
            next.instructions.erase(next.instructions.begin());
            live.reset();
            break;
        }
    }
}

// Copy propagation and flag reuse can expose a test against zero
// after selection. The branch can test the register if NZCV dies here.
static void fold_zero_branches(machine::Function& function, const Subtarget& subtarget, bool speed) {
    const auto profitable = [&](std::string_view test, std::string_view branch) {
        const auto fused = find_instruction_cost(subtarget.target(), test);
        const auto compare = find_instruction_cost(subtarget.target(), "cmp");
        const auto jump = find_instruction_cost(subtarget.target(), branch);
        return fused && compare && jump && subtarget.has_instruction(*fused) &&
               (!speed || subtarget.latency(*fused) <= subtarget.latency(*compare) + subtarget.latency(*jump));
    };
    const bool use_cbz = profitable("cbz", "b.eq");
    const bool use_cbnz = profitable("cbnz", "b.ne");
    const Units units(function, true);
    std::optional<native::MachineLiveness> live;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        if (code.size() < 2) continue;
        const auto& cmp = code[code.size() - 2];
        auto& branch = code.back();
        if (cmp.patch || cmp.operands.size() != 2 ||
            branch.kind != machine::InstructionKind::ConditionalBranch ||
            branch.patch || !condition_operand(branch)) continue;
        const auto condition = condition_at(branch, 0);
        if (condition != Condition::Eq && condition != Condition::Ne) continue;
        Register other;
        if (cmp.opcode == Opcode::CmpImmediate) {
            if (!(condition == Condition::Eq ? use_cbz : use_cbnz) ||
                cmp.uses.size() != 1 || cmp.defs.size() != 1 ||
                cmp.defs.front() != flags_register() || cmp.has_side_effects || !cmp.clobbers.empty() ||
                std::get<machine::ImmediateOperand>(cmp.operands[1]).value != 0) continue;
            other = cmp.uses.front();
            const auto tested = units(other);
            if (!tested || *tested >= stack_pointer ||
                (other.mode.bits != 32 && other.mode.bits != 64)) continue;
        } else if (cmp.opcode == Opcode::TstImmediate) {
            if (code.size() < 3) continue;
            const auto& init = code[code.size() - 3];
            if (init.patch || init.defs.size() != 1) continue;
            // Both signed and unsigned loads extend zero to zero.
            // CBZ on W observes precisely what the width mask would test.
            const auto mask = std::get<machine::ImmediateOperand>(cmp.operands[1]).value;
            if (cmp.uses.size() != 1 || cmp.uses.front() != init.defs.front() ||
                !(((init.opcode == Opcode::LoadU16 || init.opcode == Opcode::LoadS16) && mask == 0xffff) ||
                  ((init.opcode == Opcode::LoadU8 || init.opcode == Opcode::LoadS8) && mask == 0xff))) continue;
            other = cmp.uses.front();
        } else {
            if (code.size() < 3) continue;
            const auto& init = code[code.size() - 3];
            if (init.patch || init.defs.size() != 1 ||
                init.opcode != Opcode::MovImmediate || init.operands.empty() ||
                !std::holds_alternative<machine::ImmediateOperand>(init.operands.front()) ||
                std::get<machine::ImmediateOperand>(init.operands.front()).value != 0 ||
                cmp.opcode != Opcode::Cmp || cmp.uses.size() != 2 ||
                cmp.uses[0].mode.bits != cmp.uses[1].mode.bits) continue;
            const auto zero = units(init.defs.front());
            if (!zero || *zero >= stack_pointer) continue;
            const auto side = std::ranges::find_if(cmp.uses, [&](Register reg) {
                return units(reg) == zero;
            });
            if (side == cmp.uses.end()) continue;
            other = cmp.uses[side == cmp.uses.begin() ? 1 : 0];
            const auto tested = units(other);
            if (!tested || *tested >= stack_pointer || *tested == *zero ||
                (other.mode.bits != 32 && other.mode.bits != 64)) continue;
        }
        if (!live) live = native::unit_liveness(function, zero_register + 1,
            [](const Instruction&) { return false; }, true);
        if (live->blocks[live->index(block.id)].out.contains(flags)) continue;
        branch.condition_predicate = machine_opcode(Opcode::BranchZero);
        branch.operands[0] = machine::RegisterOperand{other};
        branch.operands.insert(branch.operands.begin() + 1,
            machine::ImmediateOperand{static_cast<unsigned>(condition == Condition::Ne), 0, machine::i64});
        branch.uses = {other};
        code.erase(code.end() - 2);
    }
}

// Copying a join's test into a predecessor can put the branch next to
// the CSET that supplied its PHI. Only cross plain copies, including
// width changes that coalesced into the very same register.
void fold_condition_branches(machine::Function& function) {
    const Units units(function, true);
    std::optional<native::MachineLiveness> live;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        if (code.size() < 3 || !block.edge_programs.empty()) continue;
        auto& branch = code.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch ||
            branch.condition_predicate.empty() || branch.uses.size() != 1 ||
            !branch.live_across_call.empty()) continue;
        const auto reg = units(branch.uses.front());
        if (!reg || *reg >= stack_pointer) continue;
        const auto transparent = [&](const Instruction& i) {
            if (!plain_copy(i) || i.patch || i.frame_effect || i.local_program || !i.clobbers.empty() ||
                !i.live_across_call.empty() || writes_flags(i)) return false;
            const bool reads = units(i.uses.front()) == reg;
            const bool writes = units(i.defs.front()) == reg;
            return reads == writes;
        };
        auto set = code.end() - 2;
        while (set != code.begin() && transparent(*set)) --set;
        if (set == code.begin() || set->opcode != Opcode::Cset || set->patch ||
            set->defs.size() != 1 || units(set->defs.front()) != reg ||
            !set->clobbers.empty() || !set->live_across_call.empty() || set->has_side_effects ||
            !flag_comparison(*std::prev(set)) || std::prev(set)->patch) continue;
        if (!live) {
            live = native::compute_liveness(function, zero_register + 1, units,
                [](const Instruction& i) { return i.opcode == Opcode::Phi; }, /*include_call_inputs=*/true);
        }
        if (live->blocks[live->index(block.id)].out.contains(*reg) ||
            !branch_on_flags(branch, condition_at(*set, 0))) continue;
        // Drop the coalesced copies of the dead value with its definition.
        const auto index = static_cast<std::size_t>(set - code.begin());
        const auto end = code.end() - 1;
        code.erase(std::remove_if(set, end, [&](const Instruction& i) {
            return units(i.defs.front()) == reg;
        }), end);
        native::end_register_locations(function, block.id, index, *reg, &*live);
    }
}

void optimize_allocated(machine::Function& function, const CompilerOptions& options,
                        const Subtarget& subtarget) {
    if (options.peephole2 && options.register_allocation) {
        select_lane_writeback(function);
        (void)pair_accesses(function);
        (void)index_updates(function);
    }
    if (options.register_allocation) {
        const Units units(function, true);
        if (options.cprop_registers)
            bypass_word_copies(function, units, options.optimize_for == OptimizationGoal::Speed);
        if (options.cprop_registers || options.machine_combine) fold_compare_edges(function, units, options);
    }
    if (!options.reorder_blocks || !options.register_allocation) return;
    (void)thread_jumps(function);
    (void)native::schedule_block_layout(function, options.optimize_for, [&](machine::BlockId block) {
        return std::any_of(function.labels.begin(), function.labels.end(),
                           [&](const machine::Function::LocalLabel& label) { return label.block == block; });
    });
    const bool speed = options.optimize_for == OptimizationGoal::Speed;
    if (speed) (void)duplicate_tests(function, TestPlacement::Fallthrough);
    improve_fallthroughs(function, speed);
    if (speed) (void)duplicate_tests(function, TestPlacement::NestedEntry);
    if (options.compare_branch_fusion) {
        fold_zero_branches(function, subtarget, speed);
        if (options.machine_combine) fold_condition_branches(function);
    }
}

} // namespace cross::aarch64
