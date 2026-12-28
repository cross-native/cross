// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/link.hpp"
#include "linker/sysroot.hpp"

#include "target/aarch64/elf.hpp"
#include "target/x86_64/elf.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace cross::linker {
namespace {

using Path = std::filesystem::path;

bool native_linux(std::uint16_t machine) {
#if defined(__linux__) && defined(__x86_64__)
    return machine == x86_64::em_x86_64;
#elif defined(__linux__) && defined(__aarch64__)
    return machine == aarch64::em_aarch64;
#else
    (void)machine;
    return false;
#endif
}

std::string expand_tokens(std::string_view path, std::string_view origin) {
    std::string result;
    while (!path.empty()) {
        const auto slash = path.find('/');
        const auto component = path.substr(0, slash);
        if (component == "$ORIGIN" || component == "${ORIGIN}") result += origin;
        else if (component == "$LIB" || component == "${LIB}") result += "lib64";
        else result += component;
        if (slash == path.npos) break;
        result += '/';
        path.remove_prefix(slash + 1);
    }
    return result;
}

void append_paths(std::vector<Path>& paths, std::string_view list, std::string_view origin,
                  const Path& root = {}, bool runtime = false) {
    if (list.empty()) return;
    for (;;) {
        const auto colon = list.find(':');
        const auto component = list.substr(0, colon);
        const auto expanded = expand_tokens(component, origin);
        // $ORIGIN is already a host directory, even in a target runpath.
        paths.push_back(runtime && component.starts_with('/')
            ? target_path(root, expanded) : search_directory(root, expanded));
        if (colon == list.npos) return;
        list.remove_prefix(colon + 1);
    }
}

std::string origin_of(const Path& path) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).parent_path().string();
}

void read_loader_paths(const Path& root, const Path& config, std::vector<Path>& paths,
                       std::set<Path>& visited) {
    std::error_code error;
    auto canonical = std::filesystem::canonical(config, error);
    if (error || !visited.insert(std::move(canonical)).second) return;
    std::ifstream input(config);
    std::string line;
    while (std::getline(input, line)) {
        auto text = std::string_view(line).substr(0, line.find('#'));
        const auto first = text.find_first_not_of(" \t\r");
        if (first == text.npos) continue;
        text = text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
        const auto word = text.find_first_of(" \t");
        if (text.substr(0, word) != "include") {
            paths.push_back(target_path(root, text));
            continue;
        }
        const auto pattern = text.find_first_not_of(" \t", word);
        if (pattern == text.npos) continue;
        const Path name(text.substr(pattern));
        const auto include = name.is_absolute() ? target_path(root, name) : config.parent_path() / name;
        const auto glob = include.filename().string();
        std::vector<Path> files;
        std::filesystem::directory_iterator entry(include.parent_path(), error), end;
        for (; !error && entry != end; entry.increment(error)) {
            if (script::glob_match(glob, entry->path().filename().string())) files.push_back(entry->path());
        }
        std::ranges::sort(files);
        for (const auto& file : files) read_loader_paths(root, file, paths, visited);
    }
}

std::optional<SharedObject> dependency_object(const Path& path, std::string_view name,
                                              const assembler::ObjectInfo& format, Diagnostics& diagnostics) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return std::nullopt;
    std::ifstream input(path, std::ios::binary);
    std::array<std::uint8_t, 64> header{};
    if (!input.read(reinterpret_cast<char*>(header.data()), header.size()) ||
        !is_shared_object(header) || header[4] != (format.elf64 ? 2 : 1) || header[5] != (format.big_endian ? 2 : 1) ||
        (format.big_endian ? (header[18] << 8) | header[19] : header[18] | (header[19] << 8)) != format.machine) return std::nullopt;
    // The ELF signature, object class, and target already match. Report a
    // malformed candidate through the same reader as an explicit input.
    input.seekg(0);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(input)),
                                         std::istreambuf_iterator<char>());
    return read_shared_object(bytes, path.string(), std::string(name), format, diagnostics);
}

std::string reference_key(const SharedObject::Reference& ref) {
    return ref.version.empty() ? ref.name : ref.name + "@" + ref.version;
}

} // namespace

