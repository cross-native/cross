# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check integer and floating vector legality in both states."""

from pathlib import Path
import re
import subprocess
import sys

cc, directory = sys.argv[1:]
work = Path(directory)
work.mkdir(parents=True, exist_ok=True)
src = work / "vectors.x"
src.write_text("""
typedef u32 W [[vector_size(16)]];
typedef u8 B [[vector_size(8)]];
typedef f32 F [[vector_size(16)]];
typedef f64 D [[vector_size(16)]];
typedef u64 U [[vector_size(16)]];
global U is_zero(U a) { return !a; }
global W add_words(W a, W b) { return a + b; }
global B add_bytes(B a, B b) { return a + b; }
global F product(F a, F b) { return a * b; }
typedef u32 Pair [[vector_size(32)]];
global Pair ends(Pair a, Pair b, Pair c, Pair d) { return a + d; }
global W fill(u32 k) {
    W result;
    for (u32 i = 0; i < 4; ++i) result[i] = k;
    return result;
}
global W replace(W v, u32 x) { v[1] = x; return v; }

global D doubles(D a, D b) { return a * b; }
global W divide(W a, W b) { return a / b; }
global W update(W v, u32 x, u32 n) { v[n] = x; v[3] += x; return v; }
""")
for mode in ("-marm", "-mthumb"):
    for flags in ([], ["-mneon"], ["-mneon", "-ffast-math"]):
        asm = work / ("vectors" + mode + "".join(flags) + ".s")
        subprocess.run([cc, "-target", "arm-linux-gnueabihf", "-mabi=aapcs_vfp", mode, "-O2",
                        "-fcheck-machine-writes", *flags, "-S", src, "-o", asm], check=True)
        subprocess.run([cc, "-target", "arm-linux-gnueabihf", "-mabi=aapcs_vfp", mode, "-O2",
                        "-fcheck-machine-writes", *flags, "-c", src, "-o", asm.with_suffix(".o")], check=True)
        text = asm.read_text()
        conversions = subprocess.check_output([cc, "-target", "arm-linux-gnueabihf", mode, "-O2",
                                                *flags, "-S", Path(__file__).with_name("neon_slp.x"),
                                                "-o", "-"], text=True)
        for op in ("f32.s32", "f32.u32", "s32.f32", "u32.f32"):
            assert ("vcvt." + op + " q" in conversions) == ("-ffast-math" in flags)
        for name, op in (("columns", "vadd.f32 q"), ("planes", "vcvt.f32.s32 q")):
            body = conversions.split("\n" + name + ":")[1].split(".size")[0]
            assert (op in body) == ("-ffast-math" in flags), (name, mode, flags)
        for pattern, expected in [
            (r"vadd\.i32\s+q", bool(flags)), (r"vadd\.i8\s+d", bool(flags)),
            (r"vmul\.f32\s+[qd]", "-ffast-math" in flags), (r"vmul\.f64\s+q", False),
        ]:
            assert bool(re.search(pattern, text)) == expected, (mode, flags, pattern, text)

        if flags == ["-mneon"]:
            product = text.split("product:", 1)[1].split(".size", 1)[0]
            assert product.count("vmul.f32") == 4 and "[sp" not in product
            fill = text.split("fill:", 1)[1].split(".size", 1)[0]
            assert "vdup.32" in fill and "[sp" not in fill

# Without packed arithmetic, peel the indirect output loop at the
# preset budget. An explicit limit still bounds the copies.
indexed = Path(__file__).parents[2] / "middle/interleaved.x"
for flags, expected in [([], True), (["-fpeel-limit=72"], False)]:
    text = subprocess.check_output([cc, "-target", "arm-linux-gnueabihf", "-O2", *flags,
                                    "-ffp-contract=off", "-S", indexed, "-o", "-"], text=True)
    body = text.split("\nscatter:")[1].split(".size")[0]
    assert (body.count("vcvt.s32.f32") >= 8) == expected

# A location marker on the next block's first definition cannot
# kill a live register and enable writeback on the preceding load.
stream = work / "stream.x"
stream.write_text("""
// SPDX-License-Identifier: GPL-3.0-or-later
typedef i32 Row [[vector_size(32)]];
global i32 total(const Row *p) {
    Row a = *p;
    i32 s = a[0];
    for (i32 i = 1; i < 8; ++i) s += a[i];
    return s;
}
""")
args = [cc, "-target", "armv7-none-eabi", "-mabi=aapcs_vfp", "-mneon", "-O1", "-fcheck-machine-writes"]

def transfers(extra):
    text = subprocess.check_output([*args, *extra, "-S", stream, "-o", "-"], text=True)
    return re.findall(r"^\s+vld1\.[^\n]+", text, re.M)


plain = transfers([])
assert plain and plain == transfers(["-g"])

# The last pair is behind three other indirect arguments. Only the
# first and last addresses need fetching, and the result lives at x8.
args = [cc, "-target", "aarch64-linux-gnu", "-mabi=aapcs64", "-O2", "-fcheck-machine-writes"]
text = subprocess.check_output([*args, "-S", src, "-o", "-"], text=True)
for name in ("ends", "replace"):
    body = text.split("\n" + name + ":", 1)[1].split(".size", 1)[0]
    assert not re.search(r"\bsp\b", body), name
    if name == "ends":
        assert "[x8" in body and "[x1" not in body and "[x2" not in body

