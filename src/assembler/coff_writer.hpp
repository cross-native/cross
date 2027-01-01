// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "assembler/assembler.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace cross::assembler {

struct CoffSymbol {
    std::string name;
    std::uint32_t value{};
    std::int16_t section{};
    std::uint16_t type{};
    std::uint8_t storage_class{};
    // Auxiliary records: raw 18-byte entries.
    std::vector<std::array<std::uint8_t, 18>> aux{};
    // A section definition's section, or a weak external's default symbol.
    std::optional<std::size_t> section_definition{};
    std::optional<std::size_t> weak_default{};
    std::uint32_t search{3};
    std::uint32_t index{};
};

struct CoffSection {
    std::string name;
    std::uint32_t characteristics{};
    std::uint64_t alignment{1};
    std::uint64_t size{};
    std::uint16_t number{};
    std::uint8_t selection{};
    std::uint16_t associated{};
    std::vector<std::uint8_t> data{};
    // The symbol index counts logical symbols, without auxiliary records.
    std::vector<Relocation> relocations{};
};

[[nodiscard]] std::vector<std::uint8_t> encode_coff(
    std::uint16_t machine, std::uint32_t timestamp, const std::vector<CoffSection>& sections,
    std::vector<CoffSymbol> table, Diagnostics& diagnostics);

// Writes a COFF relocatable object: sections, their relocations (one list
// per section, in-place addends already applied), and the symbol table with
// section definitions, COMDAT and weak-external records, and `.file` names.
[[nodiscard]] std::vector<std::uint8_t> write_coff(
    Assembler& assembler, const std::vector<std::vector<Relocation>>& relocations,
    const std::vector<std::string>& file_names);

} // namespace cross::assembler
