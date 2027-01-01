# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check per-function switches against the command line and across calls."""
from pathlib import Path
import re
import struct
import subprocess
import sys

cc, assembler, arch = sys.argv[1:]
root = Path(__file__).resolve().parents[2]
triple, feature = {
    "x86_64": ("x86_64-unknown-linux-gnu", "avx2"),
    "arm": ("arm-none-eabi", "thumb"),
    "aarch64": ("aarch64-elf", "crc"),
    "powerpc": ("powerpc-eabi", "paired"),
    "mips": ("mips-elf", "mips32r2"),
}[arch]
target = ["-target", triple]


def run(*args, fail=False):
    p = subprocess.run(args, text=True, capture_output=True, timeout=30)
    assert bool(p.returncode) == fail, (args, p.stderr)
    return p.stderr if fail else p.stdout


def compile_x(text, *options, fail=False):
    Path("input.x").write_text(text)
    return run(cc, *target, "-O2", *options, "input.x", fail=fail)


def reject(text, message, *opts):
    err = compile_x(text, "-S", "-o", "bad.s", *opts, fail=True)
    assert err.count("error:") == 1 and message in err and "input.x:" in err, err
    return err


def assemble(text, *opts):
    compile_x(text, "-S", "-o", "test.s", *opts)
    run(assembler, *target, *[o for o in opts if o.startswith("-m")], "test.s", "-o", "round.o")
    compile_x(text, "-c", "-o", "test.o", *opts)
    def comparable(path):
        data = Path(path).read_bytes()
        if arch != "mips":
            return data
        # Standalone MIPS as writes additional GNU attributes. Compare
        # the code of these big-endian ELF32 objects independently of them.
        offset, = struct.unpack_from(">I", data, 32)
        stride, count, names = struct.unpack_from(">3H", data, 46)
        headers = [struct.unpack_from(">10I", data, offset + i*stride) for i in range(count)]
        start = headers[names][4]
        return next(data[h[4]:h[4] + h[5]] for h in headers if data.startswith(b".text\0", start + h[0]))

    assert comparable("round.o") == comparable("test.o")
    return Path("test.s").read_text()


attr = f'[[target("{feature}")]]'
bad = f'[[target("{feature}", "unknown-cpu-option")]] global void bad() {{}}'
assert f':1:{bad.index(chr(34) + "unknown") + 1}: error:' in reject(bad, "unknown-cpu-option")
reject("[[target(42)]] void f();", "feature strings")
reject("[[target()]] void f();", "feature strings")
reject(f"{attr} {attr} void f();", "duplicate function attribute")
reject(f"{attr} global u32 invalid;", "only on a function")
reject(f"u32 f(); {attr} u32 f() {{ return 0; }}", "conflicting target")
reject(f'{attr} [[always_inline]] static u32 inner(u32 a) {{ return a+1; }}\n'
       'global u32 outer(u32 a) { return inner(a); }', "caller 'outer'")
if arch != "x86_64":
    unit = {"arm": "vfpv2", "aarch64": "fp"}.get(arch, "hard-float")
    flags = ["-march=armv7-a", "-mvfpv3-d16", "-mabi=aapcs_vfp"] if arch == "arm" else []
    reject(f'[[target("no-{unit}")]] global f32 pass(f32 x) {{ return x; }}', "ABI register", *flags)
source = f"""
#if !$::has_attribute("target")
#error missing attribute
#endif
namespace Math {{
    {attr} [[noinline]] static T twice<T>(T n) {{
#if !$::has_feature($::feature::{feature})
#error missing local feature
#endif
        return n + n;
    }}
}}
{attr} global u32 special(u32 x);
global u32 special(u32 x) {attr} {{ return Math::twice(x); }}
#if $::has_feature($::feature::{feature})
#error leaked feature
#endif
global u32 base(u32 x) {{ return special(x); }}
"""
assemble(source, "-j2", "--print-machine-after=selection,allocation", "--print-inlining",
         "--print-call-interfaces")

