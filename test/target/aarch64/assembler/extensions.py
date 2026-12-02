#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise each A64 extension layout with different operand and register values."""

import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

TABLE = Path(__file__).resolve().parents[4] / "src/target/aarch64/extension_table.inc"
LAYOUT = re.compile(r'^    \{"([^"]*)", \{\{(.*?)\}\}, \{\{(.*?)\}\}, \{\{(.*?)\}\}\},$')
FORM = re.compile(r'^    \{"([^"]+)", "([^"]*)", (0x[0-9a-f]+), (\d+), \{[^}]*\}\},$')
OPERAND = re.compile(r'\{"(\w+)", (-?\d+), (-?\d+), (-?\d+), (-?\d+)\}')
ARCH = dict(
    rcpc="rcpc",
    rcpc2="rcpc2",
    rcpc3="rcpc3",
    mte="memtag",
    pauth="pauth-lr",
    sve="sve",
    sve2="sve2",
    sve2p1="sve2p1",
    sme="sme",
    sme2="sme2",
    sve_crypto="sve2-aes+sve2-sha3+sve2-sm4+sve2-bitperm",
    sve_math="f32mm+f64mm+i8mm+bf16",
    sme_math="sme2+sme-f64f64+sme-i16i64+sme-f16f16+sme-b16b16",
)
LLVM = dict(memtag="mte", rcpc2="rcpc-immo", **{"sme-b16b16": "sme-b16b16"})


def family(mnemonic, gate):
    if mnemonic.startswith(("smstart", "smstop")):
        return "sme"
    if mnemonic == "pacm":
        return "pauth"
    first = gate.split("|")[0]
    if first in ("rcpc3&simd", "rcpc3"):
        return "rcpc3"
    if "sve-b16b16" in gate:
        return "sme_math"
    if any(k in gate for k in ("sve-aes", "sve-bitperm", "sve-sha3", "sve-sm4")):
        return "sve_crypto"
    if first.startswith("sve2-"):
        return "sve_crypto"
    if any(s in gate for s in ("f64mm", "f32mm", "i8mm", "bf16")):
        return "sve_math"
    if first.startswith(("sme-", "sme2&")):
        return "sme_math"
    return {"pauth-lr": "pauth", "memtag": "mte"}.get(first, first)


def table():
    layouts = []
    for line in TABLE.read_text().splitlines():
        if m := LAYOUT.fullmatch(line):
            ops = [(k, *map(int, v)) for k, *v in OPERAND.findall(m[2])]
            ties = [tuple(map(int, p)) for p in re.findall(r"\{(\d+), (\d+)\}", m[4])]
            layouts.append((m[1], ops, ties))
        if m := FORM.fullmatch(line):
            yield m[1], m[2], int(m[3], 16), layouts[int(m[4])]


