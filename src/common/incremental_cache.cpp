// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/incremental_cache.hpp"

#include "common/options.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <fstream>
#include <ranges>
#include <tuple>
#include <vector>

#ifdef __linux__
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace cross::incremental {

std::uint64_t digest(std::string_view bytes) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto byte : bytes) hash = (hash ^ static_cast<unsigned char>(byte)) * 1099511628211ULL;
    return hash;
}

DiskCache::DiskCache(const CompilerOptions& options)
    : limit_(resolved_unsigned(options, "f.incremental-cache-size", default_size)) {
    const auto path = resolved_text(options, "f.incremental-cache");
    if (!path.empty() && limit_) root_ = std::filesystem::path(path) / "cross-cache-v1";
}

#ifdef __linux__
namespace {

namespace fs = std::filesystem;
using Path = fs::path;
constexpr std::uint64_t max_file = 128 * 1024 * 1024;

struct Descriptor {
    explicit Descriptor(const Path& path, int flags) : fd(::open(path.c_str(), flags | O_CLOEXEC)) {}
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    ~Descriptor() { if (fd >= 0) ::close(fd); }

    Path path() const { return Path("/proc/self/fd") / std::to_string(fd); }
    int fd;
};

struct Lock {
    explicit Lock(const Path& root) : directory(root, O_RDONLY | O_DIRECTORY) {
        if (directory.fd < 0) return;
        int status;
        do status = ::flock(directory.fd, LOCK_EX); while (status < 0 && errno == EINTR);
        acquired = status == 0;
    }