# A changed attribute can leave scalar MIR intact while changing the
# instructions. Reuse the cache across both selections, in both directions.
for prefix in ("", attr, ""):
    text = prefix + " global u32 count(u32 x) { return $::popcount(x); }"
    for cache in (False, True):
        flags = ["-fincremental-cache=cache"] if cache else []
        compile_x(text, "-fwhole-program", "-ffunction-sections", *flags, "-c",
                  "-o", "warm.o" if cache else "cold.o")
    assert Path("warm.o").read_bytes() == Path("cold.o").read_bytes()

if arch == "x86_64":
    asm = assemble("""
[[always_inline]] static u32 bump(u32 n) { return n+1; }
[[target("avx2", "no-fma")]] global u32 advanced(u32 n) {
    $::static_assert($::has_feature($::feature::avx), "avx");
    return bump(n) + $::has_feature($::feature::fma);
}
global u32 caller(u32 n) { return advanced(n); }
""", "-g")
    assert "bump:" not in asm and re.search(r'(call|jmp)\w*\s+advanced', asm)
    asm = assemble("""
[[target("no-avx")]] global f64 legacy(f64 a, f64 b) { return a+b; }
global f64 modern(f64 a, f64 b) { return a+b; }
""", "-mavx2")
    assert re.search(r'\saddsd\s', asm) and "vaddsd" in asm
    reject('typedef u32 vec [[vector_size(32)]]; [[target("no-avx")]] global vec f(vec x) { return x; }',
           "ABI register", "-mavx", "-mabi=sysv_abi")
    # VEX writes clear the upper lanes, even in a private helper called
    # only from a baseline body. Its caller must see those clobbers.
    assemble("""
typedef u32 v [[vector_size(32)]];
[[target("avx2"), noinline]] static void step(v *p, v *x, v *y) { *p = *x + *y; }
[[abi("sysv_abi")]] global void call(v *p, v *x, v *y) { step(p, x, y); }
""", "-fcheck-machine-writes")
    dispatch = (root / "target/x86_64/dispatch.x").read_text()
    reject(dispatch.replace('target("xsave"), ', ""), "requires feature 'xsave'")
    asm = assemble(dispatch, "-fcheck-machine-writes")
    assert "cpuid" in asm and "xgetbv" in asm and "%ymm" in asm and "%zmm" in asm
elif arch == "arm":
    asm = assemble("""
typedef u32 v4 [[vector_size(16)]];
[[target("neon")]] global void packed(v4 *x, v4 *y) { *x = *x + *y; }
global void scalar(v4 *x, v4 *y) { *x = *x + *y; }
""", "-march=armv7-a")
    assert ".fpu neon" in asm and asm.count("vadd.i32") == 1
    compile_x("""
[[target("neon")]] global f32 ping(f32 a, f32 b, u32 n) {
    while (n--) { f32 t = a; a = b; b = t; }
    return a;
}
""", "-march=armv7-a", "-mthumb", "-mabi=aapcs_vfp", "-mvfpv3-d16", "-c", "-o", "ping.o",
              *(f"-ffixed-s{i}" for i in range(2, 32)))
    reject('[[target("no-thumb")]] global void f() {}', "cannot be disabled", "-march=cortex-m0")
elif arch == "aarch64":
    asm = assemble("""
[[target("crc"), noinline]]
global u32 check(in const u8 *data, in uptr length, in u32 state) {
    for (uptr i = 0; i < length; ++i) {
        state ^= (u32)data[i];
        for (u32 b = 0; b < 8u32; ++b)
            state = (state >> 1) ^ (0xedb88320u32 & (0u32 - (state & 1u32)));
    }
    return state;
}
[[target("lse"), noinline]]
global u32 atomic(u32 [[atomic]] *p, u32 v) {
    return $::atomic_fetch_add(p, v, $::memory::relaxed);
}
global u32 plain(u32 [[atomic]] *p, u32 v) {
    return $::atomic_fetch_add(p, v, $::memory::relaxed);
}
""", "-foptimize-crc", "-j2", "-g")
    assert "crc32b" in asm and "ldadd" in asm and "ldxr" in asm
    assert ".arch_extension crc" in asm and ".arch_extension nolse" in asm
