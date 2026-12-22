# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check the selected transfer, its physical slot, and the resume PC."""

from pathlib import Path
import re
import subprocess
import sys


def run(*args):
    return subprocess.check_output(args, text=True)


def function(text, name):
    return re.search(rf"<{name}>:\n([^\n]+\n)+", text)[0]


cc, source, cpu, order, prefix = sys.argv[1:]
arch = "mipsel" if order == "little" else "mips"
wide = cpu == "mips64"
flags = [cc, "-O2", "-fno-eval-calls", "-fno-reorder-blocks", "-march=" + cpu]
if wide:
    flags += ["-mprofile=mips64" + ("el" if order == "little" else "") + "-n64", "-mabi=n64"]
else:
    flags += ["-target", arch + "-unknown-elf", "-mabi=o32"]
obj = Path(prefix + ".o")
run(*flags, "-g", "-c", source, "-o", obj)
assert "No errors." in run("llvm-dwarfdump", "--verify", obj)
asm = run("llvm-objdump", "-d", "--no-show-raw-insn", obj)
copied = function(asm, "copied")
if cpu == "mips32r6":
    assert re.search(r"\sbc\s", copied) and "bnel" not in copied, copied
    sys.exit()

# The original entry must still move the argument, both delayed jumps
# must skip it, and the annulled slot must not run on the other edge.
if not wide:
    original = re.search(r"([0-9a-f]+):\s+move\s+\$4, \$16", copied)
    assert original, copied
    resume = int(original[1], 16) + 4
    suffix = rf"0x{resume:x} [^\n]+\n\s*[0-9a-f]+:\s+move\s+\$4, \$16"
    assert len(re.findall(r"\sb\s+" + suffix, copied)) == 2, copied
    if cpu != "r3000":
        assert re.search(r"\sbnel\s+[^\n]+, " + suffix, copied), copied
        normal = run(*flags, "-S", "-mno-branch-likely", source, "-o", "-")
        assert "bnel" not in normal and "beql" not in normal, normal
    spill = function(asm, "spill")
    assert len(re.findall(r"\sb\s+[^\n]+\n\s*[0-9a-f]+:\s+sw\s+\$16,", spill)) >= 2, spill
    combine = function(asm, "combine")
    assert len(re.findall(r"\sb\s+[^\n]+\n\s*[0-9a-f]+:\s+lui\s+", combine)) >= 2, combine
    symbolic = function(asm, "symbolic")
    assert len(re.findall(r"\slui\s+", symbolic)) == 1, symbolic
    step = function(asm, "step")
    assert len(re.findall(r"jr\s+\$ra\n\s*[0-9a-f]+:\s+addiu\s+\$2, \$4, 0x9", step)) >= 2, step
    if cpu != "r3000":
        chain = function(asm, "chain")
        assert len(re.findall(r"\sb\s+[^\n]+\n\s*[0-9a-f]+:\s+lw\s+\$2,", chain)) >= 3, chain

dwarf = run("llvm-dwarfdump", "--debug-frame", obj)
rows = [(int(pc, 16), row) for pc, row in re.findall(r"^  (0x[0-9a-f]+): (CFA=[^\n]+)", dwarf, re.M)]


def state(pc):
    return next(row for start, row in reversed(rows) if start <= pc)


pair = function(asm, "pair")
save = re.search(r"jal\s+[^\n]+\n\s*([0-9a-f]+):\s+s[dw]\s+\$16,", pair)
assert save, pair
pc = int(save[1], 16)
assert "RA_64=[CFA-" in state(pc), (pair, dwarf)
assert "S0_64=" not in state(pc) and "S0_64=[CFA-" in state(pc + 4), (pair, dwarf)
result = re.search(r"jal\s+[^\n]+\n\s*([0-9a-f]+):\s+(?:move|sll)\s+\$16, \$2", pair)
assert result, pair
info = run("llvm-dwarfdump", "--debug-info", obj)
held = info.split('("held")')[1].split("\n\n")[0]
starts = re.findall(r"\[(0x[0-9a-f]+), [^\n]+\): DW_OP_reg16\b", held)
if cpu == "vr4300":
    assert starts and int(starts[0], 16) == int(result[1], 16) + 4, (pair, held)
for start in starts:
    assert int(start, 16) > int(result[1], 16), (pair, held)
address = function(asm, "address")
assert re.search(r"jal\s+[^\n]+\n\s*[0-9a-f]+:\s+d?addiu\s+\$4, \$4,", address), address

shared = function(asm, "shared")
restore = re.search(r"\sb\s+0x([0-9a-f]+)[^\n]+\n\s*([0-9a-f]+):\s+l[wd]\s+\$ra,", shared)
if cpu == "r3000":
    # The stand-in emulator interlocks loads. Check the slot directly.
    assert not restore, shared
else:
    assert restore, shared
    target, slot = (int(part, 16) for part in restore.groups())
    assert "RA_64=[CFA-" in state(slot) and "RA_64=" not in state(target), (shared, dwarf)
    assert re.search(rf"\s{target - 4:x}:\s+l[wd]\s+\$ra,", shared), shared
