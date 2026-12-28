# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate an instruction of each Thumb form and check independent encoders."""

import random
import re
import shutil
import sys
from pathlib import Path

from arm_forms import example, forms, run, section

HEADER = """.syntax unified
.arch armv7-a
.arch_extension idiv
.arch_extension mp
.arch_extension sec
.arch_extension virt
.fpu vfpv3-d16
.thumb
.text
.balign 4
"""
FEATURES = "+hwdiv,+vfp3,+mp,+trustzone,+virtualization"
CONDS = [
    "eq",
    "ne",
    "cs",
    "cc",
    "mi",
    "pl",
    "vs",
    "vc",
    "hi",
    "ls",
    "ge",
    "lt",
    "gt",
    "le",
]


def operand_example(rng, name, types, pc, both):
    op = name.split("/")[0]
    size = 2 if "/t16" in name else 4
    rand = rng.randrange
    choose = rng.choice
    if op == "it":
        cc = rand(14)
        mask = "".join(choose("te") for _ in range(rand(4)))
        yield 2, f"it{mask} {CONDS[cc]}"
        for c in "t" + mask:
            yield 2, f"mov{CONDS[cc ^ (c == 'e')]} r{rand(8)},r{rand(8)}"
        return
    cond = ""
    if types[0] in ("then", "bcond"):
        cond = choose(CONDS)
        if types[0] == "then":
            yield 2, "it " + cond
            pc += 2
    qualifier = ".w" if size == 4 and op in both and op != "blx" else ""
    if (
        ("tmodified" in types and op in ("adc", "adcs", "sbc", "sbcs"))
        or "tupdate" in types
        or op == "mul"
        or name.endswith("/return")
    ):
        qualifier = ""
    if op.startswith("v") or "coproc" in types:
        yield size, example(rng, name, types)
        return
    args = []
    regs = rng.sample([*range(12), 14], 5)
    lows = rng.sample(range(7), 4)
    for t in types[1:]:
        if t in ("gpr", "core_sp", "treg"):
            n = regs.pop()
            if name.endswith("/high"):
                n = rand(8, 13)
            a = f"r{n}"
        elif t == "low":
            a = f"r{lows.pop()}"
        elif t == "tied":
            a = args[0]
        elif t in ("sp", "lr", "pc"):
            a = t
        elif op == "blx":
            a = "arm_peer"
        elif name.endswith("/imm8") and t == "uimm8":
            a = f"#{rand(8, 256)}"
        elif t in ("jump8", "jump11", "jump19", "jump24", "cb", "adr8", "adr12"):
            delta = rand(2, 62) * 2
            if t in ("adr8", "adr12") or op == "blx":
                delta += -(pc + delta) % 4
            a = f".+{delta}"
        elif t == "tmodified":
            n = rand(1, 256)
            a = f"#{choose([n, n * 0x1010101, n * 0x10001, n * 0x1000100, n << rand(1, 25)])}"
        elif t == "tshift" and op in ("mov", "movs"):
            continue
        elif t == "tshift":
            a = choose(["lsl", "asr", "lsr", "ror"]) + f" #{rand(1, 32)}"
        elif t == "right":
            a = f"#{rand(1, 33)}"
        elif t == "zero":
            a = "#0"
        elif t.startswith("words"):
            a = f"#{4 * rand(1, 1 << int(t[5:]))}"
        elif t == "lowbase":
            a = "r7!"
        elif t == "lowlist":
            a = f"{{r{rand(3)}-r{rand(3, 7)}}}"
        elif t == "stacklist":
            a = f"{{r{rand(3)}-r{rand(3, 8)},{'lr' if op == 'push' else 'pc'}}}"
        elif t == "tlist":
            a = f"{{r{rand(5)}-r{rand(8, 12)}}}"
        elif t == "lowaddr":
            unit = 1 if op.endswith("b") else 2 if op.endswith("h") else 4
            a = f"[r{rand(8)}, #{unit * rand(32)}]"
        elif t == "lowreg":
            a = f"[r{rand(8)}, r{rand(8)}]"
        elif t in ("pclit", "stack", "texcl"):
            base = {"pclit": "pc", "stack": "sp", "texcl": "r12"}[t]
            a = f"[{base}, #{4 * rand(256)}]"
        elif t in ("taddr", "tuser"):
            a = f"[r12, #{rand(256 if t == 'tuser' else 4096)}]"
        elif t == "tliteral":
            a = f"[pc, #{rand(-4095, 4096)}]"
        elif t in ("tupdate", "tdual"):
            offset = (4 if t == "tdual" else 1) * rand(1, 256)
            a = f"[r12, #-{offset}]"
            if not op.startswith("p"):
                a = choose([a, a + "!", f"[r12], #{offset}"])
        elif t == "tindex":
            a = f"[r12, r{rand(12)}, lsl #{rand(4)}]"
        elif t == "table":
            a = f"[pc,r{rand(13)}" + (",lsl #1]" if op == "tbh" else "]")
        elif t == "uimm5" and op in ("lsl", "lsls", "rors", "ror"):
            a = f"#{rand(1, 32)}"
        elif t == "uimm5" and op in ("sbfx", "ubfx", "bfi", "bfc"):
            n = (
                rand(1, 33 - int(args[-1][1:]))
                if args[-1].startswith("#")
                else rand(32)
            )
            a = f"#{n}"
        else:
            a = example(rng, name, ["al", t]).split(" ", 1)[1]
        args.append(a)
    yield size, (op + cond + qualifier + " " + ", ".join(args)).strip()


def compare(lines, expected, actual):
    offset = 0
    errors = []
    for size, line in lines:
        a = expected[offset : offset + size]
        b = actual[offset : offset + size]
        if a != b:
            errors.append(f"{offset:#x} {line}: {a.hex()} != {b.hex()}")
        offset += size
    assert not errors, "\n".join(errors[:10])
    assert len(expected) == len(actual) == offset, (len(expected), len(actual), offset)