bool Link::read_shared_dependencies() {
    const bool check = !options_.allow_shlib_undefined.value_or(options_.shared);
    const auto& root = options_.sysroot;
    const bool native = root.empty() && native_linux(object_.machine);
    const bool system_paths = (native || !root.empty()) && !options_.no_default_library_paths;
    const char* run_path = native ? std::getenv("LD_RUN_PATH") : nullptr;
    const char* library_path = native ? std::getenv("LD_LIBRARY_PATH") : nullptr;
    std::vector<Path> defaults;
    if (system_paths) {
        std::set<Path> visited;
        read_loader_paths(root, target_path(root, "/etc/ld.so.conf"), defaults, visited);
    }
    defaults.insert(defaults.end(), script_.search_directories.begin(), script_.search_directories.end());
    if (system_paths) {
        const auto multiarch = object_.machine == x86_64::em_x86_64 ? "x86_64-linux-gnu" : "aarch64-linux-gnu";
        for (const auto& path : {Path("/lib") / multiarch, Path("/usr/lib") / multiarch,
                                 Path("/lib64"), Path("/usr/lib64"), Path("/lib"), Path("/usr/lib")})
            defaults.push_back(target_path(root, path));
    }

    std::unordered_map<std::string, SharedObject*> loaded;
    std::map<std::string, Path> missing;
    std::vector<const SharedObject*> queue;
    const auto remember = [&](SharedObject& library) {
        loaded.try_emplace(library.name, &library);
        loaded.try_emplace(library.path.filename().string(), &library);
    };
    for (auto& library : shared_objects_) {
        remember(library);
        queue.push_back(&library);
    }
    const auto promote = [&](const SharedObject& parent, SharedObject& library) {
        if (!parent.copy_needed || library.direct || library.copy_needed) return;
        library.copy_needed = true;
        queue.push_back(&library);
    };

    for (std::size_t i = 0; i < queue.size(); ++i) {
        const auto& parent = *queue[i];
        if ((!check && !parent.copy_needed) || parent.needed.empty()) continue;
        const auto origin = origin_of(parent.path);
        std::vector<Path> directories;
        for (const auto& list : options_.link_paths) append_paths(directories, list, origin, root);
        for (const auto& list : options_.run_paths) append_paths(directories, list, origin, root, true);
        if (run_path && options_.link_paths.empty() && options_.run_paths.empty())
            append_paths(directories, run_path, origin);
        if (library_path) append_paths(directories, library_path, origin);
        if (parent.runpath) append_paths(directories, *parent.runpath, origin, root, true);
        else if (parent.rpath) append_paths(directories, *parent.rpath, origin, root, true);
        directories.insert(directories.end(), defaults.begin(), defaults.end());

        for (const auto& name : parent.needed) {
            if (const auto previous = loaded.find(name); previous != loaded.end()) {
                promote(parent, *previous->second);
                continue;
            }
            std::optional<SharedObject> found;
            const auto try_path = [&](const Path& path) {
                found = dependency_object(path, name, object_, diagnostics_);
                return found.has_value() || diagnostics_.errors();
            };
            if (const auto deferred = deferred_shared_paths_.find(name); deferred != deferred_shared_paths_.end())
                try_path(deferred->second);
            if (!found && !diagnostics_.errors()) {
                const Path named = expand_tokens(name, origin);
                if (named.is_absolute()) try_path(name.starts_with('/') ? target_path(root, named) : named);
                else std::ranges::any_of(directories, [&](const Path& dir) { return try_path(dir / named); });
            }
            if (diagnostics_.errors()) return false;
            if (!found) {
                missing.try_emplace(name, parent.path);
                continue;
            }
            missing.erase(name);
            depend(found->path);
            if (const auto previous = loaded.find(found->name); previous != loaded.end()) {
                loaded.try_emplace(name, previous->second);
                promote(parent, *previous->second);
                continue;
            }
            found->direct = false;
            found->copy_needed = parent.copy_needed;
            auto& library = shared_objects_.emplace_back(std::move(*found));
            remember(library);
            loaded.try_emplace(name, &library);
            queue.push_back(&library);
            index_shared(library, dependency_definitions_);
        }
    }
    for (const auto& [name, parent] : missing) {
        diagnostics_.warning({}, name + ", needed by " + parent.string() +
                                ", not found (try using -rpath or -rpath-link)");
    }
    for (const auto& library : shared_objects_) {
        if (!library.direct && library.copy_needed) index_shared(library, shared_definitions_);
    }
    if (run_path && *run_path && options_.run_paths.empty())
        options_.run_paths.emplace_back(run_path);
    return true;
}

bool Link::check_shared_undefined() {
    if (options_.allow_shlib_undefined.value_or(options_.shared)) return true;
    for (const auto& library : shared_objects_) {
        for (const auto& ref : library.references) {
            if (ref.weak) continue;
            const auto key = reference_key(ref);
            const auto* regular = find(ref.name);
            if ((regular && exported(*regular)) || shared_definitions_.contains(key) ||
                dependency_definitions_.contains(key)) continue;
            diagnostics_.command_error(library.path.string() + ": undefined reference to '" + key + "'");
        }
    }
    return !diagnostics_.errors();
}

} // namespace cross::linker
