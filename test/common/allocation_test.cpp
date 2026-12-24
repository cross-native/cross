// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Objects of every size keep their contents and alignment while threads make
// them and free each other's, and memory freed at one size serves others or
// goes back to the system on request.

#include "common/allocation.hpp"

#include <algorithm>
#include <array>
#include <barrier>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <random>
#include <span>
#include <thread>
#include <utility>
#include <vector>

#ifndef __has_feature
#define __has_feature(name) 0
#endif
// A sanitizer keeps freed memory for a while.
#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__) && \
    !__has_feature(address_sanitizer) && !__has_feature(memory_sanitizer) && !__has_feature(thread_sanitizer)
#define MEASURES_REUSE
#include <fstream>
#include <sys/resource.h>
#endif

namespace {

void require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
}

struct Object {
    unsigned char* data;
    std::size_t size;
    unsigned char value;
};

Object make(std::size_t size, unsigned char value) {
    auto* data = static_cast<unsigned char*>(::operator new(size));
    require(reinterpret_cast<std::uintptr_t>(data) % __STDCPP_DEFAULT_NEW_ALIGNMENT__ == 0, "misaligned object");
    std::fill_n(data, size, value);
    return {data, size, value};
}

void drop(const Object& object) {
    require(std::all_of(object.data, object.data + object.size, [&](auto byte) { return byte == object.value; }),
            "an object changed");
    if (object.value & 1) ::operator delete(object.data);
    else ::operator delete(object.data, object.size);
}

void every_size() {
    std::vector<Object> objects;
    for (std::size_t round = 0; round < 3; ++round) {
        for (std::size_t size = 0; size < 9000; ++size)
            objects.push_back(make(size, static_cast<unsigned char>(size * 7 + round)));
        std::shuffle(objects.begin(), objects.end(), std::minstd_rand(1));
        while (objects.size() > 4000) {
            drop(objects.back());
            objects.pop_back();
        }
    }
    for (const auto& object : objects) drop(object);
}

// Each thread frees half of what the one before it made. A second set of
// threads takes over where the first ended.
void exchange() {
    constexpr std::size_t count = 6;
    std::array<std::vector<Object>, count> made;
    for (unsigned generation = 0; generation < 3; ++generation) {
        std::barrier barrier(static_cast<std::ptrdiff_t>(count));
        std::vector<std::jthread> threads;
        for (std::size_t id = 0; id < count; ++id) threads.emplace_back([&, id] {
            std::minstd_rand random(static_cast<unsigned>(id + 1 + generation * count));
            for (unsigned round = 0; round < 12; ++round) {
                for (unsigned n = 0; n < 4000; ++n) {
                    const auto width = random() % 14;
                    made[id].push_back(make(random() % (std::size_t{1} << width), static_cast<unsigned char>(random())));
                }
                barrier.arrive_and_wait();
                auto& others = made[(id + 1) % count];
                const auto half = others.size() / 2;
                for (const auto& object : std::span(others).first(half)) drop(object);
                barrier.arrive_and_wait();
                made[id].erase(made[id].begin(), made[id].begin() + static_cast<std::ptrdiff_t>(made[id].size() / 2));
            }
        });
    }
    for (const auto& objects : made)
        for (const auto& object : objects) drop(object);
}

void reuse() {
#ifdef MEASURES_REUSE
    const auto peak = [] {
        rusage usage{};
        getrusage(RUSAGE_SELF, &usage);
        return usage.ru_maxrss;
    };
    constexpr std::size_t total = std::size_t{64} << 20;
    const auto fill = [](std::size_t size) {
        std::vector<Object> objects;
        objects.reserve(total / 32);
        for (std::size_t n = 0; n < total / size; ++n) objects.push_back(make(size, 5));
        for (const auto& object : objects) drop(object);
    };
    fill(32);
    const auto first = peak();
    for (const std::size_t size : {48U, 640U, 208U, 5000U, 96U, 1500U}) fill(size);
    require(peak() - first < 48 * 1024, "freed objects do not serve other sizes");
#endif
}

// Objects of a thread that has ended, freed by this one, leave no memory
// behind, and what was given back serves again.
void give_back() {
    constexpr std::size_t count = 400000;
    std::vector<Object> objects;
    objects.reserve(count);
    const auto resident = [] {
        std::size_t pages = 0;
#ifdef MEASURES_REUSE
        std::size_t size;
        std::ifstream("/proc/self/statm") >> size >> pages;
#endif
        return pages * 4096;
    };
    for (unsigned round = 0; round < 3; ++round) {
        std::jthread([&] {
            for (std::size_t n = 0; n < count; ++n) objects.push_back(make(200, static_cast<unsigned char>(n)));
        }).join();
        const auto full = resident();
        for (const auto& object : objects) drop(object);
        objects.clear();
        cross::release_unused_memory();
#ifdef MEASURES_REUSE
        require(resident() + count * 150 < full, "freed memory stays with the process");
#else
        (void)full;
#endif
    }
}

} // namespace

int main() {
    every_size();
    exchange();
    reuse();
    give_back();
    return 0;
}
