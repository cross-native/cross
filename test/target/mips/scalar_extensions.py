# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import re
import shutil
import subprocess
import sys
from pathlib import Path

compiler, directory, mode = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)
tests = Path(__file__).resolve().parents[2]


def run(*args):
    result = subprocess.run(args, capture_output=True, text=True, timeout=60)
    assert result.returncode == 0, f"{args}\n{result.stdout}\n{result.stderr}"
    return result.stdout


def source(name, code):
    path = out / f"{name}.x"
    path.write_text(code)
    return path


fields = """
[[noinline, runtime_only]] global u32 field32(in u32 a) {
    return (a & ~0xff00u32) | 0x500u32;
}
[[noinline, runtime_only]] global u64 field64(in u64 a, in u64 b) {
    return (a & ~0xff00u64) | ((b & 0xffu64) << 8u32);
}
global u32 test_entry() {
    return field32(0xb0071234u32) == 0xb0070534u32 &&
           field64(0x8877665544332211u64, 0xffaau64) == 0x887766554433aa11u64
        ? 0u32 : 1u32;
}
"""
octeon = """
global u32 landed;
[[noinline, runtime_only]] global u32 byteadd(in u32 a, in u32 b) {
    return (a+b)&255u32;
}
[[noinline, runtime_only]] global u64 field(in u64 a) {
    return (a & 31u64) << 41u32;
}
[[noinline, runtime_only]] global i64 signed_field(in i64 a) {
    return (a << 25u32) >> 44u32;
}
[[noinline, runtime_only]] global u32 match(in u64 a, in u64 b) {
    return a == b ? 1u32 : 0u32;
}
[[noinline, runtime_only]] global u32 small(in i64 a) {
    return a != -59i64 ? 1u32 : 0u32;
}
[[noinline, runtime_only]] global u32 count32(in u32 a) { return $::popcount(a); }
[[noinline, runtime_only]] global u32 count64(in u64 a) { return $::popcount(a); }
[[noinline, runtime_only]] global u64 product(in u64 a, in u64 b) { return a*b; }
[[noinline, runtime_only]] global u32 bit(in u64 a, in u32 b) {
    if ((a & (1u64 << 42u32)) == 0u64) {
        landed = b;
        return b+17u32;
    }
    return b*11u32;
}
global u32 test_entry() {
    if (byteadd(0xffffffd0u32, 60u32) != 12u32) return 1u32;
    if (field(0x39u64) != (25u64 << 41u32)) return 2u32;
    if (signed_field((i64)0xffffffffffa80000u64) != -11i64) return 3u32;
    if (match(0x8000000000000000u64, 0x8000000000000000u64) != 1u32 ||
        match(0x8000000000000000u64, 0u64) != 0u32) return 4u32;
    if (small(-59i64) != 0u32 || small(-58i64) != 1u32) return 5u32;
    if (count32(0x80000003u32) != 3u32 || count64(0x8000000100000003u64) != 4u32) return 6u32;
    if (product(0x100000000u64, 15u64) != 0xf00000000u64) return 7u32;
    if (bit(1u64 << 42u32, 3u32) != 33u32 || landed != 0u32 ||
        bit(1u64 << 41u32, 5u32) != 22u32 || landed != 5u32) return 8u32;
    return 0u32;
}
"""
atomic = """
global u32 [[atomic]] word;
global u64 [[atomic]] doubleword;
[[noinline, runtime_only]] global void add32(in u32 n) {
    $::atomic_fetch_add(&word, n, $::memory::seq_cst);
}
[[noinline, runtime_only]] global void add64(in u64 n) {
    $::atomic_fetch_add(&doubleword, n, $::memory::seq_cst);
}
[[noinline, runtime_only]] global u64 keep64(in u64 n) {
    return $::atomic_fetch_add(&doubleword, n, $::memory::seq_cst);
}
"""
multiply = """
[[noinline, runtime_only]] global u32 product(in u32 a, in u32 b) {
    return a*b;
}
[[noinline, runtime_only]] global u32 accrue(in u32 a, in u32 b, in u32 c) {
    return a*b+c;
}
global u32 test_entry() {
    return product(0xf0000000u32, 0x1234567u32) == 0x90000000u32 &&
           accrue(0xf0000000u32, 0x1234567u32, 0x71112222u32) == 0x01112222u32
        ? 0u32 : 1u32;
}
"""
dsp = """
[[noinline, runtime_only]] global u32 halve(in u32 a, in u32 b) {
    u32 r;
    $::_adduh_qb(r, a, b);
    return r;
}
[[noinline, runtime_only]] global u32 reverse(in u32 a) {
    u32 r;
    $::_bitrev(r, a);
    return r;
}
global u32 test_entry() {
    return halve(0xd0b09070u32, 0x1080f0ffu32) == 0x7098c0b7u32 &&
           reverse(0xbeef0083u32) == 0xc100u32 ? 0u32 : 1u32;
}
"""

