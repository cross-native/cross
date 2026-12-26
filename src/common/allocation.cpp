// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The global allocation functions of the tools. A compilation makes and
// frees hundreds of millions of small objects, many of them on different
// threads. Each thread leases a heap that cuts spans of 8 KiB into objects of
// one size class; an object that another thread frees returns through a list
// of its heap, and a span without objects can serve any class and heap.
// Larger objects come from malloc.

#include "common/allocation.hpp"

#ifndef __has_feature
#define __has_feature(name) 0
#endif

#if defined(__linux__) && defined(__LP64__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__) && \
    !__has_feature(address_sanitizer) && !__has_feature(memory_sanitizer) && !__has_feature(thread_sanitizer)

#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <new>

#include <malloc.h>
#include <sys/mman.h>

namespace {

// A few long-lived declarations can pin spans of otherwise dead syntax.
// Use the smallest span that holds every size class, keeping the number
// of descriptors fixed. Allocations beyond the arena fall back to malloc.
constexpr std::size_t span_bits = 13, span_size = std::size_t{1} << span_bits;
constexpr std::size_t arena_size = span_size << 20, step = std::size_t{1} << 22;

// Classes 16 bytes apart up to 256, then four for each power of two.
constexpr std::size_t largest = 8192, class_count = 17 + 4 * 5;
static_assert(largest <= span_size);
constexpr std::size_t class_of(std::size_t size) {
    if (size <= 256) return (size + 15) / 16;
    const auto width = static_cast<std::size_t>(std::bit_width(size - 1));
    return 4 * width - 19 + ((size - 1) >> (width - 3) & 3);
}
constexpr std::size_t size_of(std::size_t id) {
    if (id < 17) return id ? id * 16 : 16;
    const auto quarter = std::size_t{64} << (id - 17) / 4;
    return (4 + (id - 17) % 4 + 1) * quarter;
}
static_assert([] {
    for (std::size_t size = 1; size <= largest; ++size) {
        const auto id = class_of(size);
        if (id >= class_count || size_of(id) < size || (id > 1 && size_of(id - 1) >= size)) return false;
    }
    return size_of(class_count - 1) == largest;
}());

struct Node {
    Node* next;
};

struct Heap;

struct Span {
    Node* free{};
    // The part that no object has used yet.
    char* at{};
    char* end{};
    Heap* heap{};
    std::uint32_t objects{};
    std::uint32_t id{};
    // Neighbors in the heap's list, or the next free span.
    Span* next{};
    Span* previous{};
    // Current or in the heap's list. A full span is neither.
    bool listed{};
};

struct Heap {
    // By class: the span that serves it, others with room, and objects
    // that other threads freed.
    std::array<Span*, class_count> current{};
    std::array<Span*, class_count> partial{};
    std::array<std::atomic<Node*>, class_count> returned{};
    Heap* next{};
};

// Before the arena exists, no object lies behind this address.
constinit std::atomic<std::uintptr_t> arena{std::uintptr_t{1} << 62};
constinit std::array<Span, arena_size / span_size> spans{};
constinit Span nothing{};

// What the heaps share.
constinit std::mutex shared;
constinit std::size_t used{}, accessible{};
// Those of the second kind hold no memory.
constinit Span* free_spans{};
constinit Span* empty_spans{};
constinit Heap* idle_heaps{};
constinit std::atomic<bool> exhausted{};

constinit thread_local Heap* own{};

// Returns the heap at the end of the thread. What its other destructors
// free after that goes the way of another thread's objects.
struct Lease {
    Lease() noexcept {}
    Lease(const Lease&) = delete;
    Lease& operator=(const Lease&) = delete;
    ~Lease() {
        const std::lock_guard lock(shared);
        own->next = idle_heaps;
        idle_heaps = own;
        own = nullptr;
    }
};

Heap* lease_heap() {
    {
        const std::lock_guard lock(shared);
        if (idle_heaps) {
            own = idle_heaps;
            idle_heaps = own->next;
        }
    }
    if (!own) {
        void* memory = std::malloc(sizeof(Heap));
        if (!memory) return nullptr;
        own = new (memory) Heap;
        own->current.fill(&nothing);
    }
    thread_local Lease lease;
    return own;
}

Span* take_span() {
    const std::lock_guard lock(shared);
    for (auto** pool : {&free_spans, &empty_spans})
        if (auto* span = *pool) {
            *pool = span->next;
            return span;
        }
    if (used == accessible) {
        if (!accessible) {
            void* base = mmap(nullptr, arena_size + span_size, PROT_NONE,
                              MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
            if (base == MAP_FAILED) return nullptr;
            arena = (reinterpret_cast<std::uintptr_t>(base) + span_size - 1) & ~(span_size - 1);
        }
        if (accessible == arena_size ||
            mprotect(reinterpret_cast<void*>(arena + accessible), step, PROT_READ | PROT_WRITE)) return nullptr;
        accessible += step;
    }
    auto* span = &spans[used >> span_bits];
    used += span_size;
    return span;
}

void list(Span& span) {
    auto& head = span.heap->partial[span.id];
    span.listed = true;
    span.previous = nullptr;
    span.next = head;
    if (head) head->previous = &span;
    head = &span;
}

void unlist(Span& span) {
    (span.previous ? span.previous->next : span.heap->partial[span.id]) = span.next;
    if (span.next) span.next->previous = span.previous;
}

[[gnu::noinline]] void retire(Span& span, bool locked) {
    if (span.heap->current[span.id] == &span) return;
    if (span.listed) unlist(span);
    if (!locked) shared.lock();
    span.next = free_spans;
    free_spans = &span;
    if (!locked) shared.unlock();
}

void put(Span& span, Node* node, bool locked = false) {
    node->next = span.free;
    span.free = node;
    if (--span.objects == 0) retire(span, locked);
    else if (!span.listed) list(span);
}

Span& span_of(std::uintptr_t offset) { return spans[offset >> span_bits]; }

// Takes back what other threads freed of one class of a heap.
void collect(Heap& heap, std::size_t id, bool locked = false) {
    for (auto* node = heap.returned[id].exchange(nullptr, std::memory_order_acquire); node;) {
        auto* next = node->next;
        put(span_of(reinterpret_cast<std::uintptr_t>(node) - arena), node, locked);
        node = next;
    }
}

// The first object of a span with room, which becomes the current one.
[[gnu::noinline]] void* refill(std::size_t id) {
    if (exhausted.load(std::memory_order_relaxed)) return nullptr;
    auto* heap = own ? own : lease_heap();
    if (!heap) return nullptr;
    const auto size = size_of(id);
    auto* span = heap->current[id];
    if (span->at == span->end) {
        if (span != &nothing) span->listed = false;
        heap->current[id] = &nothing;
        collect(*heap, id);
        if ((span = heap->partial[id])) {
            unlist(*span);
        } else {
            span = take_span();
            if (!span) {
                exhausted = true;
                return nullptr;
            }
            const auto start = arena + (static_cast<std::size_t>(span - spans.data()) << span_bits);
            *span = {.at = reinterpret_cast<char*>(start), .heap = heap, .id = static_cast<std::uint32_t>(id)};
            span->end = span->at + span_size / size * size;
        }
        span->listed = true;
        heap->current[id] = span;
    }
    ++span->objects;
    if (auto* node = span->free) {
        span->free = node->next;
        return node;
    }
    auto* object = span->at;
    span->at += size;
    return object;
}

void* allocate(std::size_t size) {
    if (size <= largest) {
        const auto id = class_of(size);
        if (auto* heap = own) {
            auto& span = *heap->current[id];
            if (auto* node = span.free) {
                span.free = node->next;
                ++span.objects;
                return node;
            }
        }
        if (auto* object = refill(id)) return object;
    }
    while (true) {
        if (auto* object = std::malloc(size ? size : 1)) return object;
        const auto handler = std::get_new_handler();
        if (!handler) throw std::bad_alloc();
        handler();
    }
}

void release(void* object) noexcept {
    const auto offset = reinterpret_cast<std::uintptr_t>(object) - arena.load(std::memory_order_relaxed);
    if (offset >= arena_size) {
        std::free(object);
        return;
    }
    auto& span = span_of(offset);
    auto* node = static_cast<Node*>(object);
    if (span.heap == own) {
        put(span, node);
        return;
    }
    auto& returned = span.heap->returned[span.id];
    node->next = returned.load(std::memory_order_relaxed);
    while (!returned.compare_exchange_weak(node->next, node, std::memory_order_release, std::memory_order_relaxed)) {}
}

} // namespace

void cross::release_unused_memory() {
    {
        const std::lock_guard lock(shared);
        for (auto* heap = idle_heaps; heap; heap = heap->next)
            for (std::size_t id = 0; id < class_count; ++id) collect(*heap, id, true);
        while (auto* span = free_spans) {
            free_spans = span->next;
            madvise(reinterpret_cast<void*>(arena + (static_cast<std::size_t>(span - spans.data()) << span_bits)),
                    span_size, MADV_DONTNEED);
            span->next = empty_spans;
            empty_spans = span;
        }
    }
    malloc_trim(0);
}

void* operator new(std::size_t size) { return allocate(size); }
void* operator new[](std::size_t size) { return allocate(size); }
void operator delete(void* object) noexcept { release(object); }
void operator delete[](void* object) noexcept { release(object); }
void operator delete(void* object, std::size_t) noexcept { release(object); }
void operator delete[](void* object, std::size_t) noexcept { release(object); }

#else

void cross::release_unused_memory() {}

#endif
