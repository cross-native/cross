// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>

#define ARGUMENTS                                                          \
    std::uint64_t a, double x, std::uint64_t b, double y, std::uint64_t c,    \
    double z, std::uint64_t d, double w, std::uint64_t e, double p,          \
    std::uint64_t f, double q, std::int8_t g, double r, double s, double t

extern "C" [[gnu::BOUNDARY_ABI]] std::int64_t cross_transport(ARGUMENTS);

extern "C" [[gnu::BOUNDARY_ABI]] std::int64_t host_integer(ARGUMENTS) {
    return static_cast<std::int64_t>(a + 2*b + 3*c + 5*d + 7*e + 11*f) +
           g + static_cast<std::int64_t>(x + 2*y + 3*z + 5*w + 7*p +
                                         11*q + 13*r + 17*s + 19*t);
}

extern "C" [[gnu::BOUNDARY_ABI]] double host_float(ARGUMENTS) {
    return static_cast<double>(2*a + 3*b + 5*c + 7*d + 11*e + 13*f) + g +
           2*x + 3*y + 5*z + 7*w + 11*p + 13*q + 17*r + 19*s + 23*t;
}

int main() {
    const auto integer = host_integer(5, 3, 2, 1, 3, 2, 7, 4,
                                      11, 5, 13, 6, -9, 7, 8, 9);
    const auto floating = host_float(3, 2, 5, 3, 2, 1, 7, 4,
                                     11, 5, 13, 6, -9, 7, 8, 9);
    const auto result = cross_transport(2, 1, 3, 2, 5, 3, 7, 4,
                                        11, 5, 13, 6, -9, 7, 8, 9);
    return result != integer + static_cast<std::int64_t>(floating) + 5;
}
