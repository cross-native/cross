# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""One local definition per operation across callers, including private ABIs."""

from pathlib import Path
import re
import subprocess
import sys

cc, arch = sys.argv[1:]
flags = {
    "riscv": ["-target", "riscv64-unknown-linux-gnu", "-march=rv64imac"],
    "x86_64": ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"],
    "aarch64": ["-target", "aarch64-unknown-linux-gnu", "-mabi=aapcs64"],
    "arm": ["-target", "arm-none-eabi", "-mabi=aapcs"],
    "powerpc": ["-target", "powerpc-unknown-linux-gnu", "-march=750", "-mno-hard-float"],
    "mips": ["-target", "mips-unknown-linux-gnu", "-march=mips32r2", "-msoft-float"],
}[arch]
real = "f128" if arch in ("x86_64", "aarch64") else "f64"
source = Path("operations.x")
source.write_text("""
[[section(".caller")]] global F pair(F a, F b) { return a + b; }
global F sum(F a, F b, F c) { return (a + b) + c; }
global F once(F a, F b) { return a * b; }
global u128 quot(u128 a, u128 b, u128 c) { return a / b + b / c; }
global u128 powers(u128 a, u128 b) { return a % 16 + b % 32; }
global u64 masks(u64 a, u64 b) { return a % (1 << 7) + b % (1 << 5); }
""".replace("F", real))


def compile_source(*options, obj=False):
    out = Path("operations.o" if obj else "operations.s")
    subprocess.run([cc, *flags, "-fcheck-machine-writes", *options,
                    "-c" if obj else "-S", source, "-o", out], check=True)
    if not obj:
        return out.read_text()


def check(text):
    for symbol in ("__cross_add_" + real, "__cross_div_u128"):
        assert text.count("\n" + symbol + ":") == 1, symbol
        assert not re.search(r"[.](globl|global)\s+" + symbol, text)
        body = text.split("\n" + symbol + ":")[1].split(".size")[0]
        assert not re.search(r"^\s*[a-z]+\s+.*" + symbol, body, re.M), "recursive shared operation"
    assert "__cross_mul_" not in text and "__cross_rem_" not in text


check(compile_source("-Os", "-ffunction-sections"))
speed = compile_source("-O2")
check(speed)
if arch in ("arm", "powerpc"):
    # The residue rounds the retained pair through two carry consumers.
    addition = speed.split("\n__cross_add_f64:")[1].split(".size")[0]
    if arch == "arm":
        assert re.search(r"\bsbcs\b", addition) and re.search(r"\badcs\b", addition)
    else:
        assert len(re.findall(r"\baddze\b", addition)) >= 2
assert "__cross_add_" not in compile_source("-Os", "-fno-share-operations")
assert "__cross_add_" not in compile_source("-O0")
section = compile_source("-Os", "-foperation-section=.fast", "-fstack-usage")
check(section)
assert ".fast" in section and ".caller" in section
assert "__cross_add_" + real in Path("operations.su").read_text()
compile_source("-Os", "-ffunction-sections", "-g", "-fasynchronous-unwind-tables", obj=True)

if arch == "arm":
    # An ordinary Thumb entry followed by a word-aligned ARM body works
    # on ARMv4T, including on a branch without link from a tail caller.
    thumb = compile_source("-O2", "-mthumb", "-ma32", "-foperation-section=.fast")
    check(thumb)
    assert re.search(r"__cross_add_f64:\s+bx pc\s+nop\s+[.]arm", thumb)
    # At size goals the halfword instructions are the shorter routine.
    short = compile_source("-Os", "-mthumb", "-ma32")
    check(short)
    assert not re.search(r"__cross_add_f64:\s+bx pc", short)
    assert "\n.arm\n" not in compile_source("-Os", "-mthumb", "-mno-a32")
    compile_source("-mthumb", "-O2", "-g", "-fasynchronous-unwind-tables", obj=True)

# Named groups have independent private interfaces, options and sections
# even when the driver combines them into a single ELF object.
other = Path("second.x")
other.write_text(re.sub(r"(global \w+ )", r"\1other_", source.read_text()))
subprocess.run([cc, *flags, "-Os", "-c", source, "second=" + str(other),
                "-o", "groups.o"], check=True)

