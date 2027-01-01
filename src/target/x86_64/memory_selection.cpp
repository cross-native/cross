// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/integer_forms.hpp"
#include "target/x86_64/jump_tables.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/simd_selection.hpp"
#include "target/x86_64/symbols.hpp"
#include "target/x86_64/vector_forms.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <utility>

namespace cross::x86_64 {

void SimdSelection::scalar_frame_access(bool load) {
    const auto data = load ? value_.defs.front() : value_.uses.front();
    const auto bits = data.mode.bits;
    const auto& address = value_.operands.front();
    if (floating(data)) {
        const auto reg = color(data).value_or(xmm(0, bits));
        if (load) {
            form(float_move(bits), {address}, r(reg));
            store_float(data, reg);
        } else {
            load_float(data, reg);
            form(float_move(bits), {r(reg)}, address);
        }
    } else {
        const auto reg = color(data).value_or(gpr("rax", bits));
        if (load) {
            form(bits < 32 ? extension(bits, 32, false) : integer_move(bits),
                 {address}, r(view(reg, std::max<unsigned>(bits, 32))));
            store_integer(data, reg);
        } else {
            load_integer(data, reg);
            form(integer_move(bits), {r(reg)}, address);
        }
    }
}

void SimdSelection::scalar_access(Diagnostics& diagnostics) {
    const auto op = value_.opcode;
    const auto rax = gpr("rax", 64);
    const auto rdx = gpr("rdx", 64);
    const auto rcx = gpr("rcx", 64);
    if (op == Op::SextLoad || op == Op::ZextLoad) {
        const auto target = value_.defs.front();
        const auto dest = color(target).value_or(rax);
        const auto bits = static_cast<unsigned>(std::get<machine::ImmediateOperand>(value_.operands.back()).value);
        const bool sign = op == Op::SextLoad;
        const unsigned width = sign && target.mode.bits == 64 ? 64 : 32;
        const auto* local = std::get_if<machine::StackSlotOperand>(&value_.operands.front());
        if (local) {
            form(extension(bits, width, sign), {*local}, r(view(dest, width)));
        } else {
            const auto addr = folded_address(1);
            auto& load = form(extension(bits, width, sign), {
                machine::FrameAddressOperand{addr.base, static_cast<std::int32_t>(addr.displacement.value)}},
                r(view(dest, width)));
            if (addr.index) {
                load.uses.push_back(*addr.index);
                load.operands.insert(load.operands.begin() + 1, {r(*addr.index), addr.scale});
            }
        }
        store_integer(target, dest);
        return;
    }
    if (op == Op::FixedLoad || op == Op::FixedStore) {
        const bool read = op == Op::FixedLoad;
        const auto& operand = std::get<machine::StackSlotOperand>(value_.operands.front());
        const auto& local = function_.stack_slots[operand.slot.value];
        const auto* hard = local.hard_register ? machine_register_view(*local.hard_register) : nullptr;
        if (!hard) {
            diagnostics.error(value_.location, "fixed-register operation has no physical location");
            return;
        }
        const auto value = read ? value_.defs.front() : value_.uses.front();
        const auto reg = Reg::physical_register({hard->storage_id}, value.mode);
        if (hard->register_class == RegisterClass::simd) {
            if (value.mode.bits <= 128) {
                if (read) store_float(value, reg);
                else load_float(value, reg);
            } else {
                const auto move = value.mode.bits == 256 ? Op::ScalarVmovdqu : Op::ScalarVmovdqu64;
                if (read) form(move, {r(reg)}, slot(value, value.mode.bits));
                else form(move, {slot(value, value.mode.bits)}, r(reg));
            }
        } else if (read) {
            store_integer_pair(value, reg, rdx);
        } else {
            load_integer_pair(value, reg, rdx);
        }
        return;
    }
    const bool pointer = op == Op::PointerLoad || op == Op::PointerStore ||
                         op == Op::FpointerLoad || op == Op::FpointerStore;
    if (op == Op::Store && value_.uses.empty()) {
        const auto& home = std::get<machine::StackSlotOperand>(value_.operands.front());
        form(integer_move(home.mode.bits), {value_.operands.back()}, home);
        return;
    }
    const bool read = op == Op::Load || op == Op::Fload || op == Op::PointerLoad || op == Op::FpointerLoad;
    const bool fp = op == Op::Fload || op == Op::Fstore || op == Op::FpointerLoad || op == Op::FpointerStore;
    const auto reg = read ? value_.defs.front() : value_.uses.back();
    const auto bits = reg.mode.bits;
    Operand address = value_.operands.front();
    if (pointer) {
        const auto base = std::get<machine::RegisterOperand>(address).value;
        const auto work = fp || constrained_ ? color(base).value_or(rax) : rax;
        load_integer(base, work);
        address = machine::FrameAddressOperand{work, static_cast<std::int32_t>(pointer_displacement(value_, read ? 1U : 2U))};
    }
    if (fp) {
        const auto width = pointer ? bits : std::get<machine::StackSlotOperand>(address).mode.bits;
        if (pointer && bits == 80) {
            const Operand home = slot(reg, 80);
            form(Op::SimdFldt, {read ? address : home}).defs = {st(0)};
            auto& pop = form(Op::SimdFstpt, {}, read ? home : address);
            pop.uses.push_back(st(0));
            pop.clobbers = {st(0)};
        } else {
            const auto work = bits != 128 ? color(reg).value_or(xmm(0, bits)) : xmm(0, bits);
            if (read) {
                form(float_move(width), {address}, r(work));
                store_float(reg, work);
            } else {
                load_float(reg, work);
                form(float_move(width), {r(work)}, address);
            }
        }
        return;
    }
    const auto width = pointer ? bits : std::get<machine::StackSlotOperand>(address).mode.bits;
    if ((!pointer || constrained_) && width <= 64) {
        const auto work = color(reg).value_or(rax);
        if (read) {
            form(width < 32 ? extension(width, 32, false) : integer_move(width), {address},
                 r(view(work, std::max<unsigned>(width, 32))));
            store_integer(reg, work);
            return;
        }
        load_integer(reg, work);
        form(integer_move(width), {r(view(work, width))}, address);
        return;
    }
    const auto low = pointer ? rdx : rax;
    const auto high = pointer ? rcx : rdx;
    if (read) {
        if (width == 128) {
            form(Op::SimdMovq, {address}, r(low));
            form(Op::SimdMovq, {offset_address(address, 8, 64)}, r(high));
        } else {
            form(width < 32 ? extension(width, 32, false) : integer_move(width), {address},
                 r(view(low, std::max<unsigned>(width, 32))));
        }
        store_integer_pair(reg, low, high);
    } else {
        load_integer_pair(reg, low, high);
        form(integer_move(std::min<unsigned>(width, 64)), {r(view(low, std::min<unsigned>(width, 64)))}, address);
        if (width == 128) form(Op::SimdMovq, {r(high)}, offset_address(address, 8, 64));
    }
}

SimdSelection::Operand SimdSelection::boundary_address(std::size_t i, Reg scratch, std::optional<Reg> avoid) {
    const auto& base = value_.operands[i];
    const auto offset = std::get<machine::ImmediateOperand>(value_.operands[i + 1]).value;
    const bool home = std::get<machine::ImmediateOperand>(value_.operands[i + 2]).value != 0;
    if (const auto* pointer = std::get_if<machine::RegisterOperand>(&base)) {
        if (home) return slot(pointer->value, 8, static_cast<unsigned>(offset));
        if (avoid == scratch) scratch = gpr("r10", 64);
        const auto reg = color(pointer->value);
        if (!reg || avoid == reg) {
            load_integer(pointer->value, scratch);
        } else {
            scratch = *reg;
        }
        return machine::FrameAddressOperand{scratch, static_cast<std::int32_t>(offset)};
    }
    return offset_address(base, static_cast<unsigned>(offset), 8);
}

void SimdSelection::byte_slice(Op op, const RegisterView& view, std::initializer_list<Operand> from,
                Operand to) {
    auto& inst = form(op, from, std::move(to));
    inst.operands.push_back(imm(machine_register_view_id(&view)->value));
}

void SimdSelection::extend_abi_register(const RegisterView& view, unsigned bits, AbiExtensionKind extension) {
    if (extension == AbiExtensionKind::None || bits == 0 || bits >= 64 ||
        view.register_class != RegisterClass::integer) return;
    const bool sign = extension == AbiExtensionKind::Sign;
    const auto word = gpr(view.storage_name, 64);
    const auto dword = SimdSelection::view(word, 32);
    if (view.bit_offset && bits == 8) {
        byte_slice(sign ? Op::ScalarMovsblHigh : Op::ScalarMovzblHigh,
                   view, {r(SimdSelection::view(word, 8))}, r(dword));
        if (sign) form(Op::SimdMovslq, {r(dword)}, r(word));
    } else if (bits == 8 || bits == 16 || bits == 32) {
        const auto extend = bits == 8 ? (sign ? Op::SimdMovsbq : Op::FrameMovzbl) :
                            bits == 16 ? (sign ? Op::SimdMovswq : Op::SimdMovzwl) :
                                         (sign ? Op::SimdMovslq : Op::SimdMovl);
        form(extend, {r(SimdSelection::view(word, bits))}, r(sign ? word : dword));
    } else {
        wide_form(Op::SimdShlq, {imm(64 - bits)}, r(word), true);
        wide_form(sign ? Op::SimdSarq : Op::SimdShrq, {imm(64 - bits)}, r(word), true);
    }
}

void SimdSelection::abi_piece(Operand address, const RegisterView& endpoint, unsigned bits, bool read,
               std::optional<Reg> scratch) {
    const auto bytes = (bits + 7U) / 8U;
    const auto storage = Reg::physical_register({endpoint.storage_id}, mode(bits));
    const auto transfer = [&](Op opcode, Reg reg) {
        if (read) form(opcode, {address}, r(reg));
        else form(opcode, {r(reg)}, address);
    };
    if (endpoint.register_class == RegisterClass::x87) {
        if (read) form(Op::SimdFldt, {address}).defs = {st(0)};
        else {
            auto& pop = form(Op::SimdFstpt, {}, address);
            pop.uses.push_back(st(0));
            pop.clobbers = {st(0)};
        }
        return;
    }
    if (endpoint.register_class == RegisterClass::mask) {
        transfer(by_lane(bits, Op::ScalarKmovb, Op::ScalarKmovw, Op::ScalarKmovd, Op::ScalarKmovq), storage);
        return;
    }
    if (endpoint.register_class == RegisterClass::simd) {
        if (bytes < 4) {
            const auto temp = gpr("rax", 32);
            const auto lane = SimdSelection::view(storage, 32);
            if (read) {
                form(bytes == 1 ? Op::FrameMovzbl : Op::SimdMovzwl, {address}, r(temp));
                form(Op::SimdMovd, {r(temp)}, r(lane));
            } else {
                form(Op::SimdMovd, {r(lane)}, r(temp));
                form(integer_move(bytes * 8U), {r(SimdSelection::view(temp, bytes * 8U))}, address);
            }
            return;
        }
        const bool high = endpoint.storage_id >= 32;
        const auto op = bytes >= 64 ? Op::ScalarVmovdqu64 : bytes >= 32 ?
            (high ? Op::ScalarVmovdqu64 : Op::ScalarVmovdqu) : bytes >= 16 ?
            (high ? Op::ScalarVmovdqu64 : Op::ScalarMovdqu) : bytes >= 8 ?
            (high ? Op::ScalarVmovsd : Op::SimdMovq) : (high ? Op::ScalarVmovss : Op::SimdMovd);
        const auto width = bytes >= 64 ? 512 : bytes >= 32 ? 256 : bytes >= 16 ? 128 : bytes >= 8 ? 64 : 32;
        transfer(op, SimdSelection::view(storage, static_cast<unsigned>(width)));
        return;
    }
    if (endpoint.bit_offset && bytes == 1) {
        const auto byte = r(SimdSelection::view(storage, 8));
        if (read) byte_slice(Op::ScalarMovbHigh, endpoint, {address}, byte);
        else byte_slice(Op::ScalarMovbHigh, endpoint, {byte}, address);
        return;
    }
    if (std::has_single_bit(bytes)) {
        // Load whole dwords, unless a high-byte piece shares the register.
        const bool widen = read && bytes < 4 &&
            (bytes == 2 || !(high_byte_storages(function_) >> endpoint.storage_id & 1U));
        const auto move = !widen ? integer_move(bytes * 8U) : bytes == 2 ? Op::SimdMovzwl : Op::FrameMovzbl;
        transfer(move, SimdSelection::view(storage, widen ? 32U : bytes * 8U));
        return;
    }
    const auto word = SimdSelection::view(storage, 64);
    if (!read) {
        for (unsigned offset = 0; offset < bytes;) {
            const auto width = std::bit_floor(bytes - offset) * 8U;
            form(integer_move(width), {r(SimdSelection::view(word, width))},
                 offset_address(address, offset, width));
            offset += width / 8;
            if (offset != bytes) wide_form(Op::SimdShrq, {imm(width)}, r(word), true);
        }
        return;
    }
    const auto load_chunk = [&](unsigned offset, unsigned size, Reg reg) {
        form(size == 4 ? Op::SimdMovl : size == 2 ? Op::SimdMovzwl : Op::FrameMovzbl,
             {offset_address(address, offset, size * 8)}, r(SimdSelection::view(reg, 32)));
    };
    const auto first = 1U << std::countr_zero(bytes);
    auto remaining = bytes - first;
    load_chunk(remaining, first, word);
    while (remaining != 0) {
        const auto chunk = 1U << std::countr_zero(remaining);
        if (!scratch && chunk == 4) {
            for (; remaining != 0; --remaining) {
                wide_form(Op::SimdShlq, {imm(8)}, r(word), true);
                form(Op::SimdMovb, {offset_address(address, remaining - 1, 8)},
                     r(SimdSelection::view(word, 8)));
            }
            break;
        }
        remaining -= chunk;
        const auto width = bytes <= 4 ? 32U : 64U;
        wide_form(alu_form(Op::Shl, width), {imm(chunk * 8U)}, r(SimdSelection::view(word, width)), true);
        if (scratch) {
            load_chunk(remaining, chunk, *scratch);
            wide_form(alu_form(Op::Or, width), {r(SimdSelection::view(*scratch, width))},
                      r(SimdSelection::view(word, width)), true);
        } else {
            wide_form(alu_form(Op::Or, chunk * 8U), {offset_address(address, remaining, chunk * 8U)},
                      r(SimdSelection::view(word, chunk * 8U)), true);
        }
    }
}

void SimdSelection::scalar_stack_transfer(bool load, machine::AbiStackArea area) {
    if (const auto* immediate = load ? nullptr : std::get_if<machine::ImmediateOperand>(&value_.operands.front())) {
        const auto offset = std::get<machine::ImmediateOperand>(value_.operands[1]).value;
        form(integer_move(immediate->mode.bits), {*immediate},
             machine::AbiStackOperand{area, static_cast<std::uint32_t>(offset)}).has_side_effects = true;
        return;
    }
    const auto value = load ? value_.defs.front() : value_.uses.front();
    const auto bits = value.mode.bits;
    const bool floating = value.kind == machine::RegisterKind::Virtual
        ? function_.virtual_register_classes[value.id] == machine::VirtualRegisterClass::Floating
        : canonical_storage_view({value.id})->register_class == RegisterClass::simd;
    const auto offset = std::get<machine::ImmediateOperand>(value_.operands[load ? 0 : 1]).value;
    const machine::AbiStackOperand address{area, static_cast<std::uint32_t>(offset)};
    if (bits >= 128) {
        const auto work = load ? color(value).value_or(xmm(0, bits)) : load_vector(value, 0, 0, bits);
        const auto move = bits == 512 ? Op::ScalarVmovdqu64 :
            bits == 256 || avx() ? Op::ScalarVmovdqu : Op::ScalarMovdqu;
        if (load) {
            form(move, {address}, r(work));
            store_vector(value, work);
        } else {
            form(move, {r(work)}, address).has_side_effects = true;
        }
        return;
    }
    const auto work = color(value).value_or(floating ? xmm(0, bits) : gpr("rax", bits));
    const auto transfer = floating ? (bits == 32 ? Op::SimdMovss : Op::SimdMovsd) : integer_move(bits);
    if (load) {
        const auto opcode = floating || bits >= 32 ? transfer : bits == 16 ? Op::SimdMovzwl : Op::FrameMovzbl;
        form(opcode, {address}, r(floating ? work : view(work, std::max<unsigned>(32, bits))));
        if (floating) store_float(value, work);
        else store_integer(value, work);
    } else {
        if (floating) load_float(value, work);
        else load_integer(value, work);
        form(transfer, {r(work)}, address).has_side_effects = true;
    }
}

void SimdSelection::abi_access(Diagnostics& diagnostics) {
    const auto op = value_.opcode;
    const auto r11 = gpr("r11", 64);
    if (op == Op::AbiMemoryCopy) {
        const auto source = boundary_address(0, r11);
        const auto target = boundary_address(3, gpr("r10", 64));
        if (value_.operands.size() > 7) {
            form(Op::SimdFldt, {source}).defs = {st(0)};
            auto& pop = form(Op::SimdFstpt, {}, target);
            pop.uses.push_back(st(0));
            pop.clobbers = {st(0)};
        } else {
            copy_storage(source, target, static_cast<unsigned>(
                std::get<machine::ImmediateOperand>(value_.operands[6]).value));
        }
        return;
    }
    if (op == Op::AbiAddress) {
        const auto target = value_.defs.front();
        const auto dest = color(target).value_or(gpr("rax", target.mode.bits));
        form(target.mode.bits == 64 ? Op::FrameLea : Op::ScalarLeal,
             {boundary_address(0, r11)}, r(dest)).may_load = false;
        if (target.kind == machine::RegisterKind::Virtual) store_integer(target, dest);
        return;
    }
    const auto field = [&](unsigned index) {
        return std::get<machine::ImmediateOperand>(value_.operands[index]).value;
    };
    if (op == Op::AbiImmediate) {
        const auto dest = value_.defs.front();
        const auto* view = machine_register_view({static_cast<std::uint16_t>(field(1))});
        if (view->bit_offset) byte_slice(Op::ScalarMovbHigh, *view, {imm(field(0))}, r(dest));
        else form(integer_move(dest.mode.bits), {imm(field(0))}, r(dest));
        code_.back().has_side_effects = true;
        return;
    }

    const auto bits = static_cast<unsigned>(field(3));
    if (op == Op::AbiX87Push || op == Op::AbiX87Pop) {
        const bool push = op == Op::AbiX87Push;
        const auto address = boundary_address(0, r11);
        auto& inst = push ? form(bits == 32 ? Op::SimdFlds : bits == 64 ? Op::SimdFldl : Op::SimdFldt, {address})
                          : form(bits == 32 ? Op::SimdFstps : bits == 64 ? Op::SimdFstpl : Op::SimdFstpt, {}, address);
        for (const auto reg : value_.uses)
            if (reg.kind == machine::RegisterKind::Physical && reg.mode.bits == 80) inst.uses.push_back(reg);
        inst.defs = value_.defs;
        inst.clobbers = value_.clobbers;
        inst.has_side_effects = true;
        return;
    }
    const bool load = op == Op::AbiLoad;
    const auto value = load ? value_.defs.front() : value_.uses.back();
    const auto work = load ? color(value).value_or(gpr("rax", value.mode.bits))
                           : value.kind == machine::RegisterKind::Physical ? value : gpr("rax", value.mode.bits);
    const auto* view = value.kind == machine::RegisterKind::Physical && value_.operands.size() >= 5
        ? machine_register_view({static_cast<std::uint16_t>(field(4))})
        : canonical_storage_view({work.id});
    if (!view) {
        diagnostics.error(value_.location, "x86-64 ABI access has no register view");
        return;
    }
    const bool odd = load && bits < 80 && !std::has_single_bit((bits + 7U) / 8U);
    const auto address = boundary_address(0, r11, odd ? std::optional(SimdSelection::view(work, 64)) : std::nullopt);
    if (!load && value.kind == machine::RegisterKind::Virtual) load_integer(value, work);
    const auto temp = load && value_.operands.size() == 6
        ? std::optional(Reg::physical_register({static_cast<std::uint32_t>(field(5))}, machine::i64))
        : std::nullopt;
    abi_piece(address, *view, bits, load, temp);
    if (load && value_.operands.size() == 8) {
        extend_abi_register(*view, bits, static_cast<AbiExtensionKind>(field(7)));
        extend_abi_register(*view, static_cast<unsigned>(field(5)), static_cast<AbiExtensionKind>(field(6)));
    }
    if (load && value.kind == machine::RegisterKind::Virtual) store_integer(value, work);
}

SimdSelection::Operand SimdSelection::offset_address(Operand address, unsigned bytes, unsigned bits) const {
    if (auto* stack = std::get_if<machine::StackSlotOperand>(&address)) {
        stack->offset += static_cast<std::int32_t>(bytes);
        stack->mode = mode(bits);
    } else if (auto* abi = std::get_if<machine::AbiStackOperand>(&address)) {
        abi->offset += bytes;
    } else if (auto* symbol = std::get_if<machine::SymbolOperand>(&address)) {
        symbol->addend += bytes;
    } else {
        std::get<machine::FrameAddressOperand>(address).offset += static_cast<std::int32_t>(bytes);
    }
    return address;
}

void SimdSelection::copy_storage(Operand from, Operand to, unsigned bytes) {
    unsigned offset = 0;
    if (bytes > large_record_copy_threshold) {
        const auto source = gpr("r8", 64);
        const auto target = gpr("r9", 64);
        const auto count = gpr("rax", 64);
        const auto depends_on = [](const Operand& address, Reg reg) {
            const auto* based = std::get_if<machine::FrameAddressOperand>(&address);
            return based && based->base.id == reg.id;
        };
        // Compute both addresses before using their scratch registers as
        // cursors, including when the incoming bases are already in them.
        if (depends_on(to, source)) {
            if (depends_on(from, target)) {
                const auto saved = gpr("rdx", 64);
                form(Op::FrameLea, {from}, r(saved));
                form(Op::FrameLea, {to}, r(target));
                form(Op::SimdMovq, {r(saved)}, r(source));
            } else {
                form(Op::FrameLea, {to}, r(target));
                form(Op::FrameLea, {from}, r(source));
            }
        } else {
            form(Op::FrameLea, {from}, r(source));
            form(Op::FrameLea, {to}, r(target));
        }
        form(Op::SimdMovl, {imm(bytes / 16U)}, r(view(count, 32)));
        const auto loop = new_label();
        place_label(loop);
        const auto data = xmm(0);
        form(Op::ScalarMovdqu, {machine::FrameAddressOperand{source, 0}}, r(data));
        form(Op::ScalarMovdqu, {r(data)}, machine::FrameAddressOperand{target, 0});
        wide_form(Op::SimdAddq, {imm(16)}, r(source), true);
        wide_form(Op::SimdAddq, {imm(16)}, r(target), true);
        wide_form(Op::SimdDecl, {}, r(view(count, 32)), true);
        branch(Op::FlagsNe, loop);
        from = machine::FrameAddressOperand{source, 0};
        to = machine::FrameAddressOperand{target, 0};
        bytes %= 16U;
    }
    for (; offset < bytes;) {
        const auto chunk = std::min(16U, std::bit_floor(bytes - offset));
        const auto bits = chunk * 8U;
        const auto temp = chunk == 16 ? xmm(0) : gpr("rax", bits);
        const auto move = chunk == 16 ? Op::ScalarMovdqu : integer_move(bits);
        form(move, {offset_address(from, offset, bits)}, r(temp));
        form(move, {r(temp)}, offset_address(to, offset, bits));
        offset += chunk;
    }
}

void SimdSelection::aggregate_access() {
    const auto op = value_.opcode;
    if (op == Op::AggregatePointerLoad || op == Op::AggregatePointerStore) {
        const auto pointer = std::get<machine::RegisterOperand>(value_.operands.front()).value;
        const auto base = gpr("r10", 64);
        load_integer(pointer, base);
        const machine::FrameAddressOperand address{base, 0};
        if (op == Op::AggregatePointerLoad) {
            const auto dest = value_.defs.front();
            copy_storage(address, slot(dest, 8), representation_bytes(dest.mode));
        } else {
            const auto source = value_.uses[1];
            copy_storage(slot(source, 8), address, representation_bytes(source.mode));
        }
    } else if (op == Op::AggregateLoad) {
        const auto dest = value_.defs.front();
        const auto& operand = value_.operands.front();
        const auto* source = std::get_if<machine::RegisterOperand>(&operand);
        copy_storage(source ? Operand(slot(source->value, 8)) : operand,
                     slot(dest, 8), representation_bytes(dest.mode));
    } else {
        const auto source = value_.uses.front();
        copy_storage(slot(source, 8), value_.operands.front(), representation_bytes(source.mode));
    }
}

void SimdSelection::indexed_access(Diagnostics& diagnostics) {
    const auto op = value_.opcode;
    const bool load = op == Op::IndexedLoad || op == Op::FindexedLoad;
    const bool floating = op == Op::FindexedLoad || op == Op::FindexedStore;
    const auto value = load ? value_.defs.front() : value_.uses.back();
    const auto bits = value.mode.bits;
    const auto bytes = mode_bytes(value.mode);
    if (load && (floating ? bytes != 4 && bytes != 8 && bytes != 16
                          : bytes != 1 && bytes != 2 && bytes != 4 && bytes != 8 && bytes != 16)) {
        diagnostics.error(value_.location, floating ? "x86-64 floating indexed load has an invalid size"
                                                   : "x86-64 indexed load has an unsupported element size");
        return;
    }
    if (!load && (value_.uses.size() != 3 || value_.operands.size() < 4)) {
        diagnostics.error(value_.location, floating ? "invalid floating indexed store operands"
                                                   : "invalid indexed store operands");
        return;
    }
    const auto base_value = value_.uses[0];
    const auto index_value = value_.uses[1];
    const auto base = color(base_value).value_or(gpr("rax", 64));
    auto index = color(index_value).value_or(gpr("rcx", 64));
    load_integer(base_value, base);
    load_integer(index_value, index);
    const auto at = load ? 2U : 3U;
    auto scale = value_.operands.size() > at
        ? std::get<machine::ImmediateOperand>(value_.operands[at]).value : bytes;
    const auto displacement = value_.operands.size() > at + 1
        ? std::get<machine::ImmediateOperand>(value_.operands[at + 1]).value : 0;
    if (scale != 1 && scale != 2 && scale != 4 && scale != 8) {
        const auto rcx = gpr("rcx", 64);
        move(Op::SimdMovq, index, rcx);
        index = rcx;
        if (std::has_single_bit(scale))
            wide_form(Op::SimdShlq, {imm(static_cast<unsigned>(std::countr_zero(scale)))}, r(index), true);
        else
            wide_form(Op::SimdImulq, {imm(scale), r(index)}, r(index));
        scale = 1;
    }
    const auto transfer = [&](Op opcode, Reg data, unsigned offset = 0) -> machine::Instruction& {
        auto& inst = step(opcode);
        inst.operands = {r(data), r(base), r(index), imm(scale), imm(displacement + offset, true)};
        inst.uses = {base, index};
        if (load) inst.defs = {data};
        else inst.uses.push_back(data);
        inst.may_load = load;
        inst.may_store = !load;
        inst.has_side_effects = value_.has_side_effects;
        inst.may_trap = value_.may_trap;
        return inst;
    };
    if (!floating) {
        const auto low = gpr("r10", 64);
        const auto high = gpr("r11", 64);
        if (load) {
            transfer(Op::ScalarIndexedMovq, low);
            transfer(Op::ScalarIndexedMovq, high, 8);
            store_halves(value, low, high);
        } else {
            load_halves(value, low, high);
            transfer(Op::ScalarIndexedMovq, low);
            transfer(Op::ScalarIndexedMovq, high, 8);
        }
        return;
    }
    if (bits == 80) {
        if (load) {
            transfer(Op::ScalarIndexedFldt, st(0));
            auto& store = form(Op::SimdFstpt, {}, slot(value, 80));
            store.uses = {st(0)};
            store.clobbers = {st(0)};
        } else {
            form(Op::SimdFldt, {slot(value, 80)}).defs = {st(0)};
            transfer(Op::ScalarIndexedFstpt, st(0)).clobbers = {st(0)};
        }
    } else {
        const auto temp = color(value).value_or(xmm(0, bits));
        const auto opcode = bits == 128 ? Op::SimdMemoryMovdqu
                                       : bits == 32 ? Op::ScalarIndexedMovss : Op::ScalarIndexedMovsd;
        if (load) {
            transfer(opcode, temp);
            if (bits == 128) form(Op::ScalarMovdqu, {r(temp)}, slot(value, bits));
            else store_float(value, temp);
        } else {
            if (bits == 128) form(Op::ScalarMovdqu, {slot(value, bits)}, r(temp));
            else load_float(value, temp);
            transfer(opcode, temp);
        }
    }
}

void SimdSelection::local_address() {
    const auto op = value_.opcode;
    if (op == Op::ScaleIndex) {
        const auto scale = std::get<machine::ImmediateOperand>(value_.operands.front()).value;
        const auto rcx = gpr("rcx", 64);
        if (std::has_single_bit(scale))
            wide_form(Op::SimdShlq, {imm(static_cast<unsigned>(std::countr_zero(scale)))}, r(rcx), true);
        else
            wide_form(Op::SimdImulq, {imm(scale), r(rcx)}, r(rcx));
        return;
    }
    const auto target = value_.defs.front();
    const auto dest = color(target).value_or(gpr("rax", 64));
    if (op == Op::StackAddress) {
        form(Op::FrameLea, {value_.operands.front()}, r(dest)).may_load = false;
    } else if (op == Op::LabelAddress) {
        form(Op::ScalarLeaqLabel, {value_.operands.front()}, r(dest));
    } else {
        const auto base_value = value_.uses[0];
        const auto index_value = value_.uses[1];
        const auto base = color(base_value).value_or(gpr("rax", 64));
        auto index = color(index_value).value_or(gpr("rcx", 64));
        load_integer(base_value, base);
        load_integer(index_value, index);
        auto scale = std::get<machine::ImmediateOperand>(value_.operands[2]).value;
        if (value_.operands.size() == 4) {
            const auto displacement = std::get<machine::ImmediateOperand>(value_.operands[3]).value;
            lea(base, index, scale, static_cast<std::int64_t>(displacement), view(dest, target.mode.bits));
            store_integer(target, dest);
            return;
        }
        if (scale != 1 && scale != 2 && scale != 4 && scale != 8) {
            const auto rcx = gpr("rcx", 64);
            // Form the odd factor in the IMUL scratch. The final LEA
            // absorbs any power of two that fits an address scale.
            const auto shift = std::countr_zero(scale);
            if (scaled_by_lea(scale, options_, subtarget_)) {
                lea(index, index, (scale >> shift) - 1, 0, rcx);
                lea(base, rcx, 1ULL << shift, 0, dest);
                store_integer(target, dest);
                return;
            }
            if (std::has_single_bit(scale)) {
                move(Op::SimdMovq, index, rcx);
                wide_form(Op::SimdShlq, {imm(static_cast<unsigned>(std::countr_zero(scale)))}, r(rcx), true);
            } else if (scale <= std::numeric_limits<std::int32_t>::max()) {
                wide_form(Op::SimdImulq, {imm(scale), r(index)}, r(rcx));
            } else {
                const auto rdx = gpr("rdx", 64);
                form(Op::SimdMovabsq, {imm(scale)}, r(rdx));
                move(Op::SimdMovq, index, rcx);
                wide_form(Op::SimdImulq, {r(rdx)}, r(rcx), true);
            }
            index = rcx;
            scale = 1;
        }
        form(Op::ScalarIndexedPointer, {r(base), r(index), imm(scale), imm(0)}, r(dest));
    }
    store_integer(target, dest);
}

void SimdSelection::relocation(Op op, machine::SymbolOperand symbol, AddressRelocation kind,
                Reg dest, std::optional<Reg> base, unsigned anchor) {
    auto& inst = step(op);
    symbol.relocation = {static_cast<std::uint16_t>(kind)};
    inst.operands.push_back(std::move(symbol));
    if (base) {
        inst.uses.push_back(*base);
        inst.operands.push_back(r(*base));
    }
    if (kind == AddressRelocation::GotBaseDelta)
        inst.operands.push_back(imm(anchor));
    inst.defs = {dest};
    inst.operands.push_back(r(dest));
    inst.may_load = (op == Op::RelocMovl && kind != AddressRelocation::Absolute) || op == Op::RelocMovq;
}

void SimdSelection::segment_access(Op op, ThreadSegment segment, unsigned offset, Reg dest) {
    auto& inst = form(op, {imm(static_cast<unsigned>(segment)), imm(offset)}, r(dest),
                      op == Op::SegmentAddq);
    inst.may_load = true;
    if (op == Op::SegmentAddq) inst.defs.push_back(flags());
}

void SimdSelection::symbol_address(machine::SymbolOperand symbol, SymbolAddress kind, Reg dest,
                    bool large_pic, unsigned& next_anchor) {
    const auto offset = symbol.addend;
    const auto temp = gpr(dest.id == gpr("r11", 64).id ? "r10" : "r11", 64);
    using R = AddressRelocation;
    // The small fixed ELF image places symbols in the low 2 GiB.
    // A dword MOV zero extends. Keep arbitrary addends PC relative.
    if (kind == SymbolAddress::Rip && !offset && options_.peephole2 &&
        absolute_indexed_address(subtarget_, options_) &&
        (optimizing_for_size(options_) ||
         subtarget_.latency(Instruction::Movl) <= subtarget_.latency(Instruction::Leaq))) {
        relocation(Op::RelocMovl, std::move(symbol), R::Absolute, view(dest, 32));
        return;
    }
    if (kind == SymbolAddress::Rip || kind == SymbolAddress::Absolute) {
        relocation(kind == SymbolAddress::Rip ? Op::RelocLeaq : Op::RelocMovabsq,
                   std::move(symbol), kind == SymbolAddress::Rip ? R::Rip : R::Absolute, dest);
        return;
    }
    symbol.addend = 0;
    if (kind == SymbolAddress::CoffTls || kind == SymbolAddress::CoffFarTls) {
        if (kind == SymbolAddress::CoffFarTls) {
            relocation(Op::RelocMovabsq, {"_tls_index", 0, false, {}}, R::TlsIndexAbsolute, temp);
            form(Op::SimdMovl, {machine::FrameAddressOperand{temp, 0}}, r(view(temp, 32)));
        } else {
            relocation(Op::RelocMovl, {"_tls_index", 0, false, {}}, R::TlsIndexRip, view(temp, 32));
        }
        segment_access(Op::SegmentMovq, ThreadSegment::Gs, 88, dest);
        indexed_symbol_load(dest, temp, 8);
        relocation(Op::RelocLeaq, symbol, R::SectionRelative, dest, dest);
    } else if (kind == SymbolAddress::ElfLocalExec) {
        segment_access(Op::SegmentMovq, ThreadSegment::Fs, 0, dest);
        relocation(Op::RelocLeaq, symbol, R::ThreadOffset, dest, dest);
    } else if (kind == SymbolAddress::ElfTlsDescriptor) {
        const auto rax = gpr("rax", 64);
        auto& resolve = step(Op::TlsDescriptor);
        resolve.operands = {std::move(symbol)};
        resolve.defs = {rax};
        resolve.clobbers = {flags()};
        resolve.may_load = resolve.has_side_effects = true;
        segment_access(Op::SegmentAddq, ThreadSegment::Fs, 0, rax);
        if (dest.id != rax.id) move(Op::SimdMovq, rax, dest);
    } else if (kind == SymbolAddress::ElfInitialExec) {
        relocation(Op::RelocMovq, symbol, R::GotThreadOffset, dest);
        segment_access(Op::SegmentAddq, ThreadSegment::Fs, 0, dest);
    } else if (kind == SymbolAddress::GotRip) {
        relocation(Op::RelocMovq, symbol, R::GotPcRelative, dest);
    } else if (kind == SymbolAddress::MachOGot) {
        relocation(Op::RelocMovabsq, symbol, R::Got, dest);
        form(Op::SimdMovq, {machine::FrameAddressOperand{dest, 0}}, r(dest));
    } else {
        if (large_pic) {
            const auto anchor = next_anchor++;
            auto& label = step(Op::RelocLabel);
            label.operands = {imm(anchor)};
            label.has_side_effects = true;
            form(Op::RelocAnchorLea, {imm(anchor)}, r(dest));
            relocation(Op::RelocMovabsq, {"_GLOBAL_OFFSET_TABLE_", 0, false, {}}, R::GotBaseDelta, temp, {}, anchor);
            wide_form(Op::SimdAddq, {r(temp)}, r(dest), true);
        } else {
            relocation(Op::RelocLeaq, {"_GLOBAL_OFFSET_TABLE_", 0, false, {}}, R::GotBaseRip, dest);
        }
        relocation(Op::RelocMovabsq, symbol, kind == SymbolAddress::ElfGot ? R::Got
                   : kind == SymbolAddress::ElfPltOffset ? R::PltOffset : R::GotOffset, temp);
        if (kind == SymbolAddress::ElfGot) indexed_symbol_load(dest, temp, 1);
        else wide_form(Op::SimdAddq, {r(temp)}, r(dest), true);
    }
    if (offset != 0)
        wide_form(Op::SimdAddq, {imm(static_cast<std::uint64_t>(offset), true)}, r(dest), true);
}

void SimdSelection::indexed_symbol_load(Reg dest, Reg index, unsigned scale) {
    auto& load = step(Op::ScalarFoldedLoad);
    load.operands = {r(dest), r(dest), r(index), imm(scale), imm(0)};
    load.uses = {dest, index};
    load.defs = {dest};
    load.may_load = true;
}

void SimdSelection::global_access(const Operand& address) {
    const auto op = value_.opcode;
    const auto rax = gpr("rax", 64);
    const auto rdx = gpr("rdx", 64);
    if (op == Op::SextLoad || op == Op::ZextLoad) {
        const auto target = value_.defs.front();
        const auto bits = static_cast<unsigned>(std::get<machine::ImmediateOperand>(value_.operands.back()).value);
        const auto dest = color(target).value_or(view(rax, target.mode.bits));
        const bool sign = op == Op::SextLoad;
        const bool qword = sign && target.mode.bits == 64;
        const auto load = bits == 32 ? (sign ? Op::SimdMovslq : Op::SimdMovl)
            : bits == 8 ? (sign ? (qword ? Op::SimdMovsbq : Op::ScalarMovsbl) : Op::FrameMovzbl)
                        : (sign ? (qword ? Op::SimdMovswq : Op::ScalarMovswl) : Op::SimdMovzwl);
        form(load, {address}, r(view(dest, qword ? 64 : 32))).may_trap = value_.may_trap;
        store_integer(target, dest);
        return;
    }
    if (op == Op::GlobalStore && value_.uses.empty()) {
        const auto& literal = std::get<machine::ImmediateOperand>(value_.operands.back());
        form(integer_move(literal.mode.bits), {literal}, address);
        return;
    }
    const bool read = op == Op::GlobalLoad || op == Op::FglobalLoad || op == Op::AggregateGlobalLoad;
    const auto value = read ? value_.defs.front() : value_.uses.front();
    const auto bits = value.mode.bits;
    if (op == Op::AggregateGlobalLoad || op == Op::AggregateGlobalStore) {
        const Operand home = slot(value, 8);
        copy_storage(read ? address : home, read ? home : address, representation_bytes(value.mode));
    } else if (op == Op::FglobalLoad || op == Op::FglobalStore) {
        if (bits == 80) {
            auto& push = form(Op::SimdFldt, {read ? address : Operand(slot(value, 80))});
            push.defs = {st(0)};
            auto& pop = form(Op::SimdFstpt, {}, read ? Operand(slot(value, 80)) : address);
            pop.uses.push_back(st(0));
            pop.clobbers = {st(0)};
            return;
        }
        const auto temp = color(value).value_or(xmm(0, bits));
        const auto load = bits == 128 ? Op::ScalarMovdqu : bits == 32 ? Op::SimdMovss : Op::SimdMovsd;
        if (read) {
            form(load, {address}, r(temp));
            if (bits == 128) form(load, {r(temp)}, slot(value, bits));
            else store_float(value, temp);
        } else {
            if (bits == 128) form(load, {slot(value, bits)}, r(temp));
            else if (!color(value)) load_float(value, temp);
            form(load, {r(temp)}, address);
        }
    } else if (bits == 128) {
        const auto high = offset_address(address, 8, 64);
        if (read) {
            form(Op::SimdMovq, {address}, r(rax));
            form(Op::SimdMovq, {high}, r(rdx));
            store_halves(value, rax, rdx);
        } else {
            load_halves(value, rax, rdx);
            form(Op::SimdMovq, {r(rax)}, address);
            form(Op::SimdMovq, {r(rdx)}, high);
        }
    } else {
        const auto temp = color(value).value_or(view(rax, bits));
        if (read) {
            const auto load = bits <= 8 ? Op::FrameMovzbl : bits <= 16 ? Op::SimdMovzwl : integer_move(bits);
            form(load, {address}, r(view(temp, bits <= 32 ? 32 : 64)));
            store_integer(value, temp);
        } else {
            load_integer(value, temp);
            form(integer_move(bits), {r(temp)}, address);
        }
    }
}

void SimdSelection::append_address(machine::Instruction& access, Reg base, std::optional<Reg> index,
                    std::uint64_t scale, machine::ImmediateOperand displacement) {
    access.operands.push_back(r(base));
    access.uses.push_back(base);
    if (index) {
        const auto full_index = view(*index, 64);
        access.operands.push_back(r(full_index));
        access.uses.push_back(full_index);
        access.operands.push_back(imm(scale));
    }
    displacement.is_signed = true;
    access.operands.push_back(displacement);
    access.memory = value_.memory;
    access.has_side_effects = value_.has_side_effects;
    access.may_trap = value_.may_trap;
}

void SimdSelection::lane_access(const VectorShape& shape) {
    const auto op = value_.opcode;
    const bool insert = op == Op::VinsertPointer || op == Op::VinsertIndexed;
    const bool load = insert || op == Op::VbroadcastPointer || op == Op::VbroadcastIndexed;
    const bool indexed = op == Op::VbroadcastIndexed || op == Op::VlaneStoreIndexed || op == Op::VinsertIndexed;
    Reg reg;
    unsigned width = 128;
    if (!load) {
        const auto vector = value_.uses.back();
        if (const auto assigned = color(vector)) reg = view(*assigned, 128);
        else reg = load_vector(vector, 0);
    } else {
        const auto target = value_.defs.front();
        width = target.mode.bits;
        reg = resident(target, width).value_or(xmm(0, width));
    }
    const auto address = value_.uses.front();
    const auto base = color(address).value_or(gpr("rax", 64));
    load_integer(address, base);
    auto field = indexed + (load ? 1U : 2U);
    std::optional<Reg> index;
    std::uint64_t scale = 1;
    if (indexed) {
        const auto value = value_.uses[1];
        scale = std::get<machine::ImmediateOperand>(value_.operands[field++]).value;
        const bool scale_encodable = scale == 1 || scale == 2 || scale == 4 || scale == 8;
        index = scale_encodable ? color(value).value_or(gpr("rcx", 64)) : gpr("rcx", 64);
        load_integer(value, *index);
        if (!scale_encodable) {
            if (std::has_single_bit(scale))
                form(Op::SimdShlq, {imm(static_cast<unsigned>(std::countr_zero(scale)))}, r(*index), true);
            else form(Op::SimdImulq, {imm(scale), r(*index)}, r(*index));
            code_.back().clobbers.push_back(flags());
            scale = 1;
        }
    }
    machine::ImmediateOperand displacement{0, 0, machine::i64, true};
    if (field < value_.operands.size())
        displacement = std::get<machine::ImmediateOperand>(value_.operands[field]);
    if (insert) {
        const auto lane = std::get<machine::ImmediateOperand>(value_.operands[value_.operands.size() - 2]).value;
        const auto data = load_vector(value_.uses.back(), 1);
        const auto opcode = shape.floating ? Op::SimdMemoryInsertPs : Op::SimdMemoryInsertByte;
        auto& access = form(opcode, {imm(shape.floating ? lane << 4 : lane), r(data)}, r(reg));
        access.may_load = true;
        append_address(access, view(base, 64), index, scale, displacement);
        store_vector(value_.defs.front(), reg);
    } else if (load) {
        const auto opcode = shape.element_bits == 32 ? Op::SimdMemoryBroadcastSs
            : width == 256 ? Op::SimdMemoryBroadcastSd : Op::SimdMemoryMovddup;
        auto& access = form(opcode, {}, r(reg));
        access.may_load = true;
        append_address(access, view(base, 64), index, scale, displacement);
        store_vector(value_.defs.front(), reg);
    } else {
        const auto lane = std::get<machine::ImmediateOperand>(value_.operands[value_.operands.size() - 2]).value;
        const auto opcode = lane == 0 ? (shape.element_bits == 32 ? Op::SimdMemoryStoreSs : Op::SimdMemoryStoreSd)
            : shape.element_bits == 32 ? Op::SimdMemoryExtractPs : Op::SimdMemoryMovhps;
        auto& access = opcode == Op::SimdMemoryExtractPs
            ? form(opcode, {imm(lane), r(reg)}) : form(opcode, {r(reg)});
        access.may_store = true;
        append_address(access, view(base, 64), index, scale, displacement);
    }
}

} // namespace cross::x86_64
