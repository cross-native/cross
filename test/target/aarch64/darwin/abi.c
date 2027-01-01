// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef signed char i8;
typedef unsigned short u16;
typedef long i64;
typedef __int128 i128;
typedef unsigned words __attribute__((vector_size(16)));
typedef unsigned char bytes __attribute__((vector_size(2)));
struct pair { double a, b; };
struct vector_record { words v; };
struct block { i64 a, b, c, d; };

extern struct block x_fixed(i8, i128, struct block, words, struct pair,
                            i64, i64, i64, i64, i8, u16, i8, int);
extern bytes x_pair(bytes);
extern i8 x_narrow(int);
extern int x_count(int, ...);

struct block c_fixed(i8 tag, i128 key, struct block data, words lanes,
                     struct pair p, i64 a, i64 b, i64 c, i64 d,
                     i8 low, u16 mid, i8 high, int last) {
    data.a += tag + low + high + mid + last;
    data.b += (i64)(key >> 80) + lanes[3];
    data.c += (i64)(p.a + p.b);
    data.d += a + b + c + d;
    return data;
}

bytes c_pair(bytes input) {
    input[1] += 3;
    return input;
}

// A homogeneous vector aggregate after one slot must start at sp+16.
int c_record(int tag, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, tag);
    int n = __builtin_va_arg(ap, int);
    struct vector_record r = __builtin_va_arg(ap, struct vector_record);
    int last = __builtin_va_arg(ap, int);
    __builtin_va_end(ap);
    return tag != 3 || n != 27 || r.v[1] != 7 || last != 72;
}

int c_count(int tag, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, tag);
    int n = __builtin_va_arg(ap, int);
    double f = __builtin_va_arg(ap, double);
    i128 key = __builtin_va_arg(ap, i128);
    words lanes = __builtin_va_arg(ap, words);
    struct block data = __builtin_va_arg(ap, struct block);
    __builtin_va_end(ap);
    return tag != 4 || n != 28 || f != 4.5 || key != ((i128)21 << 80) + 1 ||
           lanes[2] != 9 || data.b != 40;
}

int main(void) {
    i128 key = (i128)21 << 80;
    struct block data = {10, 40, 70, 80};
    words lanes = {5, 7, 9, 11};
    struct block r = x_fixed(-5, key, data, lanes, (struct pair){2.5, 5.5},
                             2, 3, 4, 5, -11, 60000, -13, 100);
    if (r.a != 120152 || r.b != 104 || r.c != 86 || r.d != 108) return 1;
    if (x_narrow(511) != -1) return 2;
    bytes b = x_pair((bytes){11, 17});
    if (b[0] != 12 || b[1] != 20) return 3;
    if (x_count(3, 27, 3.5, key, lanes, data)) return 4;
    register long nr asm("x8") = 64;
    register long fd asm("x0") = 1;
    register const char *msg asm("x1") = "ok\n";
    register long size asm("x2") = 3;
    asm volatile("svc 0" : "+r"(fd) : "r"(nr), "r"(msg), "r"(size) : "memory");
    return fd != size;
}