# Base AAPCS carries one packed argument and result in core words.
core = work / "core.x"
core.write_text("""
typedef u32 W [[vector_size(16)]];
typedef u8 B [[vector_size(8)]];
global W twice(W a) { return a + a; }
global B twice_bytes(B a) { return a + a; }
""")
for mode in ("-marm", "-mthumb"):
    asm = work / ("core" + mode + ".s")
    subprocess.run([cc, "-target", "arm-linux-gnueabihf", "-mabi=aapcs", mode, "-O2",
                    "-mneon", "-fcheck-machine-writes", "-S", core, "-o", asm], check=True)
    text = asm.read_text()
    assert text.count("vmov ") == 6 and "[sp" not in text, mode

# The banks that only vectors use do not make a hard-float convention.
for abi, hard in (("aapcs", False), ("x", False), ("aapcs_vfp", True)):
    text = subprocess.check_output([cc, "-target", "arm-linux-gnueabihf", "-mabi=" + abi, "-O2", "-mneon",
                                    "-S", src, "-o", "-"], text=True)
    assert (".eabi_attribute 28,1" in text) == hard, abi

# A variable trip count can need a masked first block. The mask
# fits two core registers, but its prefix shift would be a wide op.
loops = work / "loops.x"
loops.write_text("""
global uptr scan(const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) if (a[i] == 0) return i;
    return n;
}
global void product(u16 *d, const u8 *a, const u8 *b) {
    for (uptr i = 0; i < 1024; ++i) d[i] = a[i] * b[i];
}
global void rgb(u8 *d, const u8 *a) {
    for (uptr i = 0; i < 1365; ++i)
        d[i] = (u8)((77 * (u32)a[3*i] + 150 * (u32)a[3*i+1] + 29 * (u32)a[3*i+2] + 128) >> 8);
}
global void swap3(u8 *d, const u8 *a) {
    for (uptr i = 0; i < 517; ++i) {
        d[3*i] = a[3*i+2];
        d[3*i+1] = a[3*i+1];
        d[3*i+2] = a[3*i];
    }
}
global void rgba(u8 *d, const u8 *a) {
    for (uptr i = 0; i < 1024; ++i) {
        d[4*i] = a[4*i+2];
        d[4*i+1] = a[4*i+1];
        d[4*i+2] = a[4*i];
        d[4*i+3] = a[4*i+3];
    }
}
global void blend(u8 *d, const u8 *a, const u8 *b) {
    for (uptr i = 0; i < 4096; ++i)
        d[i] = (u8)(((u32)a[i] * 90 + (u32)b[i] * 166 + 128) >> 8);
}
global void clamp(u8 *d, const i16 *a) {
    for (uptr i = 0; i < 2048; ++i) {
        i16 x = a[i];
        d[i] = (u8)(x < 0 ? 0 : x > 255 ? 255 : x);
    }
}
global f32 maximum(const f32 *a) {
    f32 x = a[0];
    for (uptr i = 0; i < 1024; ++i) x = a[i] > x ? a[i] : x;
    return x;
}
global void zero(u8 *d) {
    for (uptr i = 0; i < 1024; ++i) d[i] = 0;
}
global u64 count64(const u64 *a) {
    u64 s = 0;
    for (uptr i = 0; i < 512; ++i) s += (u32)$::popcount(a[i]);
    return s;
}
global i64 sum32(const i32 *a) {
    i64 s = 0;
    for (uptr i = 0; i < 1024; ++i) s += (i64)a[i];
    return s;
}
global u32 sum8(const u8 *a) {
    u32 s = 0;
    for (uptr i = 0; i < 1024; ++i) s += a[i];
    return s;
}
""")
for mode in ("-marm", "-mthumb"):
    asm = work / ("loops" + mode + ".s")
    args = [cc, "-target", "arm-linux-gnueabihf", mode, "-O3", "-mneon", "-fcheck-machine-writes"]
    subprocess.run([*args, "-S", loops, "-o", asm], check=True)
    subprocess.run([*args, "-c", loops, "-o", asm.with_suffix(".o")], check=True)
    text = asm.read_text()
    for mnemonic in ("vld1.8", "vst1.8", "vpaddl.u8", "vmull.u8", "vmlal.u8",
                     "vqmovun.s16", "vpadal.u16", "vpadal.u32", "vpadal.s32"):
        assert mnemonic in text, (mode, mnemonic)
    for name, mnemonics in (("rgb", ("vld3.8",)), ("swap3", ("vld3.8", "vst3.8")),
                            ("rgba", ("vld4.8", "vst4.8"))):
        body = text.split(name + ":", 1)[1].split(".size", 1)[0]
        for mnemonic in mnemonics:
            assert mnemonic in body, (mode, name, mnemonic)
    assert "vmax.f32" not in text
    subprocess.run([*args, "-ffast-math", "-S", loops, "-o", asm], check=True)
    assert "vmax.f32" in asm.read_text()
    # The instruction propagates a NaN of either input and orders the zeros.
    for strict in ("-fno-finite-math-only", "-fsigned-zeros"):
        subprocess.run([*args, "-ffast-math", strict, "-S", loops, "-o", asm], check=True)
        assert "vmax.f32" not in asm.read_text(), strict

for cpu, delay in (("cortex-a8", 20), ("cortex-a9", 11)):
    costs = subprocess.check_output([cc, "-target", "arm-linux-gnueabihf", "-mneon",
                                     "-mtune=" + cpu, "--print-costs"], text=True)
    assert re.search(r"^vmov\.32\s+latency: " + str(delay) + r"\b", costs, re.M), cpu
