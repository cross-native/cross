// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>
#include <cstdio>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <unwind.h>
#endif

#if TEST_MS_ABI
#define ABI __attribute__((ms_abi))
#else
#define ABI __attribute__((sysv_abi))
#endif

extern "C" {
ABI std::uint64_t frame_dynamic(std::uintptr_t);
ABI std::uint64_t frame_realigned(std::uintptr_t);
ABI std::uint64_t frame_probed();
ABI std::uint64_t frame_red_zone(std::uint64_t);
ABI std::uint64_t frame_manual_entry(std::uint64_t);
__attribute__((sysv_abi)) std::uint64_t frame_variadic_sysv(std::uint64_t, ...);
__attribute__((ms_abi)) std::uint64_t frame_variadic_win64(std::uint64_t, ...);
}

static std::uintptr_t expected_frame;
static bool saw_frame;
static bool unwound_frame;

#ifndef _WIN32
static _Unwind_Reason_Code inspect_frame(_Unwind_Context* context, void*) {
    if (saw_frame) {
        unwound_frame = true;
        return _URC_END_OF_STACK;
    }
    Dl_info symbol{};
    if (dladdr(reinterpret_cast<void*>(_Unwind_GetIP(context) - 1U), &symbol) &&
        reinterpret_cast<std::uintptr_t>(symbol.dli_saddr) == expected_frame) {
        saw_frame = true;
    }
    return _URC_NO_REASON;
}
#endif

extern "C" ABI std::uint64_t frame_observe() {
#ifdef _WIN32
    CONTEXT context{};
    RtlCaptureContext(&context);
    for (unsigned depth = 0; context.Rip && depth < 16; ++depth) {
        DWORD64 base{};
        const auto entry = RtlLookupFunctionEntry(context.Rip, &base, nullptr);
        if (saw_frame) {
            unwound_frame = entry != nullptr;
            break;
        }
        saw_frame = entry && (base + entry->BeginAddress == expected_frame);
        if (entry) {
            void* data{};
            DWORD64 establisher{};
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip, entry,
                             &context, &data, &establisher, nullptr);
        } else {
            context.Rip = *reinterpret_cast<DWORD64*>(context.Rsp);
            context.Rsp += 8;
        }
    }
#else
    _Unwind_Backtrace(inspect_frame, nullptr);
#endif
    return 3;
}

int main() {
    const auto check_frame = [](auto function, std::uint64_t expected, auto... arguments) {
        expected_frame = reinterpret_cast<std::uintptr_t>(function);
        saw_frame = unwound_frame = false;
        const auto result = function(arguments...);
        if (result == expected && saw_frame && unwound_frame) return true;
        std::fprintf(stderr, "expected %llu, got %llu, saw frame %d, unwound frame %d\n",
                     static_cast<unsigned long long>(expected),
                     static_cast<unsigned long long>(result), saw_frame, unwound_frame);
        return false;
    };
    if (!check_frame(frame_dynamic, 24, 8200)) return 1;
    if (!check_frame(frame_realigned, 29, 8200)) return 2;
    if (!check_frame(frame_probed, 91)) return 3;
    if (frame_red_zone(43) != 74) return 4;
#if TEST_MS_ABI
    if (frame_variadic_win64(3, std::uint64_t{5}, std::uint64_t{7}) != 15) return 5;
#else
    if (frame_variadic_sysv(3, std::uint64_t{5}, std::uint64_t{7}) != 15) return 5;
#endif
    register std::uint64_t preserved asm("rbx") = 0x37b591d2cafe04b1ULL;
    asm volatile("" : "+r"(preserved));
    const auto manual = frame_manual_entry(17);
    asm volatile("" : "+r"(preserved));
    if (manual != 112 || preserved != 0x37b591d2cafe04b1ULL) return 6;
}
