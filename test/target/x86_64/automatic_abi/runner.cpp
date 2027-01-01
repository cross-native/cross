// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdint>
#include <sys/mman.h>

extern "C" int call_high(unsigned char, unsigned char);
extern "C" unsigned char high_from_cpp(unsigned char, unsigned char);
extern "C" unsigned call_shared_bytes(unsigned char, unsigned char);
extern "C" unsigned call_zero_byte(unsigned char, unsigned char);
extern "C" unsigned call_byte_triple(unsigned char, unsigned char);
extern "C" int shadow(double, std::uint64_t);
extern "C" unsigned copy32(unsigned result, unsigned source);
extern "C" void call_signed24();
extern "C" std::uint64_t return_signed24(std::uint64_t);

static std::uint64_t signed24_bits;
extern "C" void read_signed24(std::uint64_t raw) { signed24_bits = raw; }

// Construct the high-byte argument registers independently of Cross.
asm(".text\n"
    ".globl high_from_cpp\n"
    "high_from_cpp:\n"
    "mov %dil, %al\n"
    "mov %sil, %cl\n"
    "mov %al, %ah\n"
    "mov %cl, %ch\n"
    "sub $8, %rsp\n"
    "call high_impl\n"
    "add $8, %rsp\n"
    "mov %dh, %al\n"
    "ret\n");

// The flattened record has one SSE piece and one integer piece. Inspect
// the primary SSE channel and its variadic shadow in the integer bank.
asm(".text\n"
    ".globl check_shadow\n"
    "check_shadow:\n"
    "movq %xmm1, %rax\n"
    "cmp %rdx, %rax\n"
    "jnz 1f\n"
    "movabs $0x400c000000000000, %rsi\n"
    "cmp %rsi, %rax\n"
    "jnz 1f\n"
    "cmp $11, %rdi\n"
    "jnz 1f\n"
    "cmp $99, %rcx\n"
    "jnz 1f\n"
    "cmp $12, %r8\n"
    "jnz 1f\n"
    "mov $1, %eax\n"
    "ret\n"
    "1: xor %eax, %eax\n"
    "ret\n");

using Pair = unsigned __attribute__((vector_size(8)));
extern "C" Pair add_pair(Pair, Pair);
extern "C" Pair reverse_pair(Pair x) { return Pair{x[1], x[0]}; }

extern "C" unsigned consume(unsigned char);
extern "C" unsigned read_channels(long double*);

asm(".text\n"
    ".globl read_channels\n"
    "read_channels:\n"
    "push %rdi\n"
    "call give\n"
    "mov (%rsp), %rdi\n"
    "fstpt (%rdi)\n"
    "fstpt 16(%rdi)\n"
    "mov $0xabcdef81, %eax\n"
    "movd %eax, %xmm0\n"
    "call twice\n"
    "pop %rdi\n"
    "movd %xmm0, %eax\n"
    "movzbl %al, %eax\n"
    "ret\n");

int main() {
    long double pair[2];
    if (read_channels(pair) != 2 || pair[0] != 1 || pair[1] != 2) return 9;
    if (consume(129) != 1202) return 10;
    auto sum = add_pair(Pair{3, 9}, Pair{2, 6});
    if (sum[0] != 15 || sum[1] != 5) return 11;
    if (call_high(0x9a, 0xc1) != 0x5b || high_from_cpp(0x12, 0x34) != 0x26)
        return 1;
    if (call_shared_bytes(1, 3) != 20) return 6;
    if (call_byte_triple(1, 3) != 20) return 7;
    if (call_zero_byte(1, 3) != 38) return 8;
    if (shadow(3.5, 99) != 1) return 2;
    call_signed24();
    if (signed24_bits != 0xffffffffff908001ULL ||
        return_signed24(0xffffffffff900001ULL) != 0xffffffffff908001ULL)
        return 5;

    // A 32-bit indirect channel can address only objects in its range.
    void* storage = mmap(nullptr, 4096, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (storage == MAP_FAILED) return 3;
    auto* words = static_cast<std::uint64_t*>(storage);
    const auto source = static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(words));
    const auto result = source + 2 * sizeof(*words);
    words[0] = 70;
    words[1] = 80;
    const auto returned = copy32(result, source);
    const bool ok = returned == result && words[2] == 81 && words[3] == 72;
    munmap(storage, 4096);
    return ok ? 0 : 4;
}
