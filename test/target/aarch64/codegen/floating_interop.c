// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The C side of floating_interop.x, compiled by Clang: AAPCS64 functions
// with floating arguments and results in SIMD and floating-point registers
// and on the stack, homogeneous aggregates, and records of floating members
// in general registers and by reference, which Cross code calls and which
// call Cross functions and a Cross function pointer.

typedef unsigned long long u64;
typedef unsigned int u32;

struct vec3 {
    float x, y, z;
};

struct quad {
    double v[4];
};

struct mixed {
    double a;
    float b;
};

struct five {
    double v[5];
};

// The copy that Clang calls for records, which freestanding code supplies.
void *memcpy(void *to, const void *from, unsigned long size) {
    volatile unsigned char *destination = to;
    const volatile unsigned char *source = from;
    for (unsigned long index = 0; index < size; ++index) destination[index] = source[index];
    return to;
}

double cross_mix(double a, float b, int c, double d, long long e, float f);
double cross_many(double a1, double a2, double a3, double a4, double a5, double a6, double a7,
                  double a8, double a9, float a10, double a11);
struct vec3 cross_scale(struct vec3 v, float factor);
double cross_quad(struct quad q, struct mixed m, struct five f);
float cross_pressure(float seed);
u64 cross_bits(double x);

typedef double (*binary)(double, double);

double c_mix(double a, float b, int c, double d, long long e, float f) {
    return a + b * 2.0f + c * 3.0 + d * 4.0 + e * 5.0 + f * 6.0f;
}

double c_many(double a1, double a2, double a3, double a4, double a5, double a6, double a7,
              double a8, double a9, float a10, double a11) {
    return a1 + a2 * 2 + a3 * 3 + a4 * 4 + a5 * 5 + a6 * 6 + a7 * 7 + a8 * 8 + a9 * 9 +
           a10 * 10 + a11 * 11;
}

struct vec3 c_cross(struct vec3 u, struct vec3 v) {
    struct vec3 r = {u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
    return r;
}

struct quad c_reverse(struct quad q) {
    struct quad r = {{q.v[3], q.v[2], q.v[1], q.v[0]}};
    return r;
}

struct mixed c_mixed(struct mixed m) {
    struct mixed r = {m.a * 2, m.b + 1};
    return r;
}

double c_five(struct five f) {
    return f.v[0] + f.v[1] * 2 + f.v[2] * 3 + f.v[3] * 4 + f.v[4] * 5;
}

double c_apply(binary f, double x, double y) {
    return f(x, y) + f(y, x);
}

u64 c_bits(double x) {
    union {
        double d;
        u64 u;
    } cell = {x};
    return cell.u;
}

double c_signaling(void) {
    union {
        u64 u;
        double d;
    } cell = {0x7ff0000000000123ull};
    return cell.d;
}

// Values that stay in d8-d15 across a Cross call, which must preserve them.
double c_keep(double x) {
    double a = x + 1, b = x * 2, c = x + 3, d = x * 4, e = x + 5, f = x * 6, g = x + 7,
           h = x * 8;
    double t = cross_pressure((float)x);
    return ((((((a * t + b) * t + c) * t + d) * t + e) * t + f) * t + g) * t + h;
}

int c_checks(void) {
    if (cross_mix(1.0, 2.0f, 3, 4.0, 5, 6.0f) != 1 + 4 + 9 + 16 + 25 + 36) return 1;
    if (cross_many(1, 2, 3, 4, 5, 6, 7, 8, 9, 10.0f, 11) != 506) return 2;
    struct vec3 v = {1.0f, -2.0f, 0.5f};
    struct vec3 s = cross_scale(v, 4.0f);
    if (s.x != 4.0f || s.y != -8.0f || s.z != 2.0f) return 3;
    struct quad q = {{1, 2, 3, 4}};
    struct mixed m = {0.5, 0.25f};
    struct five f = {{1, 1, 1, 1, 1}};
    if (cross_quad(q, m, f) != 1 + 4 + 9 + 16 + 0.5 + 0.25 + 15) return 4;
    if (c_keep(2.0) != 3 + 4 + 5 + 8 + 7 + 12 + 9 + 16) return 5;
    if (cross_bits(c_signaling()) != 0x7ff0000000000123ull) return 6;
    return 0;
}
