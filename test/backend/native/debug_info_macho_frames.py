# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the CFI rules at each instruction of a shrink-wrapped Mach-O frame."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, directory = sys.argv[1:]
dump, objdump = map(shutil.which, ("llvm-dwarfdump", "llvm-objdump"))
if not dump or not objdump:
    sys.exit(77)
work = Path(directory).resolve()
work.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_name("debug_info_frames.x")
model = work / "frames.xm"
model.write_text("""debug "eh" {
    format = "dwarf";
    version = 5;
    frame_section = "eh_frame";
    frames = true;
}
""")
flags = ["-target", "x86_64-apple-darwin", "-mabi=sysv_abi",
         "-O2", "-fshrink-wrap", "-fno-eval-calls", "-c"]


def run(*args):
    result = subprocess.run(args, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=60)
    if result.returncode:
        print(result.stdout, end="")
    result.check_returncode()
    return result.stdout


def text_bytes(obj):
    contents = run(objdump, "--full-contents", "--section=__text", obj)
    return "".join(re.findall(r"^\s*[a-f0-9]+ ((?:[a-f0-9]+ ?){1,4})  ", contents, re.M))


def check_frame(kind, debug, split, text, options):
    obj = work / (kind[1:] + ("-split.o" if split else "-saved.o"))
    run(cc, *options, *debug, source, "-o", obj)
    assert text_bytes(obj) == text
    print(run(dump, "--verify", obj), end="")
    disassembly = run(objdump, "--macho", "--disassemble", "--no-show-raw-insn", obj)
    early = disassembly.split("_early:\n")[1].split("_relay:\n")[0]
    instructions = [(int(pc, 16), op, operands.strip()) for pc, op, operands in
                    re.findall(r"^\s*([a-f0-9]+):\s+(\w+)([^\n]*)", early, re.M)]
    frames = run(dump, "--eh-frame", obj)
    assert f"\n{kind} contents:\n" in frames
    start = instructions[0][0]
    fde = re.search(rf" FDE cie=[^\n]* pc=0*{start:x}\.\.\.([a-f0-9]+)\n(.*?)(?=\n\n[0-9a-f]|\Z)",
                    frames, re.S)
    assert fde, frames
    end = int(fde[1], 16)
    rows = [(int(pc, 16), int(offset), dict(saved)) for pc, offset, rules in
            re.findall(r"^\s+0x([a-f0-9]+): CFA=RSP\+(\d+): (.*)", fde[2], re.M)
            for saved in [re.findall(r"(\w+)=\[CFA(-\d+)\]", rules)]]
    assert rows[0][0] == start, fde[0]
    cfa, saves = 8, {"RIP": "-8"}
    first_return = first_push = first_adjust = last_return = None
    calls = 0
    for pc, op, operands in instructions:
        if pc >= end:
            break
        _, row_cfa, row_saves = next(row for row in reversed(rows) if row[0] <= pc)
        assert (row_cfa, row_saves) == (cfa, saves), (pc, op, fde[0])
        if op == "pushq":
            first_push = first_push or pc
            cfa += 8
            saves[operands[1:].upper()] = str(-cfa)
        elif op == "popq":
            cfa -= 8
            del saves[operands[1:].upper()]
        elif op in ("subq", "addq") and operands.endswith(", %rsp"):
            first_adjust = first_adjust or pc
            amount = int(operands[1:].split(",")[0], 0)
            cfa += amount if op == "subq" else -amount
        elif op == "callq":
            calls += 1
            assert cfa > 8
            if split:
                assert saves == {"RIP": "-8"}
            else:
                assert len(saves) > 1
        elif op == "retq":
            assert (cfa, saves) == (8, {"RIP": "-8"})
            first_return = first_return or pc
            last_return = pc
    assert calls == 2
    if split:
        assert first_push is None
    prologue = first_adjust if split else first_push
    assert start < first_return < prologue < last_return == end - 1, fde[0]
    print(kind, fde[0])


# The cold path can save live values at the calls instead of pushing
# preserved registers. Exercise both kinds of shrink-wrapped frames.
for split in (False, True):
    options = flags + (["-fshrink-wrap-separate"] if split else ["-fno-shrink-wrap-separate"])
    plain = work / "plain.o"
    run(cc, *options, source, "-o", plain)
    text = text_bytes(plain)
    assert text
    for kind, debug in ((".debug_frame", ["-g"]), (".eh_frame", [f"--model={model}", "-g=eh"])):
        check_frame(kind, debug, split, text, options)
