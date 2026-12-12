// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/frame_cfi.hpp"
#include "backend/native/debug_info.hpp"

#include <algorithm>

namespace cross::native {

CfiState FrameCfi::entry() const {
    return {stack_pointer_, entry_offset_, entry_offset_, std::nullopt, {}};
}

CfiState FrameCfi::after(CfiState state,
                         const machine::FrameEffect& effect) const {
    const auto distance = [&](unsigned reg) {
        return state.frame_register && state.frame_register->first == reg
            ? state.frame_register->second : state.stack_offset;
    };
    const auto base = number_(effect.base);
    const auto adjust = [&] { state.stack_offset -= effect.stack_delta; };
    const auto forget = [&](unsigned reg) {
        std::erase_if(state.saves, [&](const auto& save) { return save.first == reg; });
    };
    switch (effect.operation) {
    case machine::FrameOperation::AdjustStack:
        adjust();
        break;
    case machine::FrameOperation::CopyBase: {
        // The CFA follows the copy, so it never rests on a register that is
        // about to be reloaded.
        const auto destination = number_(*effect.destination);
        if (destination == stack_pointer_) {
            state.stack_offset = distance(base);
        } else {
            state.frame_register = std::pair{destination, distance(base)};
        }
        if (state.cfa_register == base) {
            state.cfa_register = destination;
            state.anchor_home.reset();
        }
        break;
    }
    case machine::FrameOperation::Save:
        if (effect.update == machine::FrameUpdate::BeforeMemory) adjust();
        for (const auto& transfer : effect.transfers) {
            const auto reg = number_(transfer.reg);
            forget(reg);
            state.saves.emplace_back(reg, transfer.offset - distance(base));
        }
        if (effect.update == machine::FrameUpdate::AfterMemory) adjust();
        break;
    case machine::FrameOperation::Restore:
        if (effect.update == machine::FrameUpdate::BeforeMemory) adjust();
        for (const auto& transfer : effect.transfers) {
            const auto reg = number_(transfer.reg);
            forget(reg);
            if (state.cfa_register == reg) state.cfa_register = stack_pointer_;
            if (state.frame_register && state.frame_register->first == reg)
                state.frame_register.reset();
        }
        if (effect.update == machine::FrameUpdate::AfterMemory) adjust();
        break;
    }
    state.cfa_offset = distance(state.cfa_register);
    return state;
}

namespace {

template <typename Emit>
void describe_changes(const CfiState& current, const CfiState& target, Emit emit) {
    using enum machine::FrameUnwindKind;
    if (target.anchor_home != current.anchor_home ||
        ((target.anchor_home || target.cfa_register != current.cfa_register) &&
         target.cfa_offset != current.cfa_offset)) {
        emit({Cfa, target.cfa_register, target.cfa_offset, target.anchor_home});
    } else if (target.cfa_register != current.cfa_register) {
        emit({CfaRegister, target.cfa_register});
    } else if (target.cfa_offset != current.cfa_offset) {
        emit({CfaOffset, 0, target.cfa_offset});
    }
    for (const auto& save : target.saves) {
        if (std::find(current.saves.begin(), current.saves.end(), save) ==
            current.saves.end()) {
            emit({Offset, save.first, save.second});
        }
    }
    for (const auto& save : current.saves) {
        if (std::none_of(target.saves.begin(), target.saves.end(),
                         [&](const auto& kept) { return kept.first == save.first; })) {
            emit({Restore, save.first});
        }
    }
}

} // namespace

std::vector<machine::FrameUnwindRecord>
FrameCfi::changes(const CfiState& current, const CfiState& target) {
    std::vector<machine::FrameUnwindRecord> records;
    describe_changes(current, target, [&](machine::FrameUnwindRecord record) {
        records.push_back(record);
    });
    return records;
}

void FrameCfi::emit(std::ostream& output,
                    const machine::FrameUnwindRecord& record) const {
    if (!directives_) return;
    using enum machine::FrameUnwindKind;
    switch (record.kind) {
    case Cfa:
        if (record.anchor_home) {
            const auto [reg, displacement] = *record.anchor_home;
            const auto bytes = indirect_cfa_expression(reg, displacement, record.offset);
            // DW_CFA_def_cfa_expression followed by a small expression block.
            output << ".cfi_escape 15, " << bytes.size();
            for (auto byte : bytes) output << ", " << static_cast<unsigned>(byte);
            output << '\n';
        } else {
            output << ".cfi_def_cfa " << spelling_(record.reg) << ", " << record.offset << '\n';
        }
        break;
    case CfaRegister:
        output << ".cfi_def_cfa_register " << spelling_(record.reg) << '\n';
        break;
    case CfaOffset:
        output << ".cfi_def_cfa_offset " << record.offset << '\n';
        break;
    case Offset:
        output << ".cfi_offset " << spelling_(record.reg) << ", " << record.offset << '\n';
        break;
    case Restore:
        output << ".cfi_restore " << spelling_(record.reg) << '\n';
        break;
    case Undefined:
        undefined(output, record.reg);
        break;
    case SehPush:
        output << ".seh_pushreg " << spelling_(record.reg) << '\n';
        break;
    case SehAllocate:
        output << ".seh_stackalloc " << record.offset << '\n';
        break;
    case SehFrame:
        output << ".seh_setframe " << spelling_(record.reg) << ", " << record.offset << '\n';
        break;
    case SehSave:
    case SehSaveXmm:
        output << (record.kind == SehSave ? ".seh_savereg " : ".seh_savexmm ")
               << spelling_(record.reg) << ", " << record.offset << '\n';
        break;
    case SehEndPrologue:
        output << ".seh_endprologue\n";
        break;
    }
}

void FrameCfi::apply(CfiState& state, const machine::FrameUnwindRecord& record) {
    using enum machine::FrameUnwindKind;
    switch (record.kind) {
    case Cfa:
        state.cfa_register = record.reg;
        state.cfa_offset = record.offset;
        state.anchor_home = record.anchor_home;
        break;
    case CfaRegister:
        state.cfa_register = record.reg;
        break;
    case CfaOffset:
        state.cfa_offset = record.offset;
        break;
    case Offset:
    case Restore:
        std::erase_if(state.saves, [&](const auto& save) { return save.first == record.reg; });
        if (record.kind == Offset) state.saves.emplace_back(record.reg, record.offset);
        break;
    default:
        break;
    }
}

void FrameCfi::replay(CfiState& state, const machine::FrameUnwindRecord& record) const {
    using enum machine::FrameUnwindKind;
    apply(state, record);
    if (record.kind == CfaRegister && record.reg != stack_pointer_)
        state.frame_register = std::pair{record.reg, state.cfa_offset};
    if (record.kind == Restore && state.frame_register && state.frame_register->first == record.reg)
        state.frame_register.reset();
}

void FrameCfi::transition(std::ostream& output, CfiState& current,
                          const CfiState& target) const {
    describe_changes(current, target, [&](const machine::FrameUnwindRecord& record) {
        emit(output, record);
    });
    current = target;
}

void FrameCfi::undefined(std::ostream& output, unsigned reg) const {
    output << ".cfi_undefined " << spelling_(reg) << '\n';
}

} // namespace cross::native
