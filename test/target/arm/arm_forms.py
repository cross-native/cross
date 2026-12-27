# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise every A32 form with reproducible operands and independent assemblers."""

import json
import random
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path


def run(*args):
    return subprocess.run(args, check=True, stdout=subprocess.PIPE, text=True).stdout


def elf_section(obj, name):
    data = obj.read_bytes()
    (base,) = struct.unpack_from("<I", data, 32)
    count, strings = struct.unpack_from("<HH", data, 48)
    headers = [struct.unpack_from("<10I", data, base + 40 * i) for i in range(count)]
    for index, h in enumerate(headers):
        pos = headers[strings][4] + h[0]
        if data[pos : pos + len(name) + 1] == name.encode() + b"\0":
            return index, h, data[h[4] : h[4] + h[5]]
    raise AssertionError(f"missing {name} in {obj}")


def section(obj, name):
    return elf_section(obj, name)[2]


def forms(table):
    for name, body in re.findall(
        r'^instruction "([^"]+)" \{(.*?)^\}',
        table.read_text(),
        re.MULTILINE | re.DOTALL,
    ):
        operands = json.loads(re.search(r"operands = (\[.*?\]);", body, re.DOTALL)[1])
        yield name, [o.partition(":")[2].partition("=")[0] for o in operands]