    Descriptor directory;
    bool acquired{};
};

std::optional<std::string> load(const Path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 0 || size > static_cast<std::streamoff>(max_file)) return {};
    std::string bytes(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    if (!input.read(bytes.data(), size)) return {};
    return bytes;
}

bool write(const Path& path, std::string_view bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    return output.good();
}

struct Entry {
    Path path;
    fs::file_time_type stamp;
    std::uintmax_t size;
};

// When the previous compile opened the cache, marked by the time of .session.
// Records written or read since then make way only for a lowered limit, never
// for a new entry, so a working set larger than the limit keeps the part that
// fits instead of evicting what the next build reads first.
fs::file_time_type kept_since(const Path& root) {
    static const auto since = [&] {
        const auto marker = root / ".session";
        std::error_code error;
        const auto previous = fs::last_write_time(marker, error);
        const bool marked = !error;
        auto start = fs::file_time_type::clock::now();
        if (write(marker, {}) && ::utimensat(AT_FDCWD, marker.c_str(), nullptr, 0) == 0)
            start = fs::last_write_time(marker, error);
        return marked && !error ? std::min(previous, start) : start;
    }();
    return since;
}

// Set once only kept records remain, so a write that does not fit skips the
// directory scan.
std::atomic<bool> full{};

bool erase(const Path& path, std::error_code& error) {
    fs::remove(path, error);
    return !error;
}

// Remove only empty namespaces. A live handle to a removed directory stays
// tied to its old inode, even if another process recreates the same name.
bool prune(Path directory, const Path& root, const Path& keep, std::error_code& error) {
    while (directory != root && directory != keep) {
        if (directory == keep.parent_path() || !fs::exists(directory, error) ||
            error || !fs::is_empty(directory, error)) return !error;
        if (!erase(directory, error)) return false;
        directory = directory.parent_path();
    }
    return true;
}

std::optional<std::uint64_t> trim(const Path& root, const Path& keep,
                                  std::uint64_t limit, std::uint64_t incoming,
                                  std::optional<std::uint64_t> known) {
    if (known && *known <= limit - incoming) return known;
    std::error_code error;
    std::vector<Entry> records, manifests;
    std::vector<Path> directories;
    std::uint64_t size = 0, record_size = 0;
    for (fs::recursive_directory_iterator it(root, error), end; !error && it != end;
         it.increment(error)) {
        const auto name = it->path().filename().string();
        const auto type = it->symlink_status(error).type();
        if (type == fs::file_type::directory && name.starts_with("n-")) {
            directories.push_back(it->path());
            continue;
        }
        it.disable_recursion_pending();
        if (type != fs::file_type::regular || (name != "inputs" && !name.starts_with("r-"))) continue;
        const auto bytes = it->file_size(error);
        if (error) break;
        const auto stamp = it->last_write_time(error);
        if (error) break;
        size += bytes;
        if (name != "inputs") record_size += bytes;
        (name == "inputs" ? manifests : records).push_back({it->path(), stamp, bytes});
    }
    if (error) return {};
    if (size <= limit - incoming) return size;

    // Reserve headroom on pressure to amortize the directory scan.
    const auto goal = std::min(limit - incoming, size - record_size / 8);
    for (const auto& directory : std::views::reverse(directories))
        if (!prune(directory, root, keep, error)) return {};
    const auto oldest = [](const Entry& a, const Entry& b) {
        return std::tie(a.stamp, a.path) < std::tie(b.stamp, b.path);
    };
    std::ranges::sort(records, oldest);
    std::ranges::sort(manifests, oldest);

    const auto remove = [&](const Entry& entry) {
        if (!erase(entry.path, error)) return false;
        size -= entry.size;
        return prune(entry.path.parent_path(), root, keep, error);
    };
    // An unused manifest can be reclaimed once it has no dependent records
    // or child namespaces. Keep the current writer's ancestors.
    const auto since = kept_since(root);
    for (const auto& record : records) {
        if (size <= goal) break;
        if (record.stamp >= since && size <= limit) {
            full = true;
            break;
        }
        if (!remove(record)) return {};
    }
    // Children have to be checked before parents. Paths are nested only for
    // compiler, context and layout identities.
    while (size > goal) {
        const auto before = size;
        for (const auto& manifest : manifests) {
            const auto parent = manifest.path.parent_path();
            if (size <= goal) break;
            if (parent == keep || std::mismatch(parent.begin(), parent.end(), keep.begin(), keep.end()).first
                                  == parent.end()) continue;
            if (!fs::exists(manifest.path, error)) {
                if (error) return {};
                continue;
            }
            fs::directory_iterator entries(parent, error), end;
            if (error || entries == end) return {};
            if (entries->path() != manifest.path) continue;
            entries.increment(error);
            if (error) return {};
            if (entries == end && !remove(manifest)) return {};
        }
        if (size == before) break;
    }
    return size;
}

std::optional<std::uint64_t> saved_size(const Path& path) {
    auto text = load(path);
    if (!text || text->empty() || text->back() != '\n') return {};
    std::uint64_t value{};
    const auto end = text->data() + text->size() - 1;
    const auto result = std::from_chars(text->data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end) return {};
    return value;
}

// The directory lock serializes size accounting, eviction and publication.
// Removing the count before any mutation forces a rescan after interruption.
std::optional<std::uint64_t> prepare(const Path& root, const Path& keep,
                                     std::uint64_t limit, std::uint64_t incoming) {
    if (incoming > limit || incoming > max_file) return {};
    const auto state = root / ".size";
    const auto known = saved_size(state);
    std::error_code error;
    if (!erase(state, error) || !erase(root / ".pending", error)) return {};
    return trim(root, keep, limit, incoming, known);
}

bool publish(const Path& root, const Path& path, std::string_view bytes,
             std::uint64_t limit) {
    if (const auto known = full ? saved_size(root / ".size") : std::nullopt;
        known && *known <= limit && bytes.size() <= limit && *known > limit - bytes.size())
        return false;
    const auto size = prepare(root, path.parent_path(), limit, bytes.size());
    if (!size) return false;
    const auto stage = root / ".pending";
    std::error_code error;
    bool published = false;
    auto total = *size;
    if (total <= limit - bytes.size()) {
        const auto previous = fs::file_size(path, error);
        const auto replaced = error ? 0 : previous;
        if ((!error || error == std::errc::no_such_file_or_directory) && write(stage, bytes)) {
            fs::rename(stage, path, error);
            published = !error;
            if (published) total = total + bytes.size() - replaced;
        }
        if (!erase(stage, error)) return false;
    }
    write(root / ".size", std::to_string(total) + '\n');
    return published;
}

} // namespace

