# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""M-profile features, code generation and Thumb encodings."""
from pathlib import Path
import random
import re
import shutil
import subprocess
import sys

from arm_forms import forms, run, section
from thumb_forms import operand_example, round_trip

cc, assembler, directory = sys.argv[1:]
out = Path(directory).resolve()
out.mkdir(parents=True, exist_ok=True)
root = Path(__file__).resolve().parents[3]
m0, m3, m4 = ("thumb" + v + "-none-eabi" for v in ("v6m", "v7m", "v7em"))
m4f = m4 + "hf"


def reject(*args):
    p = subprocess.run(args, cwd=out, capture_output=True, text=True, timeout=10)
    assert p.returncode == 1 and "error:" in p.stderr, (args, p.stderr)


def check_forms(triple, cpu, arch, lines, fpu=None):
    header = ".syntax unified\n" + (".cpu " + cpu if triple == m0 else ".arch " + arch) + "\n.thumb\n"
    if fpu:
        header += ".fpu " + fpu + "\n"
    src = out / "code.s"
    src.write_text(header + "\n".join(line for _, line in lines) + "\n")
    obj = out / "code.o"
    flags = [assembler, "-target", triple]
    run(*flags, src, "-o", obj)
    for tool, options in [("arm-none-eabi-as", ["-mcpu=" + cpu]),
                          ("llvm-mc", ["-triple=" + triple, "-mcpu=" + cpu, "-filetype=obj"])]:
        if shutil.which(tool):
            other = out / "ref.o"
            run(tool, *options, src, "-o", other)
            assert section(obj, ".text") == section(other, ".text"), (tool, cpu)
    for tool, options in [("arm-none-eabi-objdump", ["-M", "reg-names-std"]),
                          ("llvm-objdump", ["--triple=" + triple, "--mcpu=" + cpu])]:
        if shutil.which(tool):
            round_trip(flags, obj, out, lines, tool, options, header)


def code(triple, body, *args, fail=False):
    source = out / "code.x"
    source.write_text(body)
    flags = [cc, "-target", triple, "-O2", *args, "-fcheck-machine-writes"]
    if fail:
        return reject(*flags, "-c", source, "-o", out / "bad.o")
    run(*flags, "-c", source, "-o", out / "program.o")
    text = run(*flags, "-S", source, "-o", "-")
    if shutil.which("arm-none-eabi-as"):
        src = out / "program.s"
        src.write_text(text)
        arch = {m0: "armv6-m", m3: "armv7-m", m4: "armv7e-m", m4f: "armv7e-m"}[triple]
        run("arm-none-eabi-as", "-march=" + arch, src, "-o", out / "gnu.o")
    return text


systems = "apsr iapsr eapsr xpsr ipsr epsr iepsr msp psp primask control".split()
narrow = [(2, op) for op in ("cpsie i", "cpsid i", "svc #37", "bkpt #171", "mov r8,r8",
                             "wfi", "wfe", "sev", "yield", "rev r0,r2", "blx r3")]
common = narrow + [(4, op + " sy") for op in ("dmb", "dsb", "isb")]
for triple, cpu, arch in [(m0, "cortex-m0", "armv6-m"), (m3, "cortex-m3", "armv7-m"),
                          (m4f, "cortex-m4", "armv7e-m")]:
    names = systems + ([] if triple == m0 else ["basepri", "basepri_max", "faultmask"])
    lines = common + [(4, "mrs r3," + name) for name in names]
    lines += [(4, "msr " + name + ",r4") for name in names if not name.endswith("psr")]
    lines += [(4, "msr apsr_nzcvq,r0"), (2, "bx lr")]
    if triple != m0:
        lines += [(2, "cpsid if"), (2, "cpsie f")]
        lines += [(4, s) for s in ("sdiv r2,r3,r4", "udiv r0,r3,r4", "umull r1,r2,r3,r4",
                                    "umlal r1,r2,r3,r4", "ldrexb r1,[r4]", "strexh r1,r3,[r4]", "clrex")]
    if triple == m4f:
        rng = random.Random(660000)
        table = root / "model/arm_thumb.xm"
        source = table.read_text()
        for name, types in forms(table):
            body = source.split('instruction "' + name + '"')[1].split('}')[0]
            if name.endswith("/m") and name.startswith("v"):
                continue
            if '"v7e-m"' in body or (name.startswith("v") and ".f64" not in name and not name.startswith("vmov.32")):
                lines.extend(operand_example(rng, name, types, 0, set()))
        lines += [(4, s) for s in ("msr apsr_g,r3", "msr apsr_nzcvqg,r2", "vfma.f32 s0,s1,s2",
                                    "vfnms.f32 s3,s4,s5", "vcvtb.f32.f16 s0,s1", "vcvtt.f16.f32 s3,s4")]
    if sum(n for n, _ in lines) % 4:
        lines.append((2, "mov r8,r8"))
    check_forms(triple, cpu, arch, lines, "fpv4-sp-d16" if triple == m4f else None)

for unit, precision, regs in [("fpv5-sp-d16", "f32", "s0,s1,s2"), ("fpv5-d16", "f64", "d0,d1,d2")]:
    lines = [(4, f"{op}.{precision} {regs}") for op in ("vadd", "vsub", "vmul", "vdiv", "vfma", "vfnma")]
    lines += [(4, "vmov r0,r1,d4"), (4, "vmov d7,r2,r3")]
    dest, src = ("s27", "s31") if precision == "f32" else ("d13", "d15")
    for mode in "anpmrzx":
        lines.append((4, f"vrint{mode}.{precision} {dest},{src}"))
    for mode in "anpm":
        for kind in ("s32", "u32"):
            lines.append((4, f"vcvt{mode}.{kind}.{precision} s27,{src}"))
    for op in ("vmaxnm", "vminnm", "vseleq", "vselvs", "vselge", "vselgt"):
        lines.append((4, f"{op}.{precision} {regs}"))
    if precision == "f64":
        for half in "bt":
            lines += [(4, f"vcvt{half}.f64.f16 d15,s29"), (4, f"vcvt{half}.f16.f64 s29,d15")]
    check_forms(m4f, "cortex-m7", "armv7e-m", lines, unit)