def example(rng, name, types):
    if name == "ret":
        return "bx lr"
    mnemonic = name.split("/")[0]
    op, dot, suffix = mnemonic.partition(".")
    cond = (
        rng.choice(
            [
                "",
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
        )
        if types[0] == "cond"
        else ""
    )
    result = op + cond + dot + suffix
    regs = rng.sample(range(8) if "pair" in types else [*range(8), 10, 11], 5)
    prev = []
    rand = rng.randrange
    imm = lambda n: f"#{n}"
    for i, t in enumerate(types[1:], 1):
        if t == "gpr":
            arg = f"r{regs.pop()}"
        elif t == "pair":
            n = rng.choice([8, 10])
            arg = f"r{n}, r{n + 1}"
        elif t == "spair":
            n = rand(31)
            arg = f"s{n}, s{n + 1}"
        elif t in ("sreg", "dreg"):
            arg = t[0] + str(rand(32 if t == "sreg" else 16))
        elif t == "modified":
            arg = imm(rand(1, 256) << (2 * rand(13)))
        elif t == "half":
            arg = imm(rand(65536))
        elif t.startswith("uimm"):
            n = rand(1 << int(t[4:]))
            if op.startswith("ssat"):
                n += 1
            if op in ("bfi", "bfc", "sbfx", "ubfx"):
                n = rand(1, 33 - int(prev[-1][1:])) if i == len(types) - 1 else rand(32)
            if op.startswith(("srs", "cps")):
                n = rng.choice([17, 18, 19, 27, 31])
            arg = imm(n)
        elif t == "shift":
            arg = (
                rng.choice(["lsl", "lsr", "asr", "ror"])
                + " "
                + rng.choice([imm(rand(1, 32)), f"r{regs.pop()}"])
            )
        elif t == "rotation":
            arg = "ror " + imm(8 * rand(1, 4))
        elif t in ("satshift", "lsl", "asr"):
            arg = (
                (rng.choice(["lsl", "asr"]) if t == "satshift" else t)
                + " "
                + imm(rand(1, 32))
            )
        elif t in ("addr", "extra", "caddr", "vaddr", "base"):
            base = "r12"
            if t == "base":
                arg = "[r12]"
            else:
                amount = rand(1, 4096 if t == "addr" else 256)
                scale = 4 if t in ("vaddr", "caddr") else 1
                x = imm(amount * scale * rng.choice([-1, 1]))
                if t in ("extra", "addr") and rand(2):
                    x = rng.choice(["r9", "-r9"]) if "pair" not in types else "r7"
                    if t == "addr":
                        x += ", lsl " + imm(rand(1, 32))
                modes = [f"[{base}, {x}]", f"[{base}, {x}]!", f"[{base}], {x}"]
                arg = (
                    modes[0]
                    if op in ("pld", "pli", "pldw") or t == "vaddr"
                    else modes[2]
                    if op.endswith("t")
                    else rng.choice(modes)
                )
        elif t == "multiple":
            arg = "sp!" if op.startswith("srs") else "r12!"
        elif t == "list":
            arg = f"{{r{rand(4)}-r{rand(4, 10)}}}"
        elif t in ("slist", "dlist"):
            arg = f"{{{t[0]}{rand(6)}-{t[0]}{rand(7, 16)}}}"
        elif t == "vimm":
            arg = f"#{rng.choice([-1, 1]) * rand(16, 32) * 2.0 ** rand(-7, 1)}"
        elif t == "zero":
            arg = "#0.0"
        elif t == "barrier":
            arg = "sy" if op == "isb" else rng.choice(["sy", "ish", "st", "ishst"])
        elif t == "coproc":
            arg = "p" + str(rand(8))
        elif t == "creg":
            arg = "c" + str(rand(16))
        elif t == "lane":
            arg = f"d{rand(16)}[{rand(2)}]"
        elif t.startswith("fixed"):
            arg = prev[-1] + ", " + imm(rand(1, int(t[5:]) + 1))
        elif t in ("branch", "exchange"):
            arg = ".+" + str(4 * rand(3, 20))
        else:
            arg = rng.choice(
                {
                    "endian": ["be", "le"],
                    "interrupts": ["i", "if", "aif"],
                    "vfpsys": ["fpscr", "fpexc"],
                    "banked": ["r8_fiq", "sp_irq", "lr_svc", "spsr_hyp", "spsr_mon"],
                    "mask": ["cpsr_fs", "spsr_c"],
                    "status": ["cpsr", "spsr"],
                }[t]
            )
        prev.append(arg)
    return (result + " " + ", ".join(prev)).rstrip()


def compare(lines, expected, actual):
    assert len(actual) == len(expected) == len(lines) * 4, (
        len(actual),
        len(expected),
        len(lines),
    )
    errors = []
    for i, line in enumerate(lines):
        a, b = expected[4 * i : 4 * i + 4], actual[4 * i : 4 * i + 4]
        if a != b:
            errors.append(f"{i}: {line}: {a.hex()} != {b.hex()}")
    assert not errors, "\n".join(errors[:30])


def check(assembler, table, out, mc, rounds, start=76000):
    out.mkdir(exist_ok=True, parents=True)
    entries = list(forms(table))
    lines = []
    for seed in range(start, start + rounds):
        rng = random.Random(seed)
        lines.extend(example(rng, name, types) for name, types in entries)
    header = ".syntax unified\n.arch armv7-a\n.arch_extension idiv\n.arch_extension mp\n.arch_extension sec\n.arch_extension virt\n.fpu vfpv3-d16\n.arm\n.text\n"
    source = out / "all.s"
    source.write_text(header + "\n".join(lines) + "\n")
    cross = out / "cross.o"
    if assembler != "-":
        run(assembler, "-target", "armv7-none-eabi", source, "-o", cross)
    reference = None
    for program, flags in [
        ("arm-none-eabi-as", ["-march=armv7-a+idiv"]),
        (
            mc,
            [
                "-triple=armv7-none-eabi",
                "-mattr=+hwdiv-arm,+vfp3,+mp,+trustzone,+virtualization",
                "-filetype=obj",
            ],
        ),
    ]:
        if not program or not shutil.which(program):
            continue
        obj = out / (Path(program).name + ".o")
        run(program, *flags, source, "-o", obj)
        expected = section(obj, ".text")
        if reference is not None:
            compare(lines, reference, expected)
        reference = expected
        if assembler != "-":
            compare(lines, expected, section(cross, ".text"))
        print(f"{program} checked {len(entries)} forms, {len(lines)} words")
    dis = shutil.which("llvm-objdump") or shutil.which("llvm-objdump-21")
    if not dis or assembler == "-":
        return
    listing = run(
        dis,
        "-d",
        "--no-show-raw-insn",
        "--triple=armv7",
        "--mattr=+hwdiv-arm,+vfp3,+mp,+trustzone,+virtualization",
        cross,
    )
    decoded = []
    for addr, line in re.findall(r"^\s*([\da-f]+):\s+(.+)$", listing, re.MULTILINE):
        text = line.partition("@")[0].strip()
        if "<.text" in text:
            op, target, *_ = text.split()
            text = f"{op} .+{int(target, 16) - int(addr, 16)}"
        decoded.append(text)
    source = out / "disassembled.s"
    source.write_text(header + "\n".join(decoded) + "\n")
    obj = out / "roundtrip.o"
    run(assembler, "-target", "armv7-none-eabi", source, "-o", obj)
    compare(decoded, section(cross, ".text"), section(obj, ".text"))
    print(f"round-tripped {len(decoded)} disassembled words")


if __name__ == "__main__":
    check(
        sys.argv[1],
        Path(sys.argv[2]),
        Path(sys.argv[3]),
        sys.argv[4],
        int(sys.argv[5]) if len(sys.argv) > 5 else 4,
    )
