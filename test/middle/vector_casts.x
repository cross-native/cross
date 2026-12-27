// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// These source conversions have neither the range proof nor the
// narrowing consumers of the packed loop casts.
typedef i32 explicit_int [[vector_size(16)]];
typedef f32 explicit_real [[vector_size(16)]];
[[noinline]] global explicit_int direct_words(explicit_real a) {
    return a;
}
[[noinline, fp_exceptions(strict)]] global explicit_real strict_wide(explicit_int a) {
    return a;
}
