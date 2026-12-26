// Products that the source computes and does not use, in functions with each
// floating exception behavior, and calls of helpers with other behaviors.

[[noinline]] global void discard(in f32 a, in f32 b) { a * b; }
[[noinline, fp_exceptions(strict)]] global void discard_strict(in f32 a, in f32 b) { a * b; }
[[noinline, fp_exceptions(maytrap)]] global void discard_maytrap(in f32 a, in f32 b) { a * b; }
[[noinline, fp_exceptions(ignore)]] global void discard_ignore(in f32 a, in f32 b) { a * b; }

#include "peel_comparison.x"

global f32 kept;

[[fp_exceptions(maytrap)]] static void store_product(in f32 a, in f32 b) { kept = a * b; }
[[fp_exceptions(strict)]] static void store_strictly(in f32 a, in f32 b) { kept = a * b; }

// A strict caller takes in a maytrap helper.
[[noinline, fp_exceptions(strict)]] global void strict_caller(in f32 a, in f32 b) {
    store_product(a, b);
}

// A maytrap caller does not take in a strict helper where traps are enabled.
[[noinline, fp_exceptions(maytrap)]] global void maytrap_caller(in f32 a, in f32 b) {
    store_strictly(a, b);
}