dsp64 = """
global u32 test_entry() {
    u32 result;
    u32 zero = 0u32;
    $::_mthi(zero, 1);
    $::_mtlo(zero, 1);
    u64 a = 0x0101010100000000u64;
    u64 b = 0x0202020200000000u64;
    $::_dpau_h_obl(1, a, b);
    $::_mflo(result, 1);
    return result == 8u32 ? 0u32 : 1u32;
}
"""


crc = """
[[noinline, runtime_only]] global u32 crc(in u32 initial, in u32 datum) {
    u32 r = initial;
    $::_crc32b(r, datum);
    return r;
}
global u32 test_entry() { return crc(0u32, 1u32) == 0x77073096u32 ? 0u32 : 1u32; }
"""
mt = """
global u32 test_entry() {
    u32 before;
    u32 after;
    $::_dmt(before);
    $::_dmt(after);
    return (after & (1u32 << 15u32)) == 0u32 ? 0u32 : 1u32;
}
"""
atomic_runtime = atomic + """
global u32 test_entry() {
    add32(42u32);
    add64(0x1122334455667788u64);
    if (keep64(2u64) != 0x1122334455667788u64) return 1u32;
    if (word != 42u32 || doubleword != 0x112233445566778au64) return 2u32;
    return 0u32;
}
"""


def compile(target, cpu, abi, path):
    flags = ("-target", target + "-unknown-elf", f"-mabi={abi}",
             f"-march={cpu}", "-O2", "-fno-eval-calls")
    assembly = run(compiler, *flags, "-S", path, "-o", "-")
    run(compiler, *flags, "-c", path, "-o", out / f"{target}-{cpu}-{abi}-{path.stem}.o")
    return assembly


def expect(assembly, *mnemonics):
    for mnemonic in mnemonics:
        assert re.search(mnemonic, assembly), f"missing {mnemonic}\n{assembly}"


if mode == "compile":
    for endian in ("", "el"):
        assembly = compile("mips"+endian, "mips32r2", "o32", source("fields", fields))
        expect(assembly, r"\bins\s")
        for abi in ("o32", "x32", "eabi32"):
            assembly = compile("mips"+endian, "mips64r2", abi, source("fields", fields))
            expect(assembly, r"\bins\s", r"\bdins\s")

        assembly = compile("mips64"+endian, "octeon2", "n64", source("octeon", octeon))
        expect(assembly, r"\bbaddu\s", r"\bcins32\s", r"\bexts\s", r"\bseq\s",
               r"\bsnei\s", r"\bpop\s", r"\bdpop\s", r"\bdmul\s", r"\bbbit(?:032|132)\s")
        assembly = compile("mips64"+endian, "octeon2", "n64", source("atomic", atomic))
        expect(assembly, r"\bsaa\s", r"\bsaad\s", r"\blld\s", r"\bscd\s")
        for cpu in ("r3900", "r5900"):
            assembly = compile("mips"+endian, cpu, "o32", source("multiply", multiply))
            expect(assembly, r"\bmult\s+[^,\n]+,[^,\n]+,[^,\n]+")
        assembly = compile("mips64"+endian, "vr5400", "n64", source("multiply", multiply))
        expect(assembly, r"\bmtlo\s", r"\bmacc\s")
    sys.exit(0)

if not (shutil.which("qemu-system-mips64") and shutil.which("qemu-system-mips64el")):
    print("skipping MIPS runtime tests: QEMU system emulators are required")
    sys.exit(77)

dsp_start = out / "dsp-start.s"
startup_source = (tests / "support/mips_entry_start.s").read_text()
dsp_start.write_text(startup_source.replace(
    "lui $9,0x2000", "lui $9,0x2100"))  # Status.MX enables the DSP ASE.