def round_trip(flags, obj, out, lines, tool, options, header=HEADER):
    text = run(tool, "-d", "--no-show-raw-insn", *options, obj)
    decoded = []
    # GNU displays the raw VMOV immediate, LLVM an expanded number.
    for addr, raw in re.findall(r"^\s*([0-9a-f]+):\s+(.+)$", text, re.MULTILINE):
        address = int(addr, 16)
        insn, _, comment = raw.partition("@")
        insn = insn.strip()
        if insn.startswith("vmov") and "#" in insn and comment:
            insn = insn.split("#")[0] + "#" + comment.split()[-1]
        if insn == "__brkdiv0":
            insn = "udf #249"
        if insn == "trap":
            insn = "udf #254"
        if insn == "nop" and "mov r8, r8" in comment:
            insn = "mov r8,r8"
        if insn.startswith("nop") and insn.endswith("{0}"):
            insn = insn[:-3].strip()
        if "<" in insn and insn.startswith(("b", "cb")):
            op, target = insn.split("<")[0].rsplit(None, 1)
            insn = op + (
                " arm_peer" if op == "blx" else f" .+{int(target, 16) - address}"
            )
        insn = insn.partition("<")[0].strip()
        # Some GNU versions print an unprivileged transfer for a PC
        # literal with bits 11:8 == 1110. PC always selects the literal.
        if "[pc," in insn:
            insn = re.sub(r"^(ldrs?[bh]?)t\b", r"\1.w", insn)
        if insn.startswith("adr"):
            first, offset = insn.split("#")
            insn = first + f".+{int(offset, 0) + 4 - address % 4}"
        if header != HEADER and insn.startswith(("mrs", "msr")):
            # GNU objdump prints the A-profile aliases even for Thumb-only CPUs.
            insn = re.sub(r"\bPSR\b", "xpsr", insn)
            for suffix, mask in [("_fs", "_nzcvqg"), ("_f", "_nzcvq"), ("_s", "_g"), ("", "")]:
                insn = insn.replace("CPSR" + suffix, "apsr" + mask)
        decoded.append(insn)
    assert len(decoded) == len(lines), (tool, len(decoded), len(lines))
    listing = out / (Path(tool).name + ".s")
    listing.write_text(header + "\n".join(decoded) + "\n")
    other = listing.with_suffix(".o")
    run(*flags, listing, "-o", other)
    compare(
        [(s, d) for (s, _), d in zip(lines, decoded)],
        section(obj, ".text"),
        section(other, ".text"),
    )
    print(f"{tool} round-tripped {len(decoded)} instructions")


def check(assembler, table, out, mc, rounds, start):
    out.mkdir(exist_ok=True, parents=True)
    entries = [(name, types) for name, types in forms(table) if not name.endswith("/m")]
    both = {name.split("/")[0] for name, _ in entries if "/t16" in name}
    lines = []
    pc = 0
    for seed in range(start, start + rounds):
        rng = random.Random(seed)
        for name, types in entries:
            if name == "blx/t32" and pc % 4:
                lines.append((2, "nop"))
                pc += 2
            for size, line in operand_example(rng, name, types, pc, both):
                pc += size
                lines.append((size, line))
    source = out / "all.s"
    if pc % 4:
        lines.append((2, "nop"))
    # Use simple forward labels even for assemblers that reject .+N on CBZ.
    positions = []
    address = 0
    for size, _ in lines:
        positions.append(address)
        address += size
    labels = {}
    for i, (size, line) in enumerate(lines):
        if line.startswith(("cb", "b", "adr")) and ".+" in line:
            target = i + 2 + int(line.split(".+")[1]) % 14
            if line.startswith("adr"):
                while positions[target] % 4:
                    target += 1
            label = labels.setdefault(target, f".Lend{target}")
            lines[i] = size, line.split(".+")[0] + label
    source.write_text(
        HEADER
        + "".join(
            (labels[i] + ": " if i in labels else "") + line + "\n"
            for i, (_, line) in enumerate(lines)
        )
    )
    obj = out / "cross.o"
    flags = [assembler, "-target", "armv7-none-eabi"]
    if assembler != "-":
        run(*flags, source, "-o", obj)
    ref = None
    for program, options in [
        ("arm-none-eabi-as", ["-march=armv7-a+idiv"]),
        (mc, ["-triple=thumbv7-none-eabi", "-mattr=" + FEATURES, "-filetype=obj"]),
    ]:
        if not program or not shutil.which(program):
            continue
        other = out / (Path(program).name + ".o")
        run(program, *options, source, "-o", other)
        data = section(other, ".text")
        if ref is not None:
            compare(lines, ref, data)
        if assembler != "-":
            compare(lines, data, section(obj, ".text"))
        ref = data
        print(
            f"{program} checked {len(entries)} Thumb forms, {len(lines)} instructions"
        )

    if assembler != "-":
        for tool, options in [
            (
                shutil.which("llvm-objdump") or shutil.which("llvm-objdump-21"),
                ["--triple=thumbv7", "--mattr=" + FEATURES],
            ),
            (shutil.which("arm-none-eabi-objdump"), ["-M", "reg-names-std"]),
        ]:
            if tool:
                round_trip(flags, obj, out, lines, tool, options)


if __name__ == "__main__":
    check(
        sys.argv[1],
        Path(sys.argv[2]),
        Path(sys.argv[3]),
        sys.argv[4],
        int(sys.argv[5]) if len(sys.argv) > 5 else 4,
        int(sys.argv[6]) if len(sys.argv) > 6 else 300000,
    )
