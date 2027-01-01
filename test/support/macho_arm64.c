// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Run a freestanding, statically resolved ld64.lld image at its preferred
// address under qemu-aarch64. The test programs use Linux system calls.
typedef unsigned int u32;
typedef unsigned long u64;

static long linux_call(long nr, long a, long b, long c, long d, long e, long f) {
    register long x8 asm("x8") = nr;
    register long x0 asm("x0") = a;
    register long x1 asm("x1") = b;
    register long x2 asm("x2") = c;
    register long x3 asm("x3") = d;
    register long x4 asm("x4") = e;
    register long x5 asm("x5") = f;
    asm volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
    return x0;
}

static void finish(int status) {
    linux_call(93, status, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

static void read_at(long fd, void *dest, u64 size, u64 offset) {
    while (size) {
        long n = linux_call(67, fd, (long)dest, size, offset, 0, 0);
        if (n <= 0) finish(121);
        dest = (char *)dest + n;
        offset += n;
        size -= n;
    }
}

struct header {
    u32 magic, cpu, subtype, type, commands, bytes, flags, reserved;
};

struct segment {
    u32 cmd, size;
    char name[16];
    u64 address, memory_size, offset, file_size;
    u32 maxprot, prot, sections, flags;
};

asm(".globl _start\n_start:\n mov x0, sp\n b load\n");

void load(u64 *stack) {
    if (stack[0] != 2) finish(120);
    long fd = linux_call(56, -100, stack[2], 0, 0, 0, 0);
    struct header h;
    read_at(fd, &h, sizeof h, 0);
    if (h.magic != 0xfeedfacf || h.cpu != 0x0100000c || h.type != 2) finish(122);
    u64 pos = sizeof h, end = pos + h.bytes, base = 0, entry = 0, text_size = 0;
    for (u32 i = 0; i < h.commands; ++i) {
        struct segment s;
        read_at(fd, &s, 8, pos);
        if (s.size < 8 || pos + s.size > end) finish(123);
        if (s.cmd == 0x80000028 && s.size == 24) { // LC_MAIN
            read_at(fd, &entry, 8, pos + 8);
        } else if (s.cmd == 0x19 && s.size >= sizeof s) { // LC_SEGMENT_64
            read_at(fd, &s, sizeof s, pos);
            if (s.address && s.memory_size) { // omit __PAGEZERO
                if (s.file_size > s.memory_size) finish(124);
                // MAP_PRIVATE | MAP_ANONYMOUS, checking the hint before copying.
                long p = linux_call(222, s.address, s.memory_size, 3, 0x22, -1, 0);
                if ((u64)p != s.address) finish(125);
                read_at(fd, (void *)p, s.file_size, s.offset);
                if (linux_call(226, p, s.memory_size, s.prot, 0, 0, 0)) finish(126);
                if (!s.offset && (s.prot & 4)) {
                    base = s.address;
                    text_size = s.file_size;
                }
            }
        }
        pos += s.size;
    }
    if (!entry || entry >= text_size) finish(127);
    linux_call(57, fd, 0, 0, 0, 0, 0);
    finish(((int (*)(void))(base + entry))());
}
