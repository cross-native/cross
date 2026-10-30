#include <cstdint>
#include <cstdio>
extern "C" {
void fz_run();
extern std::uint64_t fz_out[];
extern std::uint64_t fz_count;
}
int main() {
    fz_run();
    for (std::uint64_t i = 0; i < fz_count; ++i) std::printf("%016llx\n", (unsigned long long)fz_out[i]);
    return 0;
}