struct DiskCache::Directory {
    explicit Directory(Path path) : name(std::move(path)), fd(name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW) {}
    Path name;
    Descriptor fd;
};

struct DiskCache::File {
    explicit File(const Path& path) : fd(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK) {}
    Descriptor fd;
};

DiskCache::Namespace DiskCache::open(std::string_view context) const {
    if (root_.empty()) return {};
    std::error_code error;
    fs::create_directories(root_, error);
    if (error) return {};
    const auto root = std::make_shared<Directory>(root_);
    if (root->fd.fd < 0) return {};
    {
        Lock lock(root_);
        if (!lock.acquired) return {};
        kept_since(root_);
        if (const auto size = prepare(root_, root_, limit_, 0))
            write(root_ / ".size", std::to_string(*size) + '\n');
        else return {};
    }
    static const auto executable = load("/proc/self/exe");
    if (!executable || executable->empty()) return {};
    return intern(intern(root, *executable), context);
}

DiskCache::Namespace DiskCache::intern(const Namespace& parent, std::string_view context) const {
    if (!parent) return {};
    Lock lock(root_);
    std::error_code error;
    if (!lock.acquired || !fs::equivalent(parent->name, parent->fd.path(), error)) return {};
    const auto path = parent->name / ("n-" + std::to_string(digest(context)));
    const auto manifest = path / "inputs";
    if (const auto previous = load(manifest)) {
        if (*previous != context) return {};
        fs::last_write_time(manifest, fs::file_time_type::clock::now(), error);
    } else {
        fs::create_directory(path, error);
        if (error || !publish(root_, manifest, context, limit_)) {
            fs::remove(path, error);
            return {};
        }
    }
    auto result = std::make_shared<Directory>(path);
    return result->fd.fd < 0 ? Namespace{} : std::move(result);
}

std::optional<DiskCache::Record> DiskCache::read(const Namespace& directory,
                                                  std::string_view key) const {
    auto file = std::make_shared<File>(directory->fd.path() / ("r-" + std::to_string(digest(key))));
    struct stat info{};
    if (::fstat(file->fd.fd, &info) != 0 || !S_ISREG(info.st_mode)) return {};
    auto bytes = load(file->fd.path());
    if (!bytes) return {};
    Record result;
    result.bytes = std::move(*bytes);
    result.file = std::move(file);
    result.root = root_;
    return result;
}

void DiskCache::Record::hit() const {
    Lock lock(root);
    if (lock.acquired) {
        const timespec times[] = {{0, UTIME_OMIT}, {0, UTIME_NOW}};
        ::futimens(file->fd.fd, times);
    }
}

void DiskCache::store(const Namespace& directory, std::string_view key, std::string_view bytes) const {
    Lock lock(root_);
    std::error_code error;
    if (lock.acquired && fs::equivalent(directory->name, directory->fd.path(), error))
        publish(root_, directory->name / ("r-" + std::to_string(digest(key))), bytes, limit_);
}

#else

DiskCache::Namespace DiskCache::open(std::string_view) const { return {}; }
DiskCache::Namespace DiskCache::intern(const Namespace&, std::string_view) const { return {}; }
std::optional<DiskCache::Record> DiskCache::read(const Namespace&, std::string_view) const { return {}; }
void DiskCache::Record::hit() const {}
void DiskCache::store(const Namespace&, std::string_view, std::string_view) const {}

#endif
} // namespace cross::incremental
