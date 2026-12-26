// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The trampolines' argument registers are unused by the test entries.
extern "C" int test_entry();
extern "C" double ms_entry();
extern "C" unsigned long long sw_canary_call(int (*)(), unsigned, unsigned, unsigned);
extern "C" double sw_canary_call_ms(double (*)(), double, unsigned);

#ifdef CHECK_FIXED
// Neither SysV boundary needs the two reserved registers.
extern "C" unsigned watch(unsigned, unsigned, double, double);
asm(R"(
    .text
watch:
    subq $8, %rsp
    movl $77, %r11d
    movd %r11d, %xmm5
    call outer
    addq $8, %rsp
    movd %xmm5, %ecx
    addl %ecx, %eax
    addl %r11d, %eax
    ret
)");
#endif

int main() {
#ifdef CHECK_FIXED
    if (watch(7, 9, 3, 4) != 82 + 2 * 77) return 2;
#endif
#ifdef CHECK_MS
    return sw_canary_call_ms(ms_entry, 0, 0) != 0;
#else
    return sw_canary_call(test_entry, 0, 0, 0) != 0;
#endif
}
