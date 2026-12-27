// The loop compares a promoted short with -1 after canonicalization.
[[noinline]] global u32 sum(in const u32 *p, in i16 count) {
    u32 x = 0;
    for (i16 j = (i16)(count - 1); j >= 0; --j)
        x += p[j];
    return x;
}

global i32 test_main() {
    u32 values[3] = { 2, 4, 7 };
    if (sum(values, 0) != 0) return 1;
    if (sum(values, 3) != 13) return 2;
    return 0;
}