def sample(op, value, variant):
    kind, low, high, step, origin = op
    if kind in ("x", "w", "xsp", "wsp"):
        if value == 31:
            return {"x": "xzr", "w": "wzr", "xsp": "sp", "wsp": "wsp"}[kind]
        return kind[0] + str(value)
    if kind in ("p", "p_or_pn", "pn", "z", "v", "b", "h", "s", "d", "q", "za"):
        return ("p" if kind == "p_or_pn" else kind) + str(value)
    if "list" in kind:
        bank, n, elem, stride = re.fullmatch(r"([zp])list(\d)([bhsdq])(\d+)", kind).groups()
        if int(stride) > 1:
            value = (value // 16) * 16 + (value % int(stride))
        regs = [
            f"{bank}{(value + i * int(stride)) % (32 if bank == 'z' else 16)}.{elem}"
            for i in range(int(n))
        ]
        return "{" + ", ".join(regs) + "}"
    if kind.startswith("range"):
        return f"{value}:{value + step - 1}"
    if kind == "fpzero":
        return ("#0.0", "#0.000", "#0.00", "0.0")[variant]
    if kind == "lane":
        return str(value)
    if kind == "tiles":
        return ("{za}", "{za0.s, za2.s}", "{za1.d, za6.d}", "{}")[variant]
    if kind == "vl":
        return ("vlx2", "vlx4")[value]
    if kind == "pattern":
        return ("pow2", "vl7", "all", "#17")[variant]
    if kind == "prf":
        return ("pldl1keep", "pstl2strm", "#15", "pldl3keep")[variant]
    if kind in ("zero_one", "half_two", "half_one", "fp8"):
        return (
            "#"
            + {
                "zero_one": ["0.0", "1.0"],
                "half_two": ["0.5", "2.0"],
                "half_one": ["0.5", "1.0"],
                "fp8": ["-0.125", "1.5"],
            }[kind][variant % 2]
        )
    if "mask" in kind:
        return ("#0xc", "#0xf", "#0x3", "#0x80")[variant]
    if "byte" in kind:
        return ("#3", "#127", "#0", "#17")[variant]
    return "#" + str(value)


def generate(which):
    lines = []
    count = 0
    for name, gate, word, (pattern, ops, ties) in table():
        if family(name, gate) != which:
            continue
        count += 1
        for variant in range(4):
            values = []
            for index, (_, lo, hi, step, origin) in enumerate(ops):
                step = abs(step)
                value = [
                    lo,
                    hi,
                    lo + ((index * 7 + 11) % ((hi - lo) // step + 1)) * step,
                    lo + ((index * 3 + 2) % ((hi - lo) // step + 1)) * step,
                ][variant]
                values.append(value)
            for lhs, rhs in ties:
                values[rhs] = values[lhs]
            args = [sample(op, v, variant) for op, v in zip(ops, values)]
            text = re.sub(r"%(\d)", lambda m: args[int(m[1])], pattern)
            lines.append((name + " " + text).strip())
            if name == "movprfx":
                dest = re.match(r"z(\d+)", text)[1]
                size = re.search(r"z\d+\.([bhsd])", text)
                pg = re.search(r"p(\d+)/", text)
                z = "z" + dest + "." + (size[1] if size else "d")
                other = "z" + str((int(dest) + 1) % 32) + z[z.index(".") :]
                lines.append(f"add {z},p{pg[1] if pg else 0}/m,{z},{other}")
    return lines, count


if __name__ == "__main__" and sys.argv[1] == "--generate":
    folder = Path(sys.argv[2])
    folder.mkdir(parents=True, exist_ok=True)
    for which in ARCH:
        lines, count = generate(which)
        (folder / (which + ".s")).write_text("\n".join(lines) + "\n")
        print(which, count, len(lines))

# One distinctive instruction per feature for command-line and in-source gates.
PROBE = {
    "rcpc": "ldaprb w7,[sp]",
    "rcpc2": "ldapursw x1,[sp,#-256]",
    "rcpc3": "stilp x1,x2,[sp,#-16]!",
    "mte": "stz2g sp,[sp],#4080",
    "pauth": "autiasppcr x12",
    "sve": "ptrue p15.d",
    "sve2": "addhnb z13.b,z4.h,z31.h",
    "sve2p1": "ptrue pn8.s",
    "sme": "fmopa za2.s,p3/m,p4/m,z5.s,z6.s",
    "sme2": "zero {zt0}",
    "sve_crypto": "bdep z0.s,z1.s,z2.s",
    "sve_math": "fmmla z0.d,z1.d,z2.d",
    "sme_math": "fmopa za0.d,p0/m,p1/m,z0.d,z1.d",
}

INVALID = {
    "rcpc": ["ldaprb x0,[sp]", "ldapr w0,[xzr]"],
    "rcpc2": ["ldapur w1,[sp,#256]", "stlur x1,[sp,#-257]"],
    "rcpc3": ["ldiapp w0,w1,[x2],#16", "stlr x0,[sp,#8]!", "ldap1 {v1.d}[2],[sp]"],
    "mte": [
        "stg xzr,[sp]",
        "stg sp,[sp,#7]!",
        "ldg sp,[x1]",
        "stgp x1,x2,[sp],#1024",
        "addg x1,sp,#16,#16",
        "subg sp,sp,#1024,#0",
    ],
    "pauth": ["retabsppc #4", "autiasppc #-262144", "autibsppc #-2", "autiasppc external"],
    "sve": [
        "ptrue p16.s",
        "add z1.s,p8/m,z1.s,z2.s",
        "add z1.s,p0/m,z2.s,z3.s",
        "ld1b z0.b,p0/z,[sp,#8,mul vl]",
        "whilelo p0.w,x0,x1",
        "fadd z0.h,p0/m,z0.h,#0.50000000000000000000001",
        "fmax z0.d,p0/m,z0.d,#-0.0",
        "bad .req z7.s",
    ],
    "sve2": ["addhnb z1.b,z2.s,z3.s", "cdot z1.s,z2.b,z8.b[1],#0"],
    "sve2p1": ["ptrue pn7.s"],
    "sme": ["fmopa za4.s,p0/m,p1/m,z0.s,z1.s", "mova za0h.s[w11,1],p1/m,z2.s"],
    "sme2": ["movt zt0[7],x0", "ld1w {z1.s,z7.s},pn8/z,[sp]"],
}
DIRECTIVES = """
.text
.variant_pcs local_func
.variant_pcs entry
.variant_pcs external_func
.hidden entry
.globl entry
.type entry,%function
entry:
.variant_pcs entry
adrp x0,:tlsdesc:tls_object
ldr x1,[x0,:tlsdesc_lo12:tls_object]
add x0,x0,:tlsdesc_lo12:tls_object
.tlsdesccall tls_object
blr x1
local_func:
.tlsdesccall local_tls
blr x0
.weak weak_entry
.variant_pcs weak_entry
weak_entry:
.byte 1
.tlsdesccall tls_object
.byte 2
.section .tdata,"awT",@progbits
local_tls: .word 0
"""
EXTRA = {
    "pauth": [".Lstart:", "nop", "autiasppc .Lstart", "retabsppc .Lstart", "1:", "autibsppc 1b"],
    "sve": [
        "work .req z17",
        "mask .req p3",
        "add work.s,mask/m,work.s,z9.s",
        "ld1w {work.s},mask/z,[sp,#-1,mul vl]",
        ".unreq work",
        ".unreq mask",
        "add z1.d,z1.d,#7,lsl #8",
        "and z8.s,z8.s,#0xff00ff00",
        "ld2w {z31.s-z0.s},p7/z,[sp,#-16,mul vl]",
        "fdup z2.d,#0x70",
        "fadd z2.h,p3/m,z2.h,#0x1p0",
        "dup z1.h,#32768",
        "cpy z0.h,p0/z,#-33024",
        "ptrue p3.s,mul3",
    ],
    "sme": ["zero {za0.d,za3.d,za7.d}"],
    "sve2": ["cadd z31.d,z31.d,z17.d,#270"],
}


def checked(command, log, expect_success=True):
    result = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log.write_bytes(result.stdout)
    if (result.returncode == 0) != expect_success:
        excerpt = result.stdout.decode(errors="replace").splitlines()[:5]
        raise RuntimeError(f"{log.name}: exit {result.returncode}\n" + "\n".join(excerpt))


def check_movprfx(folder, cross, llvm):
    from compare import summary

    accepted = folder / "valid.s"
    accepted.write_text(
        "movprfx z1.s,p2/z,z3.s\n"
        "add z1.s,p2/m,z1.s,z4.s\n"
        "movprfx z1.d,p2/m,z3.d\n"
        "fcvt z1.s,p2/m,z4.d\n"
        "movprfx z1,z3\n"
        "add z1.s,z1.s,#5\n"
        "movprfx z1.s,p2/z,z3.s\n"
        ".Lpair:\n"
        "abs z1.s,p2/m,z4.s\n"
    )
    pred = "movprfx z1.s,p2/z,z3.s\n"
    unpred = "movprfx z1,z3\n"
    incompatible = "a movprfx, suggest replacing movprfx with mov"
    checks = (
        (pred, "ptrue p0.s", incompatible),
        (pred, "add z2.s,p2/m,z2.s,z4.s", "a movprfx writing to a different destination"),
        (pred, "add z1.s,p3/m,z1.s,z4.s", "a predicated movprfx using a different general predicate"),
        (pred, "add z1.d,p2/m,z1.d,z4.d", "a predicated movprfx with a different element size"),
        (pred, "add z1.s,z1.s,#5", "a predicated movprfx, suggest using unpredicated movprfx"),
        (pred, "fmla z1.s,p2/m,z4.s,z1.s", "a movprfx and destination also used as non-destructive source"),
        (unpred, "insr z1.s,s1", "a movprfx and destination also used as non-destructive source"),
        (unpred, "movprfx z1,z2", incompatible),
    )
    rejected = folder / "invalid.s"
    rejected.write_text("".join(prefix + follower + "\n" for prefix, follower, _ in checks) + "nop\n")
    diagnostics = [
        (2 * i, "instruction is unpredictable when following " + reason)
        for i, reason in enumerate([*(case[2] for case in checks), incompatible], 1)
    ]
    diagnostics[-1] = (2 * len(checks) + 1, diagnostics[-1][1])
    for name, command in (("cross", cross), ("llvm", llvm)):
        checked([*command, accepted, "-o", folder / (name + ".o")], folder / (name + "-valid.log"))
        log = folder / (name + "-invalid.log")
        checked([*command, rejected, "-o", folder / (name + "-invalid.o")], log, False)
        actual = [(int(line), message) for line, message in
                  re.findall(r":(\d+):\d+: error: ([^\n]+)", log.read_text())]
        if actual != diagnostics:
            raise RuntimeError(f"{name} MOVPRFX diagnostics differ\n{log.read_text()}")
    if summary(folder / "cross.o") != summary(folder / "llvm.o"):
        raise RuntimeError("valid MOVPRFX sequences differ")
    print(f"MOVPRFX: four valid pairs and {len(diagnostics)} diagnostics match LLVM")
    return 0


def run():
    from compare import summary

    parser = argparse.ArgumentParser()
    parser.add_argument("family", choices=[*ARCH, "elf_directives", "movprfx"])
    parser.add_argument("assembler")
    parser.add_argument("llvm_mc")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    mc = shutil.which(args.llvm_mc or "llvm-mc")
    if not mc:
        print("llvm-mc unavailable")
        return 77
    folder = args.output
    folder.mkdir(parents=True, exist_ok=True)
    which = args.family
    if which == "movprfx":
        return check_movprfx(folder, [args.assembler, "-target", "aarch64-unknown-linux-gnu", "-march=armv8-a+sve"],
                             [mc, "-triple=aarch64", "-filetype=obj", "-mattr=+sve"])
    flags = ARCH.get(which, "").split("+") if which in ARCH else []
    source = folder / "matrix.s"
    forms = 0
    if which == "elf_directives":
        source.write_text(DIRECTIVES)
    else:
        lines, forms = generate(which)
        assert forms, which
        lines.extend(EXTRA.get(which, []))
        source.write_text("\n".join(lines) + "\n")
    cross = [args.assembler, "-target", "aarch64-unknown-linux-gnu"]
    march = "armv8-a" + "".join("+" + flag for flag in flags)
    llvm = [mc, "-triple=aarch64", "-filetype=obj"]
    if flags:
        llvm.append("-mattr=" + ",".join("+" + LLVM.get(flag, flag) for flag in flags))
    for name, command in [("cross", [*cross, "-march=" + march]), ("llvm", llvm)]:
        checked([*command, source, "-o", folder / (name + ".o")], folder / (name + ".log"))
    actual, expected = (summary(folder / (name + ".o")) for name in ("cross", "llvm"))
    if actual != expected:
        if actual["sections"][".text"] != expected["sections"][".text"]:
            a, b = (bytes.fromhex(obj["sections"][".text"][-1]) for obj in (actual, expected))
            offset = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
            print(f".text differs at byte {offset}, word {offset // 4 + 1}")
        raise RuntimeError(
            "objects differ in " + ", ".join(k for k in actual if actual[k] != expected[k])
        )

    def assemble(text, name, succeed, command):
        path = folder / (name + ".s")
        path.write_text(text + "\n")
        checked([*command, path, "-o", folder / (name + ".o")], folder / (name + ".log"), succeed)

    if which in PROBE:
        instruction = PROBE[which]
        select = "\n".join(".arch_extension " + flag for flag in flags)
        assemble(".arch " + march + "\n" + instruction, "arch", True, cross)
        assemble(".arch armv8-a\n" + select + "\n" + instruction, "extension", True, cross)
        assemble(instruction, "base", False, [*cross, "-march=armv8-a"])
        assemble(".arch armv8-a\n" + instruction, "reset", False, [*cross, "-march=" + march])
        if which == "pauth":
            assemble("pacia x0,x1", "independent", False, [*cross, "-march=" + march])
        if which == "sme":
            assemble("smstart za", "streaming-disabled", False, [*cross, "-march=armv8-a"])
        if len(flags) == 1:
            assemble(
                ".arch_extension no" + flags[0] + "\n" + instruction,
                "disable",
                False,
                [*cross, "-march=" + march],
            )
    invalid = INVALID.get(which, [])
    if which == "elf_directives":
        invalid = [".variant_pcs", ".variant_pcs a,b", ".tlsdesccall", ".tlsdesccall sym+4"]
    for i, bad in enumerate(invalid):
        assemble(bad, "cross-invalid-" + str(i), False, [*cross, "-march=" + march])
        assemble(bad, "llvm-invalid-" + str(i), False, llvm)
    print(
        f"{which}: {forms} forms, {len(source.read_text().splitlines())} source lines, "
        f"{len(invalid)} rejected cases; ELF contents, symbols and relocations match LLVM"
    )
    return 0


if __name__ == "__main__" and sys.argv[1] != "--generate":
    sys.exit(run())