n64_start = tests / "support/mips_n64_entry_start.s"
dsp64_start = out / "dsp64-start.s"
dsp64_start.write_text(n64_start.read_text().replace("lui $9,0x2400", "lui $9,0x2500"))
for endian, letter in (("big", "b"), ("little", "l")):
    n64_cases = [
        ("octeon2", "Octeon68XX", "octeon", octeon, ""),
        ("octeon2", "Octeon68XX", "atomic", atomic_runtime, "-fno-machine-combine"),
        ("vr5400", "VR5432", "multiply", multiply, ""),
        ("loongson3a", "Loongson-3A1000", "fields", fields, ""),
        ("i6400", "I6400", "crc", crc, ""),
    ]
    emulator = "qemu-system-mips64el" if endian == "little" else "qemu-system-mips64"
    version = re.search(r"QEMU emulator version (\d+)\.(\d+)", run(emulator, "--version"))
    cpus = run(emulator, "-cpu", "help").split()
    # QEMU 11.1 added the Octeon store-atomic instructions.
    if version and tuple(map(int, version.groups())) >= (11, 1):
        n64_cases.append(("octeon2", "Octeon68XX", "store-atomic", atomic_runtime, ""))
    if "mips64dspr2" in cpus:
        n64_cases.append(("gs464e", "mips64dspr2", "dsp64", dsp64, ""))
    for cpu, qemu_cpu, name, code, extra in n64_cases:
        startup = dsp64_start if name == "dsp64" else n64_start
        run("cmake", f"-DCC={compiler}", f"-DSOURCE={source(name, code)}",
            f"-DSTARTUP={startup}",
            f"-DLINKER={tests / 'target/mips/bare-n64.ld'}", f"-DN64_ENDIAN={endian}",
            f"-DN64_QEMU_CPU={qemu_cpu}", f"-DMIPS_SOFT_FLOAT={'ON' if cpu == 'octeon2' else 'OFF'}",
            f"-DMIPS_RELEASE6={'ON' if cpu == 'i6400' else 'OFF'}",
            f"-DEXTRA_FLAGS=-march={cpu} -fno-eval-calls {extra}",
            f"-DOUTPUT={out / f'{cpu}-{name}-{endian}'}", "-P", tests / "target/mips/n64_runtime.cmake")
    for cpu, qemu_cpu, name, code, startup in (
        ("74kf", "74Kf", "dsp", dsp, dsp_start),
        ("34kf", "34Kf", "mt", mt, tests / "support/mips_entry_start.s"),
        ("mips64r2", "MIPS64R2-generic", "fields", fields, tests / "support/mips_entry_start.s"),
    ):
        run("cmake", f"-DCC={compiler}", f"-DSOURCE={source(name, code)}",
            f"-DSTARTUP={startup}", f"-DMIPS_CPUS={cpu}", f"-DMIPS_ENDIANS={letter}",
            f"-DQEMU_CPU={qemu_cpu}", "-DCC_FLAGS=-fno-eval-calls", "-DEXPECTED=P",
            f"-DOUTPUT={out / name}", "-P", tests / "language/semantics/mips.cmake")
    if "R5900" in cpus:
        # Shut down through Malta's reset register with -no-reboot. The R5900
        # decoder does not recognize the SDBBP semihosting exit.
        startup = out / "r5900-start.s"
        startup.write_text(startup_source.replace(".word 0x7000007f",
            "lui $8,0xbf00\n        addiu $9,$0,0x42\n        sw $9,0x500($8)"))
        binaries = Path(compiler).parent
        run("cmake", f"-DCC={compiler}", f"-DSOURCE={source('multiply', multiply)}",
            f"-DSTARTUP={startup}", f"-DSTARTUP_AS={binaries / 'as'}", f"-DLD={binaries / 'ld'}",
            "-DSTARTUP_AS_FLAGS=-march=r5900;-mabi=o32;-msoft-float",
            "-DMIPS_CPUS=r5900", f"-DMIPS_ENDIANS={letter}", "-DQEMU_CPU=R5900",
            "-DCC_FLAGS=-fno-eval-calls", "-DEXPECTED=P", f"-DOUTPUT={out / 'r5900'}",
            "-P", tests / "language/semantics/mips.cmake")
