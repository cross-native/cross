// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <filesystem>
#include <string_view>

namespace cross::linker {

// Target paths come from the runtime loader's search rules. Command-line
// search directories are host paths unless explicitly marked.
inline std::filesystem::path target_path(const std::filesystem::path& root,
                                         const std::filesystem::path& path) {
    if (root.empty() || !path.is_absolute()) return path;
    return root / path.lexically_normal().relative_path();
}

inline std::filesystem::path search_directory(const std::filesystem::path& root,
                                              std::string_view path) {
    if (!root.empty() && (path.starts_with('=') || path.starts_with("$SYSROOT/") ||
                          path == "$SYSROOT")) {
        path.remove_prefix(path.front() == '=' ? 1 : 8);
        return root / std::filesystem::path(path).relative_path();
    }
    return path;
}

} // namespace cross::linker
