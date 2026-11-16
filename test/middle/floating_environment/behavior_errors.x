// Misuses of [[fp_exceptions]]; behavior.cmake checks each diagnostic.

#if defined(ARGUMENT)
[[fp_exceptions(fast)]] global void fast(in f32 a) { a * a; }
#elif defined(DECLARATION)
[[fp_exceptions(strict)]] global void declared(in f32 a);
#elif defined(OBJECT)
[[fp_exceptions(strict)]] global f32 value;
#elif defined(ALWAYS_INLINE)
[[always_inline, fp_exceptions(strict)]] static f32 required(in f32 a) { return a * a; }
[[fp_exceptions(maytrap)]] global f32 relaxed(in f32 a) { return required(a); }
#endif
