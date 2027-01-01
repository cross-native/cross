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
[[nodiscard]] bool is_shared_object(std::span<const std::uint8_t> bytes);

struct SharedSymbol {
    std::string name;
    std::string version;
    std::uint64_t size{};
    std::uint64_t alignment{1};
    std::uint8_t binding{};
    std::uint8_t type{};
    std::uint8_t visibility{};
    bool default_version{};
};

struct SharedObject {
    struct Reference {
        std::string name;
        std::string version;
        bool weak{};
    };
    std::string name;
    std::filesystem::path path;
    std::optional<std::string> rpath;
    std::optional<std::string> runpath;
    std::vector<SharedSymbol> definitions;
    std::vector<Reference> references;
    std::vector<std::string> needed;
    bool direct{true};
    bool copy_needed{};
};

[[nodiscard]] std::optional<SharedObject> read_shared_object(
    std::span<const std::uint8_t> bytes, const std::string& path,
    std::string name, const assembler::ObjectInfo& format, Diagnostics& diagnostics);

enum class ElfRead { Relocatable, Any, Symbols };

enum class BlockProfiles { Ignore, Read, Preserve };

struct ProbeSite {
    std::uint64_t address{};
    sample::ProbeAnchor anchor;
};

// Reads a linked image and the anchors of its sample probe map. Null after
// a diagnostic.
[[nodiscard]] std::unique_ptr<InputFile> read_probe_image(const std::filesystem::path& path,
                                                          std::vector<ProbeSite>& sites, Diagnostics& diagnostics);

// The probe map as a table (probe_profile.cpp).
[[nodiscard]] bool dump_sample_probes(const std::filesystem::path& path,
                                      std::ostream& out, Diagnostics& diagnostics);
// The probe sample profile that execution counts of the image give.
[[nodiscard]] bool print_sample_profile(const std::filesystem::path& path, std::span<const CaptureFile> counts,
                                        std::ostream& out, Diagnostics& diagnostics);

// Reads an ELF file. Symbols mode reads the symbol table and section names
// and flags, without contents or relocations. Null after a diagnostic.
[[nodiscard]] std::unique_ptr<InputFile> read_object(std::span<const std::uint8_t> bytes,
                                                     std::string path, std::string member,
                                                     ElfRead mode, BlockProfiles block_profiles,
                                                     std::uint32_t absolute_relocation,
                                                     Diagnostics& diagnostics);

inline constexpr std::uint16_t coff_amd64 = 0x8664;
inline constexpr std::uint16_t em_x86_64 = 62;
inline constexpr std::uint32_t image_relative32 = 0x10000;

[[nodiscard]] bool is_coff(std::span<const std::uint8_t> bytes);
[[nodiscard]] bool is_short_import(std::span<const std::uint8_t> bytes);
// A null target requests symbols only.
[[nodiscard]] std::unique_ptr<InputFile> read_coff(std::span<const std::uint8_t> bytes,
                                                  std::string path, std::string member,
                                                  const Target* target, Diagnostics& diagnostics,
                                                  bool partial = false);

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

[[nodiscard]] std::optional<Archive> read_dll(std::span<const std::uint8_t> bytes, const std::string& path,
                                              Diagnostics& diagnostics);

// Reads a GNU or Microsoft archive and its symbol index; nullopt after a
// diagnostic.
[[nodiscard]] std::optional<Archive> read_archive(std::vector<std::uint8_t> bytes,
                                                  std::string path, Diagnostics& diagnostics);

// A raw file as a writable `.data` section with `_binary_NAME_start`,
// `_end`, and `_size` symbols, as `-b binary` gives.
[[nodiscard]] std::unique_ptr<InputFile> binary_object(std::vector<std::uint8_t> bytes,
                                                       std::string path,
                                                       const assembler::ObjectInfo& object);

} // namespace cross::linker
