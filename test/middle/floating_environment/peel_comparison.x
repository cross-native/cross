// The last comparison leaves a loop of one or two iterations. Peeling
// must carry its result out without another signaling comparison.
[[noinline]] global u32 leave_count(u32 n, f32 a, f32 b) {
    bool result;
    u32 count = (n & 1) + 1;
    do {
        result = a < b;
        a = -a;
        --count;
    } while (count);
    return (u32)result;
}
