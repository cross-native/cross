// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace cross {

struct CompilerOptions;

namespace incremental {

inline constexpr std::uint64_t default_size = 4ULL * 1024 * 1024 * 1024;

std::uint64_t digest(std::string_view bytes);

class DiskCache {
    struct Directory;
    struct File;

public:
    using Namespace = std::shared_ptr<const Directory>;

    struct Record {
        std::string bytes;
        void hit() const;

    private:
        friend class DiskCache;
        std::shared_ptr<const File> file;
        std::filesystem::path root;
    };

    DiskCache() = default;
    explicit DiskCache(const CompilerOptions&);
    Namespace open(std::string_view context) const;
    Namespace intern(const Namespace& parent, std::string_view context) const;
    std::optional<Record> read(const Namespace&, std::string_view key) const;
    void store(const Namespace&, std::string_view key, std::string_view bytes) const;

private:
    std::filesystem::path root_;
    std::uint64_t limit_{};
};

} // namespace incremental
} // namespace cross
