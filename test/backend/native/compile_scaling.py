# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Count the host instructions of cc with QEMU's insn plugin."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


def statements(n):
    body = "".join(f"x = (x ^ {i}u32) * 33u32;\n" for i in range(n))
    return "global u32 chain(u32 x) {\n" + body + "return x;\n}\n"


def copies(n):
    body = "".join(f"d[{i}] = s[{i}];\n" for i in range(n))
    return ("struct Pair {u32 x, y;};\n"
            "global void copy(struct Pair *d, const struct Pair *s) {\n" + body + "}\n")


def locals_taken(n):
    body = "".join(f"u32 t{i} = x; touch(&t{i}); x ^= t{i};\n" for i in range(n))
    return "global void touch(u32 *);\nglobal u32 calls(u32 x) {\n" + body + "return x;\n}\n"


def destructive_updates(n):
    # All XORs can issue together. Each can overwrite the common operand
    # once all the other readers have issued.
    body = "".join(f"x = x * 31u32 + (a ^ {i + 1}u32);\n" for i in range(n))
    return "global u32 updates(u32 a, u32 x) {\n" + body + "return x;\n}\n"


def local_cells(n):
    # None of these initializations needs a value at a later join.
    cells = "".join(f"u32 a{i} = x + {i}u32;\n" for i in range(4 * n))
    body = "".join(f"if (y & {i + 1}u32) x ^= {i + 7}u32;\n" for i in range(n))
    # Compile only. A first read of an uninitialized slot also has no
    # predecessor value, so it should not fill a cache at every join.
    reads = "".join(f"u32 v{i}; x ^= v{i};\n" for i in range(n))
    return "global u32 f(u32 x, u32 y) {\n" + cells + body + reads + "return x;\n}\n"


def checksum(n):
    body = "".join(f"x = x * 31u32 + p[{i}];\n" for i in range(n))
    return "global u32 checksum(u32 x, const u32 *p) {\n" + body + "return x;\n}\n"


def reloads(n):
    # Overlapping pairs of reloads compete for the same caller-saved registers.
    loads = "".join(f"u32 v{i} = p[{i}];\n" for i in range(n))
    reads = "".join(f"x = (x * 33u32) ^ v{i};\n" for i in range(n))
    return ("global u32 barrier(u32);\nglobal u32 f(const u32 *p, u32 x) {\n"
            + loads + "x = barrier(x);\n" + reads * 2 + "return x;\n}\n")


def wide_lanes(n):
    # The input lanes must stay available until the vector operations.
    return (f"typedef u32 V [[ext_vector_type({n})]];\n"
            "global void f(V *p, const V *q, const V *r) { *p = (*q ^ *r) + *p; }\n")


def lane_chains(n):
    # Each value has two readers, and the lanes of one chain are constant.
    return ("typedef i16 V [[ext_vector_type(8)]];\n"
            "global V f(V a) {\n    V b = a + 1, c = (V)(i16)3, d = (V)(i16)5;\n" +
            "    a = a * b; b = b + a; c = c * d; d = d + c;\n" * n +
            "    return (a ^ b) + (c ^ d);\n}\n")


def home_retries(n):
    # Staging spilled lanes can withdraw colors repeatedly. The independent
    # scalar chain should keep its choices across those retries.
    body = "".join(f"x = (x ^ {i}u32) * 33u32;\n" for i in range(8 * n))
    return (f"typedef u32 V [[ext_vector_type({n})]];\n"
            "global u32 f(V *p, const V *q, const V *r, u32 x) {\n"
            "*p = (*q ^ *r) + *p;\n" + body + "return x;\n}\n")


def home_rounds(n):
    # Every spilled lane of a division takes RAX and RDX from others, whose
    # homes then need staging as well, one more after each coloring.
    return (f"typedef i32 V [[ext_vector_type({n})]];\n"
            "global void f(V *p, const V *q, const V *r) { *p = *q / *r + *q % *r; }\n")


def ranked_calls(n):
    # Many calls at the end of a large caller. Each splice adds a branch.
    return ("static u32 step(u32 x, u32 y) { return x < y ? x + y : x ^ y; }\n"
            "global u32 chain(u32 x, u32 y, const u32 *p) {\n"
            + "".join(f"x += (p[{i}] ^ y) * 7u32;\n" for i in range(4 * n))
            + "x = step(x, y);\n" * n + "return x;\n}\n")


def loop_constants(n):
    # Few of these constants can wait in a register for the next round. All
    # stores share the address, which leaves the loop.
    body = "".join(f"cell = {(0x12345678 + i * 0x1234567) % 2**32}u32;\n" for i in range(n))
    return "static volatile u32 cell;\nglobal void f(u32 n) {\nwhile (n--) {\n" + body + "}\n}\n"


def record_argument(n):
    # A record is asked for each of its bytes, but not for pairs of them.
    return (f"struct Large {{ u8 bytes[{n}]; }};\n"
            "[[noinline]] static u32 take(struct Large r, u32 at) { return r.bytes[at]; }\n"
            "global u32 pass(const struct Large *r, u32 at) { return take(*r, at) + take(*r, at + 1u32); }\n")


def dot(n):
    # ARMv4T lowers each soft-float operation to code that includes
    # several small loops to count leading zeroes.
    body = "".join(f"s += a[{i}] * b[{i}];\n" for i in range(n))
    return ("global f32 dot(const f32 *a, const f32 *b, f32 s) {\n"
            + body + "return s;\n}\n")


