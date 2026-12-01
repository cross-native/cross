// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "linker/linker.hpp"

#include <cstdint>
#include <memory>
#include <iosfwd>
#include <span>
#include <string>
#include <vector>

namespace cross::linker {

[[nodiscard]] bool is_elf(std::span<const std::uint8_t> bytes);
[[nodiscard]] bool is_archive(std::span<const std::uint8_t> bytes);

enum class ElfRead { Relocatable, Any, Symbols };

enum class BlockProfiles { Ignore, Read, Preserve };

[[nodiscard]] bool dump_sample_probes(const std::filesystem::path& path,
                                      std::ostream& out, Diagnostics& diagnostics);

// Reads an ELF file. Symbols mode reads the symbol table and section names
// and flags, without contents or relocations. Null after a diagnostic.
[[nodiscard]] std::unique_ptr<InputFile> read_object(std::span<const std::uint8_t> bytes,
                                                     std::string path, std::string member,
                                                     ElfRead mode, BlockProfiles block_profiles,
                                                     std::uint32_t absolute_relocation,
                                                     Diagnostics& diagnostics);

struct Archive {
    struct Member {
        std::string name;
        std::size_t offset{};
        std::size_t size{};
        bool loaded{};
    };
    std::string path;
    std::string group;
    std::vector<std::uint8_t> bytes;
    std::vector<Member> members;
    // Each defined symbol of the index and the member that defines it.
    std::vector<std::pair<std::string, std::size_t>> symbols;
};

// Reads a GNU-format archive and its symbol index; nullopt after a
// diagnostic.
[[nodiscard]] std::optional<Archive> read_archive(std::vector<std::uint8_t> bytes,
                                                  std::string path, Diagnostics& diagnostics);

// A raw file as a writable `.data` section with `_binary_NAME_start`,
// `_end`, and `_size` symbols, as `-b binary` gives.
[[nodiscard]] std::unique_ptr<InputFile> binary_object(std::vector<std::uint8_t> bytes,
                                                       std::string path,
                                                       const assembler::ObjectInfo& object);

} // namespace cross::linker
