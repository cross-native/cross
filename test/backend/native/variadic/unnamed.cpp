// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Read the SysV vector count before the prologue can overwrite it.
extern "C" [[gnu::sysv_abi, gnu::naked]] int vector_count(...) {
    asm("movzbl %al, %eax\n\tret");
}

struct pair { int left, right; };
extern "C" [[gnu::sysv_abi]] int sum(...);
extern "C" [[gnu::sysv_abi]] int count(...);
extern "C" [[gnu::sysv_abi]] int variadic_entry();

int main() {
    if (count(1, 2, 3, 4, 5, 6, 7, 0) != 7) return 6;
    if (sum(1.5f, pair{11, 17}, -9, 2.5, 3.5, 4.5, 5.5, 6.5, 7.5, 8.5, 9.5) != 171)
        return 7;
    return variadic_entry();
}
