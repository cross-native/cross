// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef union { float f; unsigned u; } Single;
typedef union { double f; unsigned long long u; } Double;

double cross_value(float, int, double, float, double, double, int, int, float, double);
float cross_single(double, float);
int cross_check(void);
double cross_sum(double, double, double);
float cross_product(float, float, float);
double cross_double_product(double, double, double);
float cross_scale(int);
float cross_scale_signed(int);
double cross_difference(double, double, double);
int cross_order(double, double, int);
double cross_quotient(double, double, double);
float cross_narrow(double, double);
double cross_local_quad(unsigned long long, unsigned long long);

double external_value(float x, int tag, double y, float z, double a, double b,
                      int u, int v, float t, double d) {
    if (((Single){x}).u != 0xc0000000 || tag != 19 ||
        ((Double){y}).u != 0x4012000000000000ULL || ((Single){z}).u != 0x3fc00000 ||
        ((Double){a}).u != 0xbff0000000000001ULL || ((Double){b}).u != 0x4000000000000000ULL ||
        u != 99 || v != 11 || ((Single){t}).u != 0x3f000000 || ((Double){d}).u != 0x4010000000000000ULL)
        return 0;
    return a;
}

float external_single(double x, float y) {
    return ((Double){x}).u == 0xbff0000000000001ULL ? y : 0;
}

double cross_variadic(int tag, ...);

double external_variadic(int tag, ...) {
    __builtin_va_list args;
    __builtin_va_start(args, tag);
    Double d = {__builtin_va_arg(args, double)};
    Double c = {__builtin_va_arg(args, double)};
    Double b = {__builtin_va_arg(args, double)};
    Double a = {__builtin_va_arg(args, double)};
    __builtin_va_end(args);
    if (tag != 37 || d.u != 0x4012000000000000ULL || c.u != 0x400e000000000000ULL ||
        b.u != 0x4004000000000000ULL) return 0;
    return a.f;
}

#if defined(C_QUAD)
typedef union { long double value; unsigned long long words[2]; } Quad;
enum { high = __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__ };

long double cross_quad(int, long double, long double);

long double external_quad(int tag, long double x, long double y, int last, long double stacked) {
    Quad a = {x}, b = {y};
    if (tag != 9 || last != 42 || a.words[high] != 0x3fff800000000000ULL || a.words[1 - high] ||
        b.words[high] != 0xbfff000000000000ULL || b.words[1 - high] != 2) return 0;
    return stacked;
}
#endif

