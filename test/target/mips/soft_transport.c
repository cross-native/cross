// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Transport only: union bit copies need no software floating runtime.
union transport_bits { double number; unsigned long long word; };
double c_soft_return(unsigned high, unsigned low) {
    union transport_bits r;
    r.word = ((unsigned long long)high << 32) | low;
    return r.number;
}
double c_soft_echo(unsigned tag, double number) { return number; }
double x_soft_return(unsigned high, unsigned low);
double x_soft_echo(unsigned tag, double number);
unsigned c_soft_calls(void) {
    union transport_bits r;
    r.number = x_soft_return(0xc0040000u,0x80000001u);
    if (r.word != 0xc004000080000001ull) return 1;
    r.number = x_soft_echo(9, r.number);
    return r.word != 0xc004000080000001ull;
}
