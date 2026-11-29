// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/link.hpp"
#include "target/aarch64/elf.hpp"

namespace cross::linker {
namespace {

using namespace aarch64;
constexpr std::uint32_t gd_adr = 0x200, gd_g1 = 0x203, gd_g0 = 0x204;
constexpr std::uint32_t ld_adr = 0x205, ld_page = 0x206, ld_add = 0x207;
constexpr std::uint32_t ld_g1 = 0x208, ld_g0 = 0x209;
constexpr std::uint32_t desc_literal = 0x230, desc_adr = 0x231, desc_g1 = 0x235,
                        desc_g0 = 0x236, desc_ldr = 0x237, desc_add = 0x238, desc_call = 0x239;
constexpr std::uint32_t nop = 0xd503201f, read_tp_x0 = 0xd53bd040, read_tp_x1 = 0xd53bd041;
constexpr std::uint32_t add_x0_x1_x0 = 0x8b000020;
constexpr std::uint32_t movz0_hi = 0xd2a00000, movk0_lo = 0xf2800000;
using Relocation = assembler::Relocation;

void instruction(InputSection& section, std::uint64_t offset, std::uint32_t word) {
    for (unsigned i = 0; i < 4; ++i) section.data[offset + i] = static_cast<std::uint8_t>(word >> (8 * i));
}

std::uint32_t word_at(const InputSection& section, std::uint64_t at) {
    std::uint32_t word = 0;
    for (unsigned i = 0; i < 4; ++i) word |= std::uint32_t{section.data[at + i]} << (8 * i);
    return word;
}

bool is_nop(const InputSection& section, std::uint64_t offset) {
    return section.data.size() >= offset + 4 && section.data[offset] == 0x1f &&
           section.data[offset + 1] == 0x20 && section.data[offset + 2] == 0x03 && section.data[offset + 3] == 0xd5;
}

void relax_section(InputSection& section, Diagnostics& diagnostics) {
    auto& relocs = section.relocations;
    for (std::size_t i = 0; i < relocs.size(); ++i) {
        auto& rel = relocs[i];
        const auto type = rel.type;
        // Large LD: MOVZ/MOVK x0, ADD x0,xGOT,x0, BL __tls_get_addr.
        // Other uses still address the static module-index pair in the GOT.
        if (type == ld_g1 && i + 2 < relocs.size()) {
            auto& low = relocs[i + 1];
            auto& call = relocs[i + 2];
            const auto at = rel.offset;
            if (at <= section.data.size() && section.data.size() - at >= 16 &&
                low.type == ld_g0 && low.offset == at + 4 && low.symbol == rel.symbol &&
                !rel.addend && !low.addend && call.type == r_aarch64_call26 &&
                call.offset == at + 12 && !call.addend && call.symbol.value < section.file->symbols.size() &&
                section.file->symbols[call.symbol.value].name == "__tls_get_addr" &&
                (word_at(section, at) & 0xbfe0001f) == 0x92a00000 &&
                (word_at(section, at + 4) & 0xffe0001f) == movk0_lo &&
                (word_at(section, at + 8) & 0xfffffc1f) == 0x8b000000 &&
                (word_at(section, at + 12) >> 26) == 0x25) {
                instruction(section, at, read_tp_x0);
                rel.type = r_aarch64_none;
                rel.symbol = {};
                low.type = ld_add;
                instruction(section, at + 8, nop);
                instruction(section, at + 12, nop);
                call.type = r_aarch64_none;
                call.symbol = {};
                i += 2;
                continue;
            }
        }
        if (!(type >= gd_adr && type <= ld_add) && !(type >= desc_literal && type <= desc_call)) continue;
        const auto at = rel.offset;
        if (at > section.data.size() || section.data.size() - at < 4) {
            diagnostics.command_error(section.location(at) + ": TLS relocation lies outside its section");
            continue;
        }
        const auto replace = [&](std::uint32_t word, std::uint32_t relocation) {
            instruction(section, at, word);
            rel.type = relocation;
            if (relocation == r_aarch64_none) rel.symbol = {};
        };
        switch (type) {
        case desc_literal: case r_aarch64_tlsdesc_adr_page21: case r_aarch64_tlsgd_adr_page21:
            replace(movz0_hi, r_aarch64_tlsle_movw_tprel_g1);
            break;
        case desc_adr: case desc_ldr: case r_aarch64_tlsdesc_ld64_lo12:
            replace(movk0_lo, r_aarch64_tlsle_movw_tprel_g0_nc);
            break;
        case gd_g1: case desc_g1:
            replace(0xd2c00000, r_aarch64_tlsle_movw_tprel_g2);
            break;
        case desc_g0:
            replace(0xf2a00000, r_aarch64_tlsle_movw_tprel_g1_nc);
            break;
        case desc_add: case desc_call: case r_aarch64_tlsdesc_add_lo12:
            replace(nop, r_aarch64_none);
            break;
        case ld_page:
            replace(read_tp_x0, r_aarch64_none);
            break;
        default: {
            // GD and LD rewrite the following BL. Only consume the resolver
            // call belonging to this sequence, never an unrelated reference.
            const bool large = type == gd_g0;
            const bool local = type == ld_adr || type == ld_add;
            const auto call_at = at + (large ? 8 : 4);
            auto* call = i + 1 < relocs.size() ? &relocs[i + 1] : nullptr;
            if (!call || call->offset != call_at || call->type != r_aarch64_call26 ||
                call->symbol.value >= section.file->symbols.size() ||
                section.file->symbols[call->symbol.value].name != "__tls_get_addr" ||
                call->addend || section.data.size() - at < call_at - at + 4) {
                diagnostics.command_error(section.location(at) + ": expected a TLS resolver call to __tls_get_addr");
                break;
            }
            if (!local && !is_nop(section, call_at + 4)) {
                diagnostics.command_error(section.location(at) + ": TLS resolver call requires a following nop");
                break;
            }
            ++i;
            if (local) {
                // Leave the module-base ADD until PT_TLS alignment is known.
                if (type == ld_adr) {
                    *call = rel;
                    call->offset = call_at;
                    call->type = ld_add;
                    replace(read_tp_x0, r_aarch64_none);
                } else {
                    call->type = r_aarch64_none;
                    call->symbol = {};
                    instruction(section, call_at, nop);
                }
            } else if (type == gd_adr) {
                // ADR, BL, NOP -> MRS, ADD (high 12), ADD (low 12).
                *call = rel;
                call->type = r_aarch64_tlsle_add_tprel_lo12_nc;
                call->offset = call_at + 4;
                instruction(section, at, read_tp_x1);
                rel.offset = call_at;
                rel.type = r_aarch64_tlsle_add_tprel_hi12;
                instruction(section, call_at, 0x91400020);
                instruction(section, call_at + 4, 0x91000000);
            } else {
                if (large) {
                    replace(0xf2a00000, r_aarch64_tlsle_movw_tprel_g1_nc);
                    *call = rel;
                    call->offset = at + 4;
                    call->type = r_aarch64_tlsle_movw_tprel_g0_nc;
                    instruction(section, at + 4, movk0_lo);
                } else {
                    replace(movk0_lo, r_aarch64_tlsle_movw_tprel_g0_nc);
                    call->type = r_aarch64_none;
                    call->symbol = {};
                }
                instruction(section, call_at, read_tp_x1);
                instruction(section, call_at + 4, add_x0_x1_x0);
            }
        }
        }
    }
}

} // namespace

void Link::relax_tls() {
    for (auto* section : included_sections()) {
        if (object_.machine == aarch64::em_aarch64) relax_section(*section, diagnostics_);
        else target_->relax_tls(*section, diagnostics_);
    }
}

void Link::finish_tls() {
    if (object_.machine != aarch64::em_aarch64) return;
    const auto alignment = tls_alignment();
    const auto tcb = (16 + alignment - 1) & ~(alignment - 1);
    for (auto* section : included_sections()) {
        for (auto& rel : section->relocations) {
            if (rel.type == ld_add) {
                if (!tls_base() || (tcb >= 4096 && (tcb & 4095 || tcb >> 12 >= 4096))) {
                    diagnostics_.command_error(section->location(rel.offset) + ": cannot encode TLS module base");
                    continue;
                }
                const auto imm = tcb < 4096 ? tcb : (tcb >> 12) | 4096;
                instruction(*section, rel.offset, 0x91000000U | static_cast<std::uint32_t>(imm << 10));
                rel.type = r_aarch64_none;
                rel.symbol = {};
            } else if ((rel.type >= r_aarch64_tlsld_movw_dtprel_g2 && rel.type <= r_aarch64_tlsld_ldst64_dtprel_lo12_nc) ||
                       rel.type == r_aarch64_tlsld_ldst128_dtprel_lo12 || rel.type == r_aarch64_tlsld_ldst128_dtprel_lo12_nc) {
                // DTPREL and TPREL share field encodings. DTP points past
                // the aligned TCB. Keep the LD addend relative to that base.
                if (rel.type >= r_aarch64_tlsld_ldst128_dtprel_lo12)
                    rel.type -= r_aarch64_tlsld_ldst128_dtprel_lo12 - r_aarch64_tlsle_ldst128_tprel_lo12;
                else rel.type += r_aarch64_tlsle_movw_tprel_g2 - r_aarch64_tlsld_movw_dtprel_g2;
                rel.addend = static_cast<std::int64_t>(static_cast<std::uint64_t>(rel.addend) - tcb);
            }
        }
    }
}

} // namespace cross::linker