elif arch == "powerpc":
    # The GameCube profile provides the known quantization register.
    asm = assemble("""
typedef f32 pair [[vector_size(8), aligned(4)]];
[[target("paired")]] global void fast(pair *x, pair *y) { *x = *x + *y; }
global void plain(pair *x, pair *y) { *x = *x + *y; }
""", "-mprofile=gamecube", "-march=750cl", "-mno-paired")
    assert asm.count("ps_add ") == 1 and ".machine gekko" in asm and ".machine pop" in asm
elif arch == "mips":
    asm = assemble("""
[[target("mips32r2", "rotate")]] global u32 rotate(u32 a) { return (a >> 7) | (a << 25); }
global u32 plain(u32 a) { return (a >> 7) | (a << 25); }
""", "-j2", "-g")
    assert ".set mips32r2" in asm and asm.count("rotr") == 1
    for name in ("mips16", "micromips"):
        reject(f'[[target("{name}")]] global void f() {{}}', "not lowered yet")


def extensions(*opts):
    listing = run(cc, *target, *opts, "--print-features")
    return dict(re.findall(r'^\$::feature::(\S+) target extension \[(\w+)\]', listing, re.M))


# Toggle every switch, including features that imply other features. Check
# the resulting feature set in the preprocessor and compare machine code.
for name, state in extensions().items():
    opts = []
    if arch == "arm":
        if name in ("vfp-abi", "idiv", "mp", "sec", "virt"):
            opts = ["-march=armv7-a"]
        if name in ("v7-m", "v7e-m"):
            opts = ["-mthumb"]
        if name in ("fpv4-sp-d16", "fpv5-sp-d16", "fpv5-d16"):
            opts = ["-march=cortex-m7"]
    if arch == "mips":
        if name in ("fp64", "nan2008"):
            opts = ["-march=mips32r2"]
        if name in ("non-ieee-float", "mmi-vectors", "vu0-vectors"):
            opts = ["-march=r5900"]
        if name == "vfpu":
            opts = ["-march=allegrex"]
        if name == "fix-r10000":
            opts = ["-march=vr4300"]
    if arch == "aarch64" and name == "profile":
        opts = ["-march=generic+profile"]
    if opts:
        state = extensions(*opts)[name]
    setting = ("no-" if state == "enabled" else "") + name
    switch = "-m" + setting
    if arch == "mips" and name in ("mips16", "micromips"):
        # The model recognizes these sets ahead of instruction selection.
        body = "global void f() {}"
        reject(f'[[target("{setting}")]] ' + body, "not lowered yet")
        assert "registered" in compile_x(body, switch, "-S", "-o", "bad.s", fail=True)
        continue
    expected = extensions(*opts, switch)
    checks = "".join(f"#if $::has_feature($::feature::{k}) != {int(v == 'enabled')}\n"
                     f"#error {k}\n#endif\n" for k, v in expected.items())
    body = "global u32 test(u32 a, u32 b) {\n" + checks + "return a*23 + (b >> 7) + $::popcount(a); }\n"
    code = []
    for prefix, flags in [("", [*opts, switch]), (f'[[target("{setting}")]] ', opts)]:
        compile_x(prefix + body, *flags, "-S", "-o", "feature.s")
        text = Path("feature.s").read_text().split("test:\n", 1)[1]
        code.append(text.split(".size", 1)[0])
    assert code[0] == code[1], setting
    run(assembler, *target, *opts, "feature.s", "-o", "feature.o")