int run(void) {
#if defined(C_QUAD)
    Quad quad;
    quad.value = cross_quad(9, 1.5L, -0x1.0000000000000000000000000002p0L);
    if (quad.words[high] != 0xbfff800000000000ULL || quad.words[1 - high] != 3) return 33;
#endif
    double d = cross_value(1.5f, 19, 3.0, -2.0f, 2.0, -0x1.0000000000001p0, 11, 99, 0.5f, 4.0);
    if (((Double){d}).u != 0xbfe0000000000001ULL) return 31;
    float s = cross_single(-0x1.0000000000001p0, 1.25f);
    if (((Single){s}).u != 0x3fe00000) return 32;
    d = cross_variadic(37, 1.25, 2.5, 3.75, 4.5);
    if (((Double){d}).u != 0x3ff4000000000000ULL) return 34;
    // The first addition is a tie. Round it before adding the last
    // argument, which must survive the first private call.
    d = cross_sum(1.0, 0x1p-53, -1.0);
    if (((Double){d}).u != 0) return 35;
    d = cross_sum(0x1.0000000000001p0, 0x1p-53, -1.0);
    if (((Double){d}).u != 0x3cc0000000000000ULL) return 36;
    // Ties with both parities and a nonzero tail just below a tie.
    s = cross_product(1.5f, 0x1.000002p0f, -1.0f);
    if (((Single){s}).u != 0xbfc00002) return 37;
    s = cross_product(1.5f, 0x1.000006p0f, 1.0f);
    if (((Single){s}).u != 0x3fc00004) return 38;
    s = cross_product(0x1.000002p0f, 0x1.fffffep-1f, 1.0f);
    if (((Single){s}).u != 0x3f800000) return 39;
    d = cross_difference(0x1p-1022, 0x1.0000000000001p-1022, 0.0);
    if (((Double){d}).u != 0x8000000000000001ULL) return 40;
    if (cross_order(-1.0, -0x1.0000000000001p0, 1) != 2 ||
        cross_order(-2.0, -1.0, 1) != 1 || cross_order(-0.0, 0.0, 1) ||
        cross_order(((Double){.u = 0x7ff0000000000001ULL}).f, -1.0, 1)) return 41;
    // The two fractions can carry into the exponent a second time.
    d = cross_sum(-1.75, -1.75, -1.75);
    if (((Double){d}).u != 0xc015000000000000ULL) return 42;
    // The rounded product carries into a new exponent.
    s = cross_product(0x1.000002p0f, 0x1.fffffcp0f, 1.0f);
    if (((Single){s}).u != 0x40000000) return 43;
    s = cross_product(-0.0f, 0x1p-149f, 1.0f);
    if (((Single){s}).u != 0x80000000) return 44;
    d = cross_quotient(0x1.8p-1022, 2.0, -0x1p-1022);
    if (((Double){d}).u != 0xbfe8000000000000ULL) return 45;
    // Two consecutive halfway cases round to the adjacent even values.
    s = cross_narrow(0x1.000003p0, 0x1.000001p0);
    if (((Single){s}).u != 0x34800000) return 46;
    d = cross_local_quad(0x8000000000000001ULL, 11);
    if (((Double){d}).u != 0x4036000000000000ULL) return 47;
    // Scale after an exact conversion. Preserve the sign of zero,
    // ties of both parities, and the top bit of the integer product.
    if (((Single){cross_scale(0)}).u != 0x80000000 ||
        ((Single){cross_scale(3)}).u != 0xc0400002 ||
        ((Single){cross_scale_signed(-5)}).u != 0x40a00001 ||
        ((Single){cross_scale(255)}).u != 0xc37f0002 ||
        ((Single){cross_scale_signed(-128)}).u != 0x43000001) return 48;
    // Deep cancellation across a power of two, then at underflow.
    if (((Single){cross_narrow(1.0, 0x1.fffffep-1)}).u != 0x33800000 ||
        ((Single){cross_narrow(0x1p-125, 0x1.fffffep-126)}).u != 1 ||
        ((Single){cross_narrow(-0.0, 0.0)}).u != 0x80000000) return 49;
    // The two product intervals discard different numbers of bits.
    d = cross_double_product(1.5, 0x1.0000000000001p0, 1.0);
    if (((Double){d}).u != 0x3ff8000000000002ULL) return 50;
    d = cross_double_product(1.5, 0x1.8000000000002p0, 1.0);
    if (((Double){d}).u != 0x4002000000000002ULL) return 51;
    // Only the least significant product bit breaks this even tie.
    d = cross_double_product(-0x1.0000000000001p0, 0x1.8000000000001p0, 1.0);
    if (((Double){d}).u != 0xbff8000000000003ULL) return 52;
    // Rounding propagates through both words into the exponent.
    d = cross_double_product(0x1.0000000000001p0, 0x1.ffffffffffffep0, 1.0);
    if (((Double){d}).u != 0x4000000000000000ULL) return 53;
    // At a gap of one word, a tie can carry across the low limb.
    d = cross_sum(0x1.00000ffffffffp0, 0x1.000008p-32, 0.0);
    if (((Double){d}).u != 0x3ff0000100100000ULL) return 54;
    d = cross_sum(1.0, 0x1.0000080000001p-32, 0.0);
    if (((Double){d}).u != 0x3ff0000000100001ULL) return 55;
    // At a power of two the spacing below is half the spacing above.
    d = cross_sum(1.0, -0x1.0000000000001p-54, 0.0);
    if (((Double){d}).u != 0x3fefffffffffffffULL) return 56;
    d = cross_sum(1.0, -0x1p-54, 0.0);
    if (((Double){d}).u != 0x3ff0000000000000ULL) return 57;
    // The same sign rule applies on either side of the joint exponent test.
    d = cross_double_product(-0x1p-255, -0x1p256, 1.0);
    if (((Double){d}).u != 0x4000000000000000ULL) return 58;
    d = cross_double_product(-0x1p-256, 0x1p257, 1.0);
    if (((Double){d}).u != 0xc000000000000000ULL) return 59;
    s = cross_product(-0x1p-31f, -0x1p32f, 1.0f);
    if (((Single){s}).u != 0x40000000) return 60;
    s = cross_product(0x1p-32f, -0x1p33f, 1.0f);
    if (((Single){s}).u != 0xc0000000) return 61;
    // A zero on either side preserves the product sign. Infinity
    // still gives a NaN, even when the other factor is negative zero.
    d = cross_double_product(-0.0, -0x1p-1022, 1.0);
    if (((Double){d}).u != 0) return 62;
    d = cross_double_product(0x1p-1022, -0.0, 1.0);
    if (((Double){d}).u != 0x8000000000000000ULL) return 63;
    s = cross_product(((Single){.u = 0x7f800000}).f, -0.0f, 1.0f);
    if ((((Single){s}).u & 0x7fffffff) <= 0x7f800000) return 64;
    return cross_check();
}

#if defined(__powerpc__) || defined(__PPC__)
__asm__(".globl _start\n_start:\n stwu 1,-32(1)\n bl run\n li 0,1\n sc\n");
#elif defined(__riscv)
__asm__(".globl _start\n_start:\n call run\n li a7,93\n ecall\n");
#elif defined(__mips__)
#if defined(__mips64)
#define EXIT "5058"
#else
#define EXIT "4001"
#endif
__asm__(".globl _start\n_start:\n .set noreorder\n jal run\n nop\n move $4,$2\n li $2," EXIT "\n syscall\n");
#else
__asm__(".globl _start\n_start:\n bl run\n mov r7,#1\n svc #0\n");
#endif
