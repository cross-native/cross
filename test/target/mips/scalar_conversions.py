# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import math
import random
import shutil
import struct
import subprocess
import sys
from pathlib import Path

cc, directory, cpu, endian, level = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)
tests = Path(__file__).resolve().parents[2]

if not all(shutil.which(tool) for tool in ("llvm-mc", "qemu-system-mips64", "qemu-system-mips64el")):
    sys.exit(77)


def nearest_integer_image(value, width):
    """Round a mathematical integer directly to the destination IEEE format."""
    precision, bias = (24, 127) if width == 32 else (53, 1023)
    if not value:
        return 0
    magnitude = abs(value)
    exponent = magnitude.bit_length() - 1
    shift = exponent - (precision - 1)
    if shift > 0:
        unit = 1 << shift
        significand, remainder = divmod(magnitude, unit)
        significand += 2 * remainder > unit or (2 * remainder == unit and significand & 1)
    else:
        significand = magnitude << -shift
    # Adding includes the carry when rounding crosses a power of two.
    return ((value < 0) << (width - 1)) + ((exponent + bias - 1) << (precision - 1)) + significand


def unpack(raw, bits):
    return struct.unpack(">f" if bits == 32 else ">d", raw.to_bytes(bits // 8, "big"))[0]


def image(value, bits):
    return int.from_bytes(struct.pack(">f" if bits == 32 else ">d", value), "big")


random_values = random.Random(16400)
integers = {0, 1, 2, 3, 7}
for exponent in (24, 31, 32, 50, 52, 53, 55, 60, 62, 63, 64):
    integers.update((1 << exponent) + offset for offset in (-3, -2, -1, 0, 1, 2, 3))
# The doubles round the +/-1 to the exact midpoint in these cases.
for exponent in (54, 55, 62, 63):
    half_ulp = 1 << (exponent - 24)
    for midpoint in (half_ulp, 3 * half_ulp):
        integers.update((1 << exponent) + midpoint + offset for offset in (-1, 0, 1))
integers.update(random_values.getrandbits(64) for _ in range(40))
integers |= {-value for value in integers}

wide_native = cpu in ("vr4300", "r4000", "mips64", "mips64r6", "mips64-fp32", "r4650")
float_widths = (32,) if cpu == "r4650" else (32, 64)
word_bits = (32, 64)
cases = []
functions = []

for bits in float_widths:
    for size in word_bits:
        for signed in (True, False):
            name = ("i" if signed else "u") + str(size)
            if size == 64:
                to_name = f"{name}_to_f{bits}"
                functions.append(f"""
[[noinline, runtime_only]] static u{bits} {to_name}(in {name} n) {{
    union {{ f{bits} number; u{bits} bits; }} result;
    result.number = (f{bits})n;
    return result.bits;
}}""")
                samples = [(value % (1 << size), nearest_integer_image(value, bits))
                           for value in sorted(integers)
                           if -(1 << (size - 1)) * signed <= value < 1 << (size - signed)]
                cases.append((to_name, size, name, bits, samples))
            from_name = f"f{bits}_to_{name}"
            functions.append(f"""
[[noinline, runtime_only]] static u{size} {from_name}(in u{bits} n) {{
    union {{ f{bits} number; u{bits} bits; }} input;
    input.bits = n;
    return (u{size})({name})input.number;
}}""")
            inputs = {image(x, bits) for x in (0.0, -0.0, 0.5, -0.5, 0.9999, -0.9999,
                                              1.0, -1.0, 1.5, -1.5, 1.999, -1.999)}
            for exponent in (24, 30, 31, 32, 49, 50, 51, 52, 53, 54, 55, 62, 63, 64):
                p = image(float(1 << exponent), bits)
                for offset in (-3, -2, -1, 0, 1, 2, 3):
                    inputs.update((p + offset, (p + offset) | (1 << (bits - 1))))
            if bits == 64:
                inputs.update(image(x, bits) for x in (2**31 - 0.5, -2**31 - 0.5, 2**32 - 0.5))
            if cpu != "vr4300":
                inputs.update((1, 1 << (bits - 1) | 1))
            inputs.update(random_values.getrandbits(bits) for _ in range(100))
            samples = []
            for raw in sorted(inputs):
                value = unpack(raw, bits)
                if math.isfinite(value):
                    integer = math.trunc(value)
                    if -(1 << (size - 1)) * signed <= integer < 1 << (size - signed):
                        samples.append((raw, integer % (1 << size)))
            cases.append((from_name, bits, f"u{bits}", size, samples))

# Invalid inputs execute at runtime on the hardware and software paths.
# The numeric result of a finite out-of-range conversion is undefined.
# Only the native word/long paths are expected to raise the hardware flag.
functions.append("""
global void clear_fcsr(in u32 state);
global u32 flags();
global volatile u64 sink;
""")

body = []
for index, (name, inbits, in_type, outbits, samples) in enumerate(cases, 1):
    rows = ",\n".join(f"{{0x{i:x}u{inbits}, 0x{o:x}u{outbits}}}" for i, o in samples)
    functions.append(f"""
struct sample_{index} {{ u{inbits} input; u{outbits} output; }};
static const struct sample_{index} samples_{index}[{len(samples)}] = {{
{rows}
}};
""")
    body.append(f"""
    for (u32 i = 0; i < {len(samples)}u32; ++i) {{
        if ({name}(({in_type})samples_{index}[i].input) != samples_{index}[i].output)
            return {index}u32;
    }}""")

for bits in float_widths:
    infinity = image(math.inf, bits)
    sign = 1 << (bits - 1)
    fraction = 23 if bits == 32 else 52
    for size in word_bits:
        for signed in (True, False):
            name = ("i" if signed else "u") + str(size)
            boundary = image(float(1 << (size - signed)), bits)
            exceptional = [infinity, infinity | sign, infinity | 1,
                           infinity | (1 << (fraction - 1)), boundary]
            if signed:
                # The adjacent float past the negative endpoint may still
                # truncate to that endpoint for a double-to-word cast.
                raw = sign | (boundary + 1)
                if math.trunc(unpack(raw, bits)) < -(1 << (size - 1)):
                    exceptional.append(raw)
            for raw in exceptional:
                body.append(f"""
    clear_fcsr(0u32);
    sink = (u64)f{bits}_to_{name}(0x{raw:x}u{bits});""")
                if size == 32 or wide_native:
                    body.append("    if (flags() != 0x40u32) return 20u32;")
    threshold = 1 << (24 if bits == 32 else 53)
    for name, exact, inexact in (("i64", threshold, threshold + 1),
                                 ("i64", -threshold, -threshold - 1),
                                 ("u64", 1 << 63, (1 << 63) + 1)):
        for value, flags in ((exact, 0), (inexact, 4)):
            body.append(f"""
    clear_fcsr(0u32);
    sink = (u64){name}_to_f{bits}(({name})0x{value % (1 << 64):x}u64);
    if (flags() != {flags}u32) return 23u32;""")
    for size in word_bits:
        # A doubleword made of words may start with a word conversion.
        inexact = "flags() != 4u32" if size == 32 or wide_native else "(flags() & ~4u32) != 0u32"
        body.append(f"""
    clear_fcsr(0u32);
    sink = (u64)f{bits}_to_i{size}(0x{image(1.75, bits):x}u{bits});
    if ({inexact}) return 21u32;
    clear_fcsr(0u32);
    sink = (u64)f{bits}_to_i{size}(0x{image(-1.0, bits):x}u{bits});
    if (flags() != 0u32) return 22u32;""")

source = out / "conversions.x"
source.write_text("\n".join(functions) + "\nglobal u32 test_entry() {\n" +
                  "\n".join(body) + "\n    return 0u32;\n}\n")
extra = f"-{level} -fno-eval-calls"
startup = out / "start.s"
startup_name = "mips_n64_entry_start.s" if cpu in ("mips64", "mips64r6") else "mips_entry_start.s"
startup_text = (tests / "support" / startup_name).read_text().replace("addiu $9,$0,'F'", "addiu $9,$2,'a'")
paired = cpu in ("vr4300", "r4000")
if paired:
    startup_text = startup_text.replace("trap_handler:\n",
        "trap_handler:\n        b paired_conversion\n        nop\nunexpected_conversion_exception:\n")
    startup_text += Path(__file__).with_name("scalar_conversions_fr0.s").read_text()
startup.write_text(startup_text + """
        .text
        .globl clear_fcsr
clear_fcsr:
        ctc1 $4,$31
        nop
        jr $31
        nop
        .globl flags
flags:
        cfc1 $2,$31
        nop
        jr $31
        andi $2,$2,0x7c
""")

if cpu in ("mips64", "mips64r6"):
    args = [f"-DN64_ENDIAN={endian}", f"-DMIPS_RELEASE6={'ON' if cpu.endswith('r6') else 'OFF'}",
            f"-DN64_QEMU_CPU={'I6400' if cpu.endswith('r6') else 'MIPS64R2-generic'}",
            f"-DEXTRA_FLAGS=-march={cpu} {extra}", f"-DSTARTUP={startup}",
            f"-DLINKER={tests / 'target/mips/bare-n64.ld'}", "-P", tests / "target/mips/n64_runtime.cmake"]
else:
    arch = "mips64" if cpu == "mips64-fp32" else cpu
    qemu_cpu = {"mips32r2": "24Kf", "mips64-fp32": "MIPS64R2-generic"}.get(cpu, "R4000")
    if paired:
        extra += " -fno-delayed-branch"
    cc_flags = ";".join(extra.split())
    startup_flags = []
    if cpu == "r4650":
        startup_flags = [f"-DSTARTUP_AS={Path(cc).with_name('as')}", f"-DLD={Path(cc).with_name('ld')}",
                         "-DSTARTUP_AS_FLAGS=-march=r4650;-mabi=o32"]
    args = [f"-DMIPS_CPUS={arch}", f"-DMIPS_ENDIANS={endian[0]}", f"-DQEMU_CPU={qemu_cpu}",
            f"-DCC_FLAGS={cc_flags}", f"-DSTARTUP={startup}", *startup_flags,
            "-DEXPECTED=P", "-P", tests / "language/semantics/mips.cmake"]

print("Conversion failure letters:", " ".join(f"{chr(97 + i)}={c[0]}" for i, c in enumerate(cases, 1)),
      "u=invalid,v=inexact,w=exact,x=integer-rounding-flags", flush=True)


def run_cmake(input_path, options):
    subprocess.run(["cmake", f"-DCC={cc}", f"-DSOURCE={input_path}",
                    f"-DOUTPUT={out / cpu}", *options], check=True)


run_cmake(source, args)
if cpu == "r4650":
    triple = "mipsel-unknown-elf" if endian == "little" else "mips-unknown-elf"
    assembly = subprocess.check_output([cc, "-S", f"-{level}", "-fno-eval-calls", "-march=r4650",
                                         f"-target={triple}", "-mabi=o32", source, "-o", "-"], text=True)
    assert not any(op in assembly for op in ("cvt.s.l", "trunc.l.s", "dmfc1", "dmtc1")), assembly
print(f"{cpu} {endian} {level}: {sum(len(c[-1]) for c in cases)} reference conversions")

if cpu == "r3000" and level == "O2":
    model = tests / "middle/floating_environment/environments.xm"
    trap_flags = cc_flags + f";--model={model};-mprofile=flush-inexact-fp"
    for behavior, expected, code in (
        ("strict", "T", """
[[noinline, runtime_only]] global void discard(in f64 value) { (i32)value; }
global u32 test_entry() {
    clear_fcsr(128u32);
    discard(1.75);
    return 1u32;
}
"""),
        ("maytrap", "P", """
[[noinline, runtime_only]] global i32 guarded(in f64 value, in bool execute) {
    if (execute) return (i32)value;
    return 0;
}
global u32 test_entry() {
    clear_fcsr(128u32);
    return (u32)guarded(1.75, (bool)0);
}
"""),
    ):
        trap_source = out / f"{behavior}.x"
        trap_source.write_text("global void clear_fcsr(in u32 state);\n" + code)
        trap_args = [f"-DCC_FLAGS={trap_flags};-ffp-exception-behavior={behavior}"
                     if isinstance(arg, str) and arg.startswith("-DCC_FLAGS=")
                     else f"-DEXPECTED={expected}" if arg == "-DEXPECTED=P" else arg for arg in args]
        run_cmake(trap_source, trap_args)
