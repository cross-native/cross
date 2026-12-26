// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/workers.hpp"

#include "common/continuation_task.hpp"

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#endif

namespace cross {
namespace {

// Both the frontend and backend process source-controlled recursion.
constexpr std::size_t compiler_stack_bytes =
    sizeof(void*) >= 8 ? std::size_t{512} << 20 : std::size_t{64} << 20;

struct Work {
    void (*run)(void*);
    void* data;

    void operator()() const {
        run(data);
        // The compiler entry runs on a worker stack too. Its frame
        // cache has the same lifetime as the caches of parallel jobs.
        continuation_frames::clear_cache();
    }
};

#if defined(_WIN32)
using Thread = HANDLE;

std::optional<Thread> start(Work& work) {
    const auto thread = CreateThread(nullptr, compiler_stack_bytes,
        [](LPVOID data) -> DWORD {
            (*static_cast<Work*>(data))();
            return 0;
        },
        &work, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!thread) return std::nullopt;
    return thread;
}

void join(Thread thread) {
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
}
#else
using Thread = pthread_t;

std::optional<Thread> start(Work& work) {
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0) return std::nullopt;
    pthread_attr_setstacksize(&attributes, compiler_stack_bytes);
    Thread thread;
    const auto result = pthread_create(&thread, &attributes,
        [](void* data) -> void* {
            (*static_cast<Work*>(data))();
            return nullptr;
        }, &work);
    pthread_attr_destroy(&attributes);
    if (result != 0) return std::nullopt;
    return thread;
}

void join(Thread thread) { pthread_join(thread, nullptr); }
#endif

} // namespace

void run_on_compiler_stack(void (*run)(void*), void* data) {
    Work work{run, data};
    if (const auto thread = start(work)) join(*thread);
    else work();
}

std::size_t worker_count(std::size_t count, unsigned jobs) {
    if (jobs == 0) {
#if defined(_WIN32)
        jobs = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
#else
        jobs = std::thread::hardware_concurrency();
#endif
        jobs = std::max(1U, jobs);
    }
    return std::min<std::size_t>(jobs, count);
}

void run_jobs(std::size_t count, unsigned jobs,
              const std::function<void(std::size_t)>& run) {
    const auto workers = worker_count(count, jobs);
    if (workers < 2) {
        for (std::size_t index = 0; index < count; ++index) run(index);
        return;
    }
    std::atomic<std::size_t> next{};
    std::exception_ptr failure;
    std::mutex failure_mutex;
    auto drain = [&] {
        try {
            for (;;) {
                const auto index = next.fetch_add(1, std::memory_order_relaxed);
                if (index >= count) break;
                run(index);
            }
        } catch (...) {
            const std::lock_guard lock(failure_mutex);
            if (!failure) failure = std::current_exception();
        }
    };
    Work work{[](void* data) {
        (*static_cast<decltype(drain)*>(data))();
    }, &drain};
    std::vector<Thread> threads;
    const auto extra = workers - 1;
    threads.reserve(extra);
    for (std::size_t worker = 0; worker < extra; ++worker) {
        const auto thread = start(work);
        if (!thread) break;
        threads.push_back(*thread);
    }
    drain();
    for (const auto thread : threads) join(thread);
    if (failure) std::rethrow_exception(failure);
}

} // namespace cross
