// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <cstring>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

template<class T>
bool replace_patch(std::uintptr_t address, T expected, T value) {
    if (!address) return false;
    auto* cell = reinterpret_cast<void*>(address);
    T before{};
    std::memcpy(&before, cell, sizeof(before));
    if (before != expected) return false;
#if defined(_WIN32)
    DWORD previous{};
    if (!VirtualProtect(cell, sizeof(value), PAGE_EXECUTE_READWRITE, &previous)) return false;
    std::memcpy(cell, &value, sizeof(value));
    FlushInstructionCache(GetCurrentProcess(), cell, sizeof(value));
    DWORD discarded{};
    return VirtualProtect(cell, sizeof(value), previous, &discarded) != 0;
#else
    const auto page_size = static_cast<std::uintptr_t>(sysconf(_SC_PAGESIZE));
    if (!page_size || (page_size & (page_size - 1))) return false;
    const auto page = address & ~(page_size - 1);
    const auto extent = ((address + sizeof(value) + page_size - 1) & ~(page_size - 1)) - page;
    if (mprotect(reinterpret_cast<void*>(page), extent, PROT_READ | PROT_WRITE | PROT_EXEC)) return false;
    std::memcpy(cell, &value, sizeof(value));
    __builtin___clear_cache(static_cast<char*>(cell), static_cast<char*>(cell) + sizeof(value));
    return mprotect(reinterpret_cast<void*>(page), extent, PROT_READ | PROT_EXEC) == 0;
#endif
}