illegal = [".arm", ".code 32", "blx label", "ldrexd r0,r1,[r2]", "setend be", "mrs r0,cpsr"]
dsp = ["umaal r0,r1,r2,r3", "sadd16 r0,r1,r2", "smlad r0,r1,r2,r3", "uxtab r1,r2,r3", "msr apsr_g,r0"]
for triple, more in [(m0, dsp + ["it eq\nmoveq r0,r1", "cbz r0,label", "clz r0,r1", "umull r1,r2,r3,r4",
                                  "ldrex r0,[r1]", "sdiv r1,r2,r3", "mrs r2,basepri", "cpsie f"]),
                     (m3, dsp + [".arch_extension noidiv"]), (m4, ["vadd.f32 s1,s2,s3"]), (m4f, [
                         "vadd.f64 d1,d2,d3", "vmaxnm.f32 s0,s1,s2", "vrintz.f32 s0,s1",
                         ".fpu fpv5-sp-d16\nvselgt.f64 d0,d1,d2",
                         ".fpu fpv5-d16\nit eq\nvrintneq.f32 s0,s1"])]:
    for line in illegal + more:
        (out / "bad.s").write_text(line + "\nlabel: nop\n")
        reject(assembler, "-target", triple, "bad.s", "-o", "bad.o")

for option in ["-marm", "-ma32", "-munaligned-access", "-midiv"]:
    code(m0, "global u32 f() { return 0; }", option, fail=True)
for option in ["-mno-idiv", "-mno-v7-m", "-mvfpv2", "-mfpv4-sp-d16"]:
    code(m3, "global u32 f() { return 0; }", option, fail=True)
for option in ["-mvfpv2", "-mvfpv3-d16", "-mno-idiv"]:
    code(m4, "global f64 f(f64 x) { return x+x; }", option, fail=True)
for cpu in ("cortex-m0", "cortex-m0plus", "cortex-m0-small"):
    body = "global u64 product(u32 x,u32 y) { return (u64)x*y; }"
    text = code(m0, body, "-march=" + cpu)
    assert "\n.arm\n" not in text and "umull" not in text
small = code(m0, """
[[noinline]] global u32 framed(u32 i) {
    volatile u32 buf[3000];
    buf[i] = i + 1;
    return buf[i];
}
global bool less(u32 x, u32 y) { return x < y; }
global u32 bump(u32 x) { return x + 0x40000u32; }
""", "-Os")
assert small.count("add r13,r7") == 2 and "#508" not in small
assert "sbcs " in small and "lsls " in small.split("bump:")[1].split(".size")[0]
for triple in [m0, m3, m4f]:
    body = "global u32 f(u32 x,u32 y) { return x/y; }"
    assert ("udiv" in code(triple, body)) == (triple != m0)
    body = "[[atomic]] global u64 n; global u64 inc() { return ++n; }"
    code(triple, body, fail=True)
    text = code(triple, body.replace("u64", "u32"), fail=triple == m0)
    if text:
        assert "ldrex" in text and "dmb sy" in text
mixed = """
global f32 single(f32 x, f32 y) { return x+y; }
global f64 wide(f64 x, f64 y) { return x+y; }
global f64 convert(f32 x) { return (f64)x; }
"""
for options, dp in [((), False), (("-march=cortex-m7", "-mfpv5-sp-d16"), False),
                    (("-march=cortex-m7", "-mfpv5-d16"), True)]:
    text = code(m4f, mixed, *options)
    assert "vadd.f32" in text and ("vadd.f64" in text) == dp
    assert ("vcvt.f64.f32" in text) == dp

# A hard-float result can use d0 even on a single-precision FPU.
# The double-precision immediate instruction still needs full VFP.
code(m4f, "global f64 bias() { return 1.25f64; }", "-Os")

# A 64-bit mask leaves the same upper word on every case label.
dispatch = Path(__file__).with_name("m_dispatch.x").read_text()
for triple in (m0, m3, m4f):
    text = code(triple, dispatch).split("dispatch:")[1].split(".size")[0]
    if triple == m0:
        assert text.count("cmp") <= 7
    else:
        assert "tbb" in text or "tbh" in text

# At minimum size an existing binary64 quotient and both conversions
# suffice for a single-precision quotient, even at the subnormal limit.
pair = """
global f32 divide(f32 a, f32 b) { return a / b; }
global f64 divide64(f64 a, f64 b) { return a / b; }
global f32 narrow(f64 a) { return (f32)a; }
global f64 widen(f32 a) { return (f64)a; }
"""
both = pair + pair.replace("divide", "other").replace("narrow", "down").replace("widen", "up")
text = code(m0, both, "-Oz")
part = text.split("__cross_div_f32:")[1].split(".size")[0]
assert "__cross_div_f64" in part and "__cross_convert_f64_f32" in part
single = code(m0, pair.split("global f64")[0], "-Oz")
assert "__cross_div_f64" not in single and "__cross_convert" not in single

# Two brief spills in the normal path should not make the multiplier
# save and restore callee-saved high registers on every invocation.
times = """
global f32 times(f32 a, f32 b) { return a * b; }
global f32 second(f32 a, f32 b) { return a * b; }
"""
product = code(m0, times).split("__cross_mul_f32:")[1].split(".size")[0]
assert not re.search(r"\br(?:8|9|10|11)\b", product)