def dispatch(n):
    # Every handler jumps to all others, with values that merge on the way.
    names = ", ".join(f"op{i}" for i in range(n))
    body = "".join(f"op{i}: a += b > c ? b : c * {i + 3}u32;\n"
                   f"if (a & 1u32) b ^= a; else c -= code[{i % 7}];\n"
                   f"p[a & 7u32] = b && c ? a : c;\n"
                   f"goto table[*code++ % {n}u32];\n" for i in range(n))
    return ("global u32 interpret(const u8 *code, u32 *p, u32 a, u32 b, u32 c) {\n"
            f"static const label table[{n + 1}] = {{ {names}, done }};\n"
            f"goto table[*code++ % {n + 1}u32];\n" + body + "done: return a + b + c;\n}\n")


def main(cc, *args):
    *cases, arch = args
    qemu = shutil.which("qemu-x86_64")
    if not qemu:
        return 77
    plugin = Path(os.getenv("CROSS_QEMU_INSN_PLUGIN", Path(qemu).with_name("insn.so")))
    if not plugin.is_file():
        return 77

    if cases == ["lanes"]:
        if arch == "mips":
            target = ["mips-unknown-linux-gnu", "-march=mips32r2", "-mabi=32"]
            check(qemu, plugin, cc, target, wide_lanes, 32, 2.54, jobs=3)
        elif arch == "powerpc":
            check(qemu, plugin, cc, ["powerpc-unknown-linux-gnu"], wide_lanes, 32, 2.35, "-O0", jobs=3)
        else:
            check(qemu, plugin, cc, ["arm-linux-gnueabihf"], wide_lanes, 32, 2.35, jobs=3)
        return 0
    if cases == ["records"]:
        target = {"aarch64": "aarch64-unknown-linux-gnu", "powerpc": "powerpc-unknown-linux-gnu"}[arch]
        check(qemu, plugin, cc, [target], record_argument, 8192, 2.4, jobs=3)
        return 0
    if cases == ["constants"]:
        target = {"aarch64": "aarch64-unknown-linux-gnu", "riscv": "riscv64-unknown-linux-gnu"}[arch]
        check(qemu, plugin, cc, [target], loop_constants, 1024, 2.3, jobs=3)
        return 0
    if cases == ["reloads"]:
        check(qemu, plugin, cc, ["arm-linux-gnueabihf"], reloads, 16, 2.7, jobs=3)
        return 0
    if arch == "arm":
        check(qemu, plugin, cc, ["arm-none-eabi", "-ffp-contract=off"], dot, 8, 2.5)
        return 0

    target, generate, limit = {
        "mips": (["mips-unknown-elf", "-march=vr4300", "-mabi=x32"], statements, 2.15),
        "aarch64": (["aarch64-unknown-linux-gnu"], copies, 2.3),
        "x86_64": (["x86_64-unknown-linux-gnu"], locals_taken, 2.8),
    }[arch]
    if cases == ["schedule"]:
        check(qemu, plugin, cc, target, destructive_updates, 48, 2.5, jobs=3)
        return 0
    if cases == ["homes"]:
        check(qemu, plugin, cc, target, home_retries, 32, 2.9, "-O3", jobs=3)
        check(qemu, plugin, cc, target, home_rounds, 96, 3.0, "-Os", jobs=3)
        return 0
    if cases == ["chains"]:
        check(qemu, plugin, cc, target, lane_chains, 4, 2.5, jobs=3)
        return 0
    if cases == ["ranked"]:
        check(qemu, plugin, cc, target, ranked_calls, 16, 2.6, jobs=3)
        return 0
    if cases == ["cells"]:
        check(qemu, plugin, cc, target, local_cells, 48, 2.5, jobs=3)
        return 0
    check(qemu, plugin, cc, target, generate, 512, limit)
    if arch == "mips":
        # The loads are ready together, unlike the operations of a chain.
        check(qemu, plugin, cc, target, checksum, 96, 2.7)
        # The edges between handlers grow with the square of their number.
        check(qemu, plugin, cc, target, dispatch, 8, 5.0, "-O0")
    return 0


def check(qemu, plugin, cc, target, generate, size, limit, level="-O2", jobs=1):
    def count(n):
        source = Path(f"{generate.__name__}-{n}.x")
        source.write_text(generate(n))
        run = subprocess.run([qemu, "-plugin", str(plugin) + ",inline=true", "-d", "plugin",
                              cc, "-target", *target, level, "-S", source, "-o", os.devnull],
                             stderr=subprocess.PIPE, text=True)
        match = re.search(r"total insns: (\d+)", run.stderr)
        if run.returncode or not match:
            sys.exit(run.stderr)
        print(source, match[1], flush=True)
        return int(match[1])

    with ThreadPoolExecutor(jobs) as pool:
        counts = list(pool.map(count, (size, 2 * size, 4 * size)))
    # Compare increments, so that the fixed cost of a compilation does not
    # count. Twice as many added statements cost twice as much when linear.
    growth = (counts[2] - counts[1]) / (counts[1] - counts[0])
    print(f"growth {growth:.3f}, limit {limit:g}")
    if growth > limit:
        sys.exit("the cost of a statement grows with the size of the input")


sys.exit(main(*sys.argv[1:]))