if arch == "mips":
    # A local symbol cannot carry the lazy-binding relocation reserved
    # for a global function, even when the function has no source AST.
    for pic in ([], ["-mno-shared"]):
        text = compile_source("-Os", "-mabicalls", *pic)
        check(text)
        assert "%call16(__cross_" not in text

# At speed goals a divisor known to fit one word shortens the division in
# place. x86-64 takes a constant with two divides, other targets share it.
half = 64 if arch in ("x86_64", "aarch64", "riscv") else 32
source.write_text("""
global uWIDE small(uWIDE a, uHALF b) { return a / b; }
global uWIDE more(uWIDE a, uHALF b) { return a / b + 1; }
global uWIDE seven(uWIDE a) { return a / 7; }
global iWIDE minus_ten(iWIDE a) { return a / -10; }
global iWIDE nine(iWIDE a) { return a / 9; }
""".replace("WIDE", str(2 * half)).replace("HALF", str(half)))
speed, compact = compile_source("-O2"), compile_source("-Os")
assert f"__cross_div_u{2 * half}" not in speed
assert f"\n__cross_div_u{2 * half}:" in compact and f"\n__cross_div_i{2 * half}:" in compact
if arch == "x86_64":
    assert "__cross_div_" not in speed

if arch == "mips":
    # An integer routine leaves the floating registers alone, so its fixed
    # callers have none to save, with or without an FPU to save them with.
    source.write_text("""
global u64 first(u64 a, u64 b) { return a / b + 1; }
global u64 second(u64 a, u64 b) { return (a ^ 5) / b; }
""")
    for cpu in ("r3000", "mips32r2"):
        text = subprocess.check_output([cc, "-target", "mips-unknown-elf", "-march=" + cpu, "-mabi=o32",
                                        "-Os", "-S", source, "-o", "-"], text=True)
        assert "\n__cross_div_u64:" in text and "$f" not in text

    # o32 promises an eight-byte stack. Its private register convention
    # can still accept that alignment and return the full words unchanged.
    source.write_text("""
global f64 sum(f64 a, f64 b) { return a + b; }
global f64 more(f64 a, f64 b, f64 c) { return (a + b) + c; }
global u64 quot(u64 a, u64 b) { return a / b; }
global u64 next(u64 a, u64 b) { return (a / b) + 1; }
""")
    for cpu in ("r3000", "mips32r2"):
        text = subprocess.check_output([cc, "-target", "mips-unknown-elf", "-march=" + cpu,
                                        "-mabi=o32", "-msoft-float", "-Os", "-fcheck-machine-writes",
                                        "-S", source, "-o", "-"], text=True)
        for wrapper, operation in (("sum", "add_f64"), ("quot", "div_u64")):
            body = text.split("\n" + wrapper + ":")[1].split(".size")[0]
            assert re.search(r"^\s*(?:j|b)\s+__cross_" + operation, body, re.M), (cpu, wrapper)

    # Tail jumps at several exits would duplicate the restores. Keep
    # the one return sequence for the whole function at size goals.
    source.write_text("""
global f64 choose_sum(f64 a, f64 b, f64 c, u32 n) {
    f64 x = a + b;
    f64 y = b + c;
    f64 z = a + c;
    if (n == 1) return x + y;
    if (n == 2) return y + z;
    if (n == 3) return x + z;
    return (x + y) + z;
}
""")
    for level in ("-Os", "-Oz"):
        text = compile_source(level, "-mabi=o32")
        body = text.split("\nchoose_sum:")[1].split(".size")[0]
        assert len(re.findall(r"\blw\s+\$ra,", body)) == 1

    # The core can expand local quad arithmetic even when the ABI has
    # no direct quad result. Sharing must not introduce an invalid call.
    source.write_text("""
global u32 local_quad(u32 x, u32 y) {
    return (u32)((f128)x + (f128)y + (f128)y);
}
""")
    for triple, cpu, abi in [("mips", "vr4300", "o32"), ("mips64", "mips64r2", "n64")]:
        subprocess.run([cc, "-target", triple + "-unknown-elf", "-march=" + cpu, "-mabi=" + abi,
                        "-O1", "-fno-private-abi", "-c", source, "-o", "quad.o"], check=True)

    for level in ("-Os", "-O2"):
        for private in ("-fprivate-abi", "-fno-private-abi"):
            text = subprocess.check_output([cc, "-target", "mips64-unknown-elf", "-march=mips64r2",
                                            "-mabi=n64", "-mhard-float", level, private,
                                            "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
            assert text.count("\n__cross_add_f128:") == 1

if arch == "x86_64":
    # Put the stronger caller first. Its division helper must never
    # become the baseline caller's implementation.
    source.write_text("""
[[target("avx2", "fma")]]
global u128 wide(u128 a, u128 b, u128 c) { return a / b + b / c; }
global u128 base(u128 a, u128 b, u128 c) { return a / b + c / a; }
""")
    text = compile_source("-Os", "-j2")
    helpers = set(re.findall(r"^(__cross_div_u128\w*):", text, re.M))
    assert len(helpers) == 2
    for caller in ("wide", "base"):
        body = text.split("\n" + caller + ":")[1].split(".size")[0]
        calls = re.findall(r"\bcall\s+(__cross_div_u128\w*)", body)
        assert len(calls) == 2 and calls[0] == calls[1]
        helpers.remove(calls[0])
        before = text.split("\n" + calls[0] + ":")[0]
        for feature in ("avx2", "fma"):
            enabled = before.rfind(".arch ." + feature + "\n")
            disabled = before.rfind(".arch .no" + feature + "\n")
            assert (enabled > disabled) == (caller == "wide")
    compile_source("-O2", "-g", obj=True)

if arch == "arm":
    # One use per state. Both must agree on an A32 routine with a Thumb
    # entry. An explicitly A32 source function still has an A32 entry.
    source.write_text("""
global f64 narrow(f64 a, f64 b) { return a + b; }
[[target("no-thumb")]] global f64 full(f64 a, f64 b) { return b + a; }
""")
    text = compile_source("-O2", "-mthumb", "-ma32", "-j2")
    assert text.count("\n__cross_add_f64:") == 1
    assert ".arm\n.thumb\n" not in text  # .arm would pad the preceding Thumb code with zeroes.
    assert re.search(r"__cross_add_f64:\s+bx pc\s+nop\s+[.]arm", text)
    for caller in ("narrow", "full"):
        body = text.split("\n" + caller + ":")[1].split(".size")[0]
        assert "__cross_add_f64" in body and "bx pc" not in body
    compile_source("-O2", "-mthumb", "-ma32", "-g", obj=True)

# Both source orders must call the same operation. Two words of
# quotient and two of remainder travel as one 128-bit result. Two
# 128-bit results need a separate remainder home.
for width in sorted({2 * half, 128}):
    for prefix in ("i", "u"):
        ty = prefix + str(width)
        source.write_text("""
global NUM left(NUM a, NUM b) { return (a / b) ^ (a % b); }
global NUM right(NUM a, NUM b) { return (a % b) - (a / b); }
""".replace("NUM", ty))
        for level in ("-Os", "-Oz"):
            text = compile_source(level)
            assert text.count("\n__cross_divmod_" + ty + ":") == 1, (arch, level, ty)
            assert "__cross_div_" not in text and "__cross_rem_" not in text
            if arch == "powerpc" and width == 64:
                # The System V ABI can return a doubleword but cannot
                # return the packed pair. Share via a remainder slot.
                sysv = compile_source(level, "-mabi=sysv_ppc")
                assert sysv.count("\n__cross_divmod_" + ty + ":") == 1
        assert "__cross_divmod_" not in compile_source("-O2")
        assert "__cross_divmod_" not in compile_source("-Os", "-fno-share-operations")

if arch == "arm":
    # Preserve the reciprocal multiply when the high product is native.
    source.write_text("global u32 scale(u32 x, u32 y) { return x / 3 + y / 5; }\n")
    for cpu in [("-march=armv5te",), ("-march=armv4t", "-mthumb")]:
        text = compile_source("-Os", *cpu)
        assert "__cross_div_u32" not in text and text.count("umull ") == 2

    # A constant divisor can reach the use through several loop phis.
    source.write_text("""
static u32 width(const u32 x) { return 1; }
global u32 steps(u32* a, u32 n) {
    const u32 w = width(n);
    u32 total = 0;
    while (n) {
        u32 y = *a;
        while (y) {
            if (y & 1) total += y / w + n / w;
            y >>= 1;
        }
        a += 1;
        n -= 1;
    }
    return total;
}
""")
    assert "__cross_div_u32" not in compile_source("-Os", "-march=armv5te")
