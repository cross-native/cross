// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>
#include <thread>

#if TEST_MS_ABI
#define TEST_ABI __attribute__((ms_abi))
#else
#define TEST_ABI __attribute__((sysv_abi))
#endif

extern "C" {
std::int64_t external_data = 19;
thread_local std::int64_t external_tls = 30;
TEST_ABI std::int64_t external_function(std::int64_t value) { return value * 2; }
TEST_ABI std::int64_t relocation_models_entry();
TEST_ABI std::int64_t* relocation_address_entry();
TEST_ABI std::int64_t tls_models_entry();
TEST_ABI std::int64_t* tls_address_entry();
TEST_ABI std::int64_t* tls_external_address_entry();
}

int main() {
    if (relocation_models_entry() != 44 ||
        relocation_address_entry() != &external_data) return 1;
    *relocation_address_entry() = 21;
    if (relocation_models_entry() != 48) return 2;

    auto* const local = tls_address_entry();
    if (*local != 5 || tls_external_address_entry() != &external_tls ||
        tls_models_entry() != 36 || *local != 6) return 3;
    bool worker_ok = false;
    std::thread worker([&] {
        auto* const worker_local = tls_address_entry();
        external_tls = 40;
        worker_ok = worker_local != local && *worker_local == 5 &&
                    tls_external_address_entry() == &external_tls &&
                    tls_models_entry() == 46 && *worker_local == 6;
    });
    worker.join();
    return worker_ok && tls_models_entry() == 37 && *local == 7 ? 0 : 4;
}
