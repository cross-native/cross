// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[runtime_only, noinline]] global u32 test_entry();
global volatile u32 stub_observable;
[[runtime_only, noinline, section(".text.psp.stub"), link_name("sceKernelExitGame")]]
global void exit_stub() { stub_observable = 1u32; }
[[runtime_only, noinline, section(".text.boot"), link_name("_start")]]
global i32 start() {
    if (test_entry() != 0u32) { while (1) {} }
    exit_stub();
    return 0i32;
}
