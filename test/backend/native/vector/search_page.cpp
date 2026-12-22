// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstddef>
#include <cstdint>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" {
std::uintptr_t page_less(const std::uint32_t*, std::uintptr_t, std::uint32_t);
std::uintptr_t page_not_equal(const std::uint8_t*, std::uintptr_t, std::uint8_t);
std::uintptr_t page_above(const std::int64_t*, std::uintptr_t, std::int64_t);
}

namespace {

// The end of a readable page; the next page cannot be read.
std::byte* page_end() {
#if defined(_WIN32)
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    const std::size_t size = info.dwPageSize;
    auto* base = static_cast<std::byte*>(
        VirtualAlloc(nullptr, 2 * size, MEM_RESERVE, PAGE_NOACCESS));
    if (!base || !VirtualAlloc(base, size, MEM_COMMIT, PAGE_READWRITE)) return nullptr;
#else
    const auto size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* pages = mmap(nullptr, 2 * size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (pages == MAP_FAILED || mprotect(pages, size, PROT_READ | PROT_WRITE)) return nullptr;
    auto* base = static_cast<std::byte*>(pages);
#endif
    return base + size;
}

// Fills LENGTH elements up to the page's end; the last one stops the search.
template<class T, class Search>
bool stops(std::byte* end, std::size_t length, T other, T last, Search search) {
    auto* values = reinterpret_cast<T*>(end) - length;
    for (std::size_t index = 0; index + 1 < length; ++index) values[index] = other;
    values[length - 1] = last;
    return search(values, length + 64) == length - 1;
}

} // namespace

int main() {
    auto* end = page_end();
    if (!end) return 2;
    for (std::size_t length = 1; length <= 70; ++length) {
        if (!stops<std::uint32_t>(end, length, 1, 7, [](auto* values, auto count) {
                return page_less(values, count, 5);
            }) ||
            !stops<std::uint8_t>(end, length, 1, 7, [](auto* values, auto count) {
                return page_not_equal(values, count, 7);
            }) ||
            !stops<std::int64_t>(end, length, 9, -7, [](auto* values, auto count) {
                return page_above(values, count, 5);
            })) {
            return 1;
        }
    }
    return 0;
}
